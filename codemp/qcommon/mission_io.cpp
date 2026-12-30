// mission_io.cpp -- Engine-side external mission manifest loader and atomic result writer

#include "nlohmann/json.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "qcommon/qcommon.h"
#include "qcommon/mission_io.h"
#include "mission/mission_types.h"

using nlohmann::json;

namespace {

struct MissionEngineState {
	bool		active;
	bool		fatalError;
	bool		resultWritten;
	bool		autoQuit;
	std::string	missionId;
	std::string	templateId;
	std::string	rawManifestJson;
	std::string	resultOutputPath;
	std::string	rendererProfile;
};

MissionEngineState g_mission;

bool IsSafeTemplateId( const std::string &id ) {
	if ( id.empty() || id.size() >= MISSION_MAX_ID_LEN ) {
		return false;
	}
	if ( id[0] == '/' || id[id.size() - 1] == '/' ) {
		return false;
	}
	if ( id.find( ".." ) != std::string::npos || id.find( "//" ) != std::string::npos ) {
		return false;
	}
	for ( size_t i = 0; i < id.size(); ++i ) {
		unsigned char c = static_cast<unsigned char>( id[i] );
		if ( !( ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) ||
				( c >= '0' && c <= '9' ) || c == '_' || c == '-' || c == '.' || c == '/' ) ) {
			return false;
		}
	}
	return true;
}

bool IsValidMissionType( const std::string &t ) {
	return ( t == "espionage" || t == "capture" || t == "sabotage" );
}

std::string StripPrefix( const std::string &s, const char *prefix ) {
	size_t plen = std::strlen( prefix );
	if ( s.size() >= plen && Q_stricmpn( s.c_str(), prefix, static_cast<int>( plen ) ) == 0 ) {
		return s.substr( plen );
	}
	return s;
}

bool VfsFileExists( const std::string &qpath ) {
	return FS_ReadFile( qpath.c_str(), NULL ) > 0;
}

void SelectPlayerModelCvar( const json &playerObj, int64_t seed ) {
	std::string model;
	std::string skin = "default";

	if ( playerObj.contains( "model" ) && playerObj["model"].is_string() ) {
		model = StripPrefix( playerObj["model"].get<std::string>(), "models/players/" );
	}
	if ( playerObj.contains( "skin" ) && playerObj["skin"].is_string() && !playerObj["skin"].get<std::string>().empty() ) {
		skin = playerObj["skin"].get<std::string>();
	}

	std::string chosen;
	if ( !model.empty() && Q_stricmp( model.c_str(), "random" ) != 0 ) {
		if ( VfsFileExists( "models/players/" + model + "/model.glm" ) ) {
			chosen = model + "/" + skin;
		}
	}

	if ( chosen.empty() ) {
		int numDirs = 0;
		char **dirList = FS_ListFiles( "models/players", "/", &numDirs );
		std::vector<std::string> roster;
		if ( dirList && numDirs > 0 ) {
			for ( int i = 0; i < numDirs; ++i ) {
				const char *entry = dirList[i];
				if ( !entry || !entry[0] || entry[0] == '_' || entry[0] == '.' ) {
					continue;
				}
				std::string name( entry );
				// Strip trailing slash if returned by FS_ListFiles
				while ( !name.empty() && ( name[name.size() - 1] == '/' || name[name.size() - 1] == '\\' ) ) {
					name.erase( name.size() - 1 );
				}
				if ( name.empty() ) {
					continue;
				}
				std::string base = "models/players/" + name + "/";
				if ( !VfsFileExists( base + "model.glm" ) ) {
					continue;
				}
				if ( !VfsFileExists( base + "icon_default.jpg" ) && !VfsFileExists( base + "icon_default.tga" ) ) {
					continue;
				}
				roster.push_back( name );
			}
			FS_FreeFileList( dirList );
		}

		if ( !roster.empty() ) {
			uint64_t x = static_cast<uint64_t>( Sys_Milliseconds() ) ^ ( static_cast<uint64_t>( seed ) * 0x9e3779b97f4a7c15ULL );
			if ( x == 0 ) {
				x = 0x9e3779b97f4a7c15ULL;
			}
			x ^= x >> 12;
			x ^= x << 25;
			x ^= x >> 27;
			x *= 2685821657736338717ULL;
			chosen = roster[static_cast<size_t>( x % roster.size() )] + "/default";
		}
	}

	if ( !chosen.empty() ) {
		Cvar_Set( "model", chosen.c_str() );
		Com_Printf( "Mission_Init: selected player model '%s'\n", chosen.c_str() );
	}
}

bool ReadTextFileLimited( const std::string &path, size_t maxBytes, std::string &outText, std::string &outErr ) {
	std::ifstream file( path.c_str(), std::ios::binary | std::ios::ate );
	if ( !file.is_open() ) {
		outErr = "Failed to open manifest file: " + path;
		return false;
	}

	std::streampos pos = file.tellg();
	if ( pos < 0 ) {
		outErr = "Failed to determine manifest file size: " + path;
		return false;
	}

	size_t fileSize = static_cast<size_t>( pos );
	if ( fileSize == 0 ) {
		outErr = "Manifest file is empty: " + path;
		return false;
	}
	if ( fileSize > maxBytes ) {
		outErr = "Manifest file exceeds maximum allowed size";
		return false;
	}

	file.seekg( 0, std::ios::beg );
	outText.resize( fileSize );
	if ( !file.read( &outText[0], static_cast<std::streamsize>( fileSize ) ) ) {
		outErr = "Failed to read manifest file: " + path;
		outText.clear();
		return false;
	}
	return true;
}

bool WriteFileAtomic( const std::string &path, const std::string &content ) {
	if ( path.empty() ) {
		return false;
	}

	std::string tmpPath = path + ".tmp";
	{
		std::ofstream out( tmpPath.c_str(), std::ios::binary | std::ios::trunc );
		if ( !out.is_open() ) {
			Com_Printf( S_COLOR_RED "Mission_WriteResult: failed to open temp file '%s'\n", tmpPath.c_str() );
			return false;
		}
		out.write( content.data(), static_cast<std::streamsize>( content.size() ) );
		out.flush();
		if ( !out.good() ) {
			Com_Printf( S_COLOR_RED "Mission_WriteResult: failed to write temp file '%s'\n", tmpPath.c_str() );
			out.close();
			std::remove( tmpPath.c_str() );
			return false;
		}
		out.close();
	}

#ifdef _WIN32
	if ( !MoveFileExA( tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH ) ) {
		Com_Printf( S_COLOR_RED "Mission_WriteResult: MoveFileExA failed for '%s' (err %lu)\n",
			path.c_str(), static_cast<unsigned long>( GetLastError() ) );
		std::remove( tmpPath.c_str() );
		return false;
	}
#else
	if ( std::rename( tmpPath.c_str(), path.c_str() ) != 0 ) {
		Com_Printf( S_COLOR_RED "Mission_WriteResult: rename failed from '%s' to '%s'\n",
			tmpPath.c_str(), path.c_str() );
		std::remove( tmpPath.c_str() );
		return false;
	}
#endif

	return true;
}

std::string BuildFallbackResultJson( const char *status, const char *endReason, const char *errorMsg ) {
	json doc;
	doc["schema_version"] = MISSION_SCHEMA_VERSION;
	doc["mission_id"] = g_mission.missionId;
	doc["status"] = status ? status : "error";
	doc["end_reason"] = endReason ? endReason : "unknown";
	doc["duration_sec"] = 0.0;

	doc["player_outcome"] = {
		{ "survived", false },
		{ "extracted", false },
		{ "health_remaining", 0 },
		{ "armor_remaining", 0 }
	};

	doc["objectives"] = json::array();

	doc["garrison_outcome"] = {
		{ "initial_total", 0 },
		{ "spawned_total", 0 },
		{ "killed_total", 0 },
		{ "incapacitated_total", 0 },
		{ "remaining_pool", 0 },
		{ "remaining_active", 0 },
		{ "by_unit_type", json::array() }
	};

	doc["telemetry"] = {
		{ "alert_raised", false },
		{ "alert_raised_at_sec", nullptr },
		{ "error_message", errorMsg ? errorMsg : "" }
	};

	return doc.dump( 2 ) + "\n";
}

void RecordInitError( const std::string &reason ) {
	Com_Printf( S_COLOR_RED "Mission_Init: %s\n", reason.c_str() );
	g_mission.active = false;
	g_mission.fatalError = true;

	if ( !g_mission.resultOutputPath.empty() && !g_mission.resultWritten ) {
		std::string payload = BuildFallbackResultJson( "error", "manifest_validation_failed", reason.c_str() );
		if ( WriteFileAtomic( g_mission.resultOutputPath, payload ) ) {
			g_mission.resultWritten = true;
		}
	}
}

} // namespace

void Mission_Init( void ) {
	g_mission = MissionEngineState();
	g_mission.active = false;
	g_mission.fatalError = false;
	g_mission.resultWritten = false;
	g_mission.autoQuit = true;

	cvar_t *manifestCvar = Cvar_Get( "mission_manifest", "", CVAR_INIT, "Path to external mission manifest JSON" );
	cvar_t *resultCvar   = Cvar_Get( "mission_result",   "", CVAR_TEMP, "Override path for mission result JSON output" );
	cvar_t *autoQuitCvar = Cvar_Get( "mission_autoquit", "", CVAR_TEMP, "Override auto-quit behavior on mission end (0/1)" );

	if ( resultCvar && resultCvar->string[0] ) {
		g_mission.resultOutputPath = resultCvar->string;
	}
	if ( autoQuitCvar && autoQuitCvar->string[0] ) {
		g_mission.autoQuit = ( std::atoi( autoQuitCvar->string ) != 0 );
	}

	if ( !manifestCvar || !manifestCvar->string[0] ) {
		return;
	}

	const std::string manifestPath = manifestCvar->string;
	std::string text;
	std::string err;
	if ( !ReadTextFileLimited( manifestPath, MISSION_MANIFEST_BUF_SIZE - 1, text, err ) ) {
		RecordInitError( err );
		return;
	}

	json doc = json::parse( text, nullptr, false );
	if ( doc.is_discarded() || !doc.is_object() ) {
		RecordInitError( "Manifest JSON is malformed or root is not an object" );
		return;
	}

	// Best-effort extraction of mission_id and runtime overrides before full validation
	// so error reports contain them whenever present.
	if ( doc.contains( "mission_id" ) && doc["mission_id"].is_string() ) {
		g_mission.missionId = doc["mission_id"].get<std::string>();
	}
	if ( doc.contains( "runtime" ) && doc["runtime"].is_object() ) {
		const json &rt = doc["runtime"];
		if ( g_mission.resultOutputPath.empty() && rt.contains( "result_output_path" ) && rt["result_output_path"].is_string() ) {
			g_mission.resultOutputPath = rt["result_output_path"].get<std::string>();
		}
		if ( ( !autoQuitCvar || !autoQuitCvar->string[0] ) && rt.contains( "auto_quit_on_end" ) && rt["auto_quit_on_end"].is_boolean() ) {
			g_mission.autoQuit = rt["auto_quit_on_end"].get<bool>();
		}
		if ( rt.contains( "renderer_profile" ) && rt["renderer_profile"].is_string() ) {
			g_mission.rendererProfile = rt["renderer_profile"].get<std::string>();
		}
	}

	if ( !doc.contains( "schema_version" ) || !doc["schema_version"].is_number_integer() ||
		doc["schema_version"].get<int>() != MISSION_SCHEMA_VERSION ) {
		RecordInitError( "Unsupported or missing schema_version (expected 1)" );
		return;
	}

	if ( g_mission.missionId.empty() ) {
		RecordInitError( "Missing or empty mission_id" );
		return;
	}

	if ( !doc.contains( "mission_type" ) || !doc["mission_type"].is_string() ||
		!IsValidMissionType( doc["mission_type"].get<std::string>() ) ) {
		RecordInitError( "Invalid or missing mission_type (expected espionage, capture, or sabotage)" );
		return;
	}

	if ( !doc.contains( "map" ) || !doc["map"].is_object() ) {
		RecordInitError( "Missing map object in manifest" );
		return;
	}
	const json &mapObj = doc["map"];
	if ( !mapObj.contains( "template_id" ) || !mapObj["template_id"].is_string() ) {
		RecordInitError( "Missing map.template_id in manifest" );
		return;
	}
	g_mission.templateId = mapObj["template_id"].get<std::string>();
	if ( !IsSafeTemplateId( g_mission.templateId ) ) {
		RecordInitError( "Invalid map.template_id (disallowed characters or path traversal)" );
		return;
	}

	if ( !doc.contains( "player" ) || !doc["player"].is_object() ) {
		RecordInitError( "Missing player object in manifest" );
		return;
	}
	if ( !doc.contains( "garrison" ) || !doc["garrison"].is_object() ) {
		RecordInitError( "Missing garrison object in manifest" );
		return;
	}
	if ( !doc.contains( "objectives" ) || !doc["objectives"].is_array() || doc["objectives"].empty() ) {
		RecordInitError( "Missing or empty objectives array in manifest" );
		return;
	}

	g_mission.rawManifestJson = text;
	g_mission.active = true;

	// Configure renderer and server cvars before CL_Init() loads rd-vulkan.
	Cvar_Set( "cl_renderer", "rd-vulkan" );
	Cvar_Set( "com_bootlogo", "0" );
	Cvar_Set( "sv_pure", "0" );
	Cvar_Set( "g_allowNPC", "1" );
	if ( g_mission.rendererProfile != "vulkan_bake" ) {
		Cvar_Set( "r_devoGI_prebake", "0" );
	}

	int64_t seed = 0;
	if ( doc.contains( "seed" ) && doc["seed"].is_number_integer() ) {
		seed = doc["seed"].get<int64_t>();
	}
	SelectPlayerModelCvar( doc["player"], seed );

	Com_Printf( "Mission_Init: loaded mission '%s' (template '%s', autoQuit=%d)\n",
		g_mission.missionId.c_str(), g_mission.templateId.c_str(), g_mission.autoQuit ? 1 : 0 );
}

qboolean Mission_IsActive( void ) {
	return g_mission.active ? qtrue : qfalse;
}

qboolean Mission_QueueStartupCommands( void ) {
	if ( g_mission.fatalError ) {
		if ( g_mission.autoQuit ) {
			Cbuf_AddText( "quit\n" );
		}
		return qtrue;
	}
	if ( !g_mission.active ) {
		return qfalse;
	}

	Cbuf_AddText( va( "map \"%s\"\n", g_mission.templateId.c_str() ) );
	return qtrue;
}

int Mission_GetManifestText( char *buf, int bufSize ) {
	if ( !g_mission.active || !buf || bufSize <= 0 ) {
		return 0;
	}
	size_t len = g_mission.rawManifestJson.size();
	if ( static_cast<size_t>( bufSize ) <= len ) {
		buf[0] = '\0';
		return -1;
	}
	std::memcpy( buf, g_mission.rawManifestJson.data(), len );
	buf[len] = '\0';
	return static_cast<int>( len );
}

qboolean Mission_WriteResult( const char *jsonText, qboolean triggerQuit ) {
	if ( !jsonText ) {
		return qfalse;
	}

	qboolean ok = qfalse;
	if ( g_mission.resultOutputPath.empty() ) {
		Com_Printf( S_COLOR_YELLOW "Mission_WriteResult: no result output path configured; skipping write\n" );
	} else if ( WriteFileAtomic( g_mission.resultOutputPath, std::string( jsonText ) ) ) {
		g_mission.resultWritten = true;
		Com_Printf( "Mission_WriteResult: wrote '%s'\n", g_mission.resultOutputPath.c_str() );
		ok = qtrue;
	}

	if ( triggerQuit && g_mission.autoQuit ) {
		Cbuf_AddText( "quit\n" );
	}
	return ok;
}

void Mission_Shutdown( void ) {
	if ( !g_mission.active || g_mission.resultWritten || g_mission.resultOutputPath.empty() ) {
		return;
	}

	std::string payload = BuildFallbackResultJson( "aborted", "engine_shutdown_before_completion", "" );
	if ( WriteFileAtomic( g_mission.resultOutputPath, payload ) ) {
		g_mission.resultWritten = true;
	}
}
