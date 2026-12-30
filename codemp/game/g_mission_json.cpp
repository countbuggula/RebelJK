// g_mission_json.cpp -- C++11 JSON codec for generic mission manifest/result structs

#include "nlohmann/json.hpp"
#include "mission/mission_types.h"

#include <cstdio>
#include <cstring>
#include <string>

using nlohmann::json;

namespace {

void CopyCStr( char *dst, size_t dstSize, const std::string &src ) {
	if ( !dst || dstSize == 0 ) {
		return;
	}
	size_t copyLen = src.size();
	if ( copyLen >= dstSize ) {
		copyLen = dstSize - 1;
	}
	if ( copyLen > 0 ) {
		std::memcpy( dst, src.data(), copyLen );
	}
	dst[copyLen] = '\0';
}

void SetErr( char *errBuf, int errBufSize, const char *msg ) {
	if ( errBuf && errBufSize > 0 ) {
		CopyCStr( errBuf, static_cast<size_t>( errBufSize ), msg ? std::string( msg ) : std::string() );
	}
}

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

missionType_t ParseMissionType( const std::string &s ) {
	if ( s == "espionage" ) return MISSION_TYPE_ESPIONAGE;
	if ( s == "capture" )   return MISSION_TYPE_CAPTURE;
	if ( s == "sabotage" )  return MISSION_TYPE_SABOTAGE;
	return MISSION_TYPE_UNKNOWN;
}

missionObjType_t ParseObjType( const std::string &s ) {
	if ( s == "hack_terminal" )  return MISSION_OBJ_HACK_TERMINAL;
	if ( s == "capture_target" ) return MISSION_OBJ_CAPTURE_TARGET;
	if ( s == "destroy_target" ) return MISSION_OBJ_DESTROY_TARGET;
	if ( s == "extract_zone" )   return MISSION_OBJ_EXTRACT_ZONE;
	return MISSION_OBJ_UNKNOWN;
}

const char *ObjTypeToStr( missionObjType_t t ) {
	switch ( t ) {
		case MISSION_OBJ_HACK_TERMINAL:  return "hack_terminal";
		case MISSION_OBJ_CAPTURE_TARGET: return "capture_target";
		case MISSION_OBJ_DESTROY_TARGET: return "destroy_target";
		case MISSION_OBJ_EXTRACT_ZONE:   return "extract_zone";
		default:                         return "unknown";
	}
}

const char *ObjStatusToStr( missionObjStatus_t s ) {
	switch ( s ) {
		case MISSION_OBJ_PENDING:   return "pending";
		case MISSION_OBJ_ACTIVE:    return "active";
		case MISSION_OBJ_COMPLETED: return "completed";
		case MISSION_OBJ_FAILED:    return "failed";
		default:                    return "pending";
	}
}

const char *MissionStatusToStr( missionStatus_t s ) {
	switch ( s ) {
		case MISSION_STATUS_VICTORY: return "victory";
		case MISSION_STATUS_DEFEAT:  return "defeat";
		case MISSION_STATUS_ABORTED: return "aborted";
		case MISSION_STATUS_ERROR:   return "error";
		default:                     return "error";
	}
}

std::string GetStringOr( const json &obj, const char *key, const std::string &fallback ) {
	if ( obj.is_object() && obj.contains( key ) && obj[key].is_string() ) {
		return obj[key].get<std::string>();
	}
	return fallback;
}

int GetIntOr( const json &obj, const char *key, int fallback ) {
	if ( obj.is_object() && obj.contains( key ) && obj[key].is_number_integer() ) {
		return obj[key].get<int>();
	}
	return fallback;
}

int64_t GetInt64Or( const json &obj, const char *key, int64_t fallback ) {
	if ( obj.is_object() && obj.contains( key ) && obj[key].is_number_integer() ) {
		return obj[key].get<int64_t>();
	}
	return fallback;
}

double GetDoubleOr( const json &obj, const char *key, double fallback ) {
	if ( obj.is_object() && obj.contains( key ) && obj[key].is_number() ) {
		return obj[key].get<double>();
	}
	return fallback;
}

int GetBoolIntOr( const json &obj, const char *key, int fallback ) {
	if ( obj.is_object() && obj.contains( key ) && obj[key].is_boolean() ) {
		return obj[key].get<bool>() ? 1 : 0;
	}
	return fallback;
}

} // namespace

extern "C" int G_Mission_ParseManifestJson( const char *jsonText, missionManifest_t *outManifest, char *errBuf, int errBufSize ) {
	if ( !jsonText || !outManifest ) {
		SetErr( errBuf, errBufSize, "NULL manifest text or output struct" );
		return 0;
	}

	std::memset( outManifest, 0, sizeof( *outManifest ) );

	json doc = json::parse( jsonText, nullptr, false );
	if ( doc.is_discarded() || !doc.is_object() ) {
		SetErr( errBuf, errBufSize, "Malformed JSON or root is not an object" );
		return 0;
	}

	int schemaVersion = GetIntOr( doc, "schema_version", 0 );
	if ( schemaVersion != MISSION_SCHEMA_VERSION ) {
		SetErr( errBuf, errBufSize, "Unsupported schema_version (expected 1)" );
		return 0;
	}
	outManifest->schema_version = schemaVersion;

	std::string missionId = GetStringOr( doc, "mission_id", "" );
	if ( missionId.empty() ) {
		SetErr( errBuf, errBufSize, "Missing or empty mission_id" );
		return 0;
	}
	CopyCStr( outManifest->mission_id, sizeof( outManifest->mission_id ), missionId );
	outManifest->seed = GetInt64Or( doc, "seed", 0 );

	missionType_t mType = ParseMissionType( GetStringOr( doc, "mission_type", "" ) );
	if ( mType == MISSION_TYPE_UNKNOWN ) {
		SetErr( errBuf, errBufSize, "Invalid or missing mission_type" );
		return 0;
	}
	outManifest->mission_type = mType;

	// map
	if ( !doc.contains( "map" ) || !doc["map"].is_object() ) {
		SetErr( errBuf, errBufSize, "Missing map object" );
		return 0;
	}
	const json &mapObj = doc["map"];
	std::string templateId = GetStringOr( mapObj, "template_id", "" );
	if ( !IsSafeTemplateId( templateId ) ) {
		SetErr( errBuf, errBufSize, "Invalid or missing map.template_id" );
		return 0;
	}
	CopyCStr( outManifest->map.template_id, sizeof( outManifest->map.template_id ), templateId );
	CopyCStr( outManifest->map.biome_theme, sizeof( outManifest->map.biome_theme ), GetStringOr( mapObj, "biome_theme", "" ) );
	outManifest->map.facility_tier = GetIntOr( mapObj, "facility_tier", 1 );
	outManifest->map.time_limit_sec = GetDoubleOr( mapObj, "time_limit_sec", 900.0 );
	if ( mapObj.contains( "active_sectors" ) && mapObj["active_sectors"].is_array() ) {
		const json &sectors = mapObj["active_sectors"];
		for ( size_t i = 0; i < sectors.size() && outManifest->map.active_sector_count < MISSION_MAX_SECTORS; ++i ) {
			if ( sectors[i].is_string() ) {
				CopyCStr(
					outManifest->map.active_sectors[outManifest->map.active_sector_count],
					MISSION_MAX_ID_LEN,
					sectors[i].get<std::string>()
				);
				outManifest->map.active_sector_count++;
			}
		}
	}

	// player
	if ( !doc.contains( "player" ) || !doc["player"].is_object() ) {
		SetErr( errBuf, errBufSize, "Missing player object" );
		return 0;
	}
	const json &playerObj = doc["player"];
	CopyCStr( outManifest->player.faction_id, sizeof( outManifest->player.faction_id ), GetStringOr( playerObj, "faction_id", "faction_attacker" ) );
	CopyCStr( outManifest->player.archetype_id, sizeof( outManifest->player.archetype_id ), GetStringOr( playerObj, "archetype_id", "" ) );
	CopyCStr( outManifest->player.model, sizeof( outManifest->player.model ), GetStringOr( playerObj, "model", "" ) );
	CopyCStr( outManifest->player.skin, sizeof( outManifest->player.skin ), GetStringOr( playerObj, "skin", "default" ) );
	outManifest->player.health = GetIntOr( playerObj, "health", 100 );
	outManifest->player.armor = GetIntOr( playerObj, "armor", 0 );
	CopyCStr( outManifest->player.spawn_tag, sizeof( outManifest->player.spawn_tag ), GetStringOr( playerObj, "spawn_tag", "" ) );
	CopyCStr( outManifest->player.starting_weapon, sizeof( outManifest->player.starting_weapon ), GetStringOr( playerObj, "starting_weapon", "" ) );
	if ( playerObj.contains( "weapons" ) && playerObj["weapons"].is_array() ) {
		const json &weapons = playerObj["weapons"];
		for ( size_t i = 0; i < weapons.size() && outManifest->player.weapon_count < MISSION_MAX_WEAPONS; ++i ) {
			if ( weapons[i].is_string() ) {
				CopyCStr(
					outManifest->player.weapons[outManifest->player.weapon_count],
					MISSION_MAX_ID_LEN,
					weapons[i].get<std::string>()
				);
				outManifest->player.weapon_count++;
			}
		}
	}

	// garrison
	if ( !doc.contains( "garrison" ) || !doc["garrison"].is_object() ) {
		SetErr( errBuf, errBufSize, "Missing garrison object" );
		return 0;
	}
	const json &garrisonObj = doc["garrison"];
	CopyCStr( outManifest->garrison.faction_id, sizeof( outManifest->garrison.faction_id ), GetStringOr( garrisonObj, "faction_id", "faction_defender" ) );
	outManifest->garrison.difficulty = GetIntOr( garrisonObj, "difficulty", 1 );
	CopyCStr( outManifest->garrison.initial_alert_state, sizeof( outManifest->garrison.initial_alert_state ), GetStringOr( garrisonObj, "initial_alert_state", "patrol" ) );
	outManifest->garrison.max_concurrent_npcs = GetIntOr( garrisonObj, "max_concurrent_npcs", 28 );
	outManifest->garrison.reinforcement_interval_sec = GetDoubleOr( garrisonObj, "reinforcement_interval_sec", 20.0 );
	outManifest->garrison.reinforcement_batch_size = GetIntOr( garrisonObj, "reinforcement_batch_size", 4 );
	if ( garrisonObj.contains( "troop_pool" ) && garrisonObj["troop_pool"].is_array() ) {
		const json &pool = garrisonObj["troop_pool"];
		for ( size_t i = 0; i < pool.size() && outManifest->garrison.troop_pool_count < MISSION_MAX_TROOP_TYPES; ++i ) {
			if ( !pool[i].is_object() ) {
				continue;
			}
			std::string unitTypeId = GetStringOr( pool[i], "unit_type_id", "" );
			if ( unitTypeId.empty() ) {
				continue;
			}
			missionTroopPoolEntry_t *entry = &outManifest->garrison.troop_pool[outManifest->garrison.troop_pool_count];
			CopyCStr( entry->unit_type_id, sizeof( entry->unit_type_id ), unitTypeId );
			entry->count = GetIntOr( pool[i], "count", 0 );
			if ( entry->count < 0 ) {
				entry->count = 0;
			}
			CopyCStr( entry->behavior, sizeof( entry->behavior ), GetStringOr( pool[i], "behavior", "patrol" ) );
			outManifest->garrison.troop_pool_count++;
		}
	}

	// objectives
	if ( !doc.contains( "objectives" ) || !doc["objectives"].is_array() || doc["objectives"].empty() ) {
		SetErr( errBuf, errBufSize, "Missing or empty objectives array" );
		return 0;
	}
	const json &objs = doc["objectives"];
	for ( size_t i = 0; i < objs.size() && outManifest->objective_count < MISSION_MAX_OBJECTIVES; ++i ) {
		if ( !objs[i].is_object() ) {
			continue;
		}
		const json &o = objs[i];
		missionObjectiveDef_t *dst = &outManifest->objectives[outManifest->objective_count];
		CopyCStr( dst->id, sizeof( dst->id ), GetStringOr( o, "id", "" ) );
		dst->type = ParseObjType( GetStringOr( o, "type", "" ) );
		dst->required = GetBoolIntOr( o, "required", 1 );
		CopyCStr( dst->slot_tag, sizeof( dst->slot_tag ), GetStringOr( o, "slot_tag", "" ) );
		CopyCStr( dst->label, sizeof( dst->label ), GetStringOr( o, "label", "" ) );

		if ( o.contains( "depends_on" ) && o["depends_on"].is_array() ) {
			const json &deps = o["depends_on"];
			for ( size_t d = 0; d < deps.size() && dst->depends_on_count < MISSION_MAX_DEPENDS; ++d ) {
				if ( deps[d].is_string() ) {
					CopyCStr( dst->depends_on[dst->depends_on_count], MISSION_MAX_ID_LEN, deps[d].get<std::string>() );
					dst->depends_on_count++;
				}
			}
		}

		dst->hack_duration_sec = 10.0;
		dst->hold_duration_sec = 2.0;
		dst->subdue_hp_pct = 0.25;
		dst->secure_duration_sec = 3.0;
		dst->require_escort = 1;
		dst->allow_lethal = 0;
		dst->health = 1000;

		if ( o.contains( "params" ) && o["params"].is_object() ) {
			const json &p = o["params"];
			dst->hack_duration_sec = GetDoubleOr( p, "hack_duration_sec", dst->hack_duration_sec );
			dst->hold_duration_sec = GetDoubleOr( p, "hold_duration_sec", dst->hold_duration_sec );
			dst->trigger_alert_on_start = GetBoolIntOr( p, "trigger_alert_on_start", 0 );
			dst->trigger_alert_on_complete = GetBoolIntOr( p, "trigger_alert_on_complete", 0 );
			CopyCStr( dst->unit_type_id, sizeof( dst->unit_type_id ), GetStringOr( p, "unit_type_id", "" ) );
			dst->allow_lethal = GetBoolIntOr( p, "allow_lethal", dst->allow_lethal );
			dst->subdue_hp_pct = GetDoubleOr( p, "subdue_hp_pct", dst->subdue_hp_pct );
			dst->secure_duration_sec = GetDoubleOr( p, "secure_duration_sec", dst->secure_duration_sec );
			dst->require_escort = GetBoolIntOr( p, "require_escort", dst->require_escort );
			CopyCStr( dst->prop_archetype, sizeof( dst->prop_archetype ), GetStringOr( p, "prop_archetype", "" ) );
			dst->health = GetIntOr( p, "health", dst->health );
		}

		outManifest->objective_count++;
	}

	if ( outManifest->objective_count == 0 ) {
		SetErr( errBuf, errBufSize, "No valid objective entries found" );
		return 0;
	}

	// runtime (optional)
	outManifest->runtime.auto_quit_on_end = 1;
	outManifest->runtime.end_screen_delay_sec = 5.0;
	if ( doc.contains( "runtime" ) && doc["runtime"].is_object() ) {
		const json &rt = doc["runtime"];
		CopyCStr( outManifest->runtime.result_output_path, sizeof( outManifest->runtime.result_output_path ),
			GetStringOr( rt, "result_output_path", "" ) );
		outManifest->runtime.auto_quit_on_end = GetBoolIntOr( rt, "auto_quit_on_end", 1 );
		outManifest->runtime.end_screen_delay_sec = GetDoubleOr( rt, "end_screen_delay_sec", 5.0 );
		CopyCStr( outManifest->runtime.renderer_profile, sizeof( outManifest->runtime.renderer_profile ),
			GetStringOr( rt, "renderer_profile", "vulkan_high" ) );
	}

	SetErr( errBuf, errBufSize, "" );
	return 1;
}

extern "C" int G_Mission_SerializeResultJson( const missionResult_t *result, char *outBuf, int outBufSize ) {
	if ( !result || !outBuf || outBufSize <= 0 ) {
		return -1;
	}

	json doc;
	doc["schema_version"] = result->schema_version ? result->schema_version : MISSION_SCHEMA_VERSION;
	doc["mission_id"] = result->mission_id;
	doc["status"] = MissionStatusToStr( result->status );
	doc["end_reason"] = result->end_reason;
	doc["duration_sec"] = result->duration_sec;

	doc["player_outcome"] = {
		{ "survived", result->player_outcome.survived != 0 },
		{ "extracted", result->player_outcome.extracted != 0 },
		{ "health_remaining", result->player_outcome.health_remaining },
		{ "armor_remaining", result->player_outcome.armor_remaining }
	};

	json objsArr = json::array();
	for ( int i = 0; i < result->objective_count && i < MISSION_MAX_OBJECTIVES; ++i ) {
		const missionObjOutcome_t &o = result->objectives[i];
		json jObj;
		jObj["id"] = o.id;
		jObj["type"] = ObjTypeToStr( o.type );
		jObj["status"] = ObjStatusToStr( o.status );
		jObj["progress"] = o.progress;
		if ( o.has_completed_at ) {
			jObj["completed_at_sec"] = o.completed_at_sec;
		} else {
			jObj["completed_at_sec"] = nullptr;
		}
		json details = json::object();
		if ( o.type == MISSION_OBJ_EXTRACT_ZONE ) {
			json escorted = json::array();
			for ( int e = 0; e < o.escorted_target_count && e < MISSION_MAX_ESCORT_TARGETS; ++e ) {
				escorted.push_back( o.escorted_targets[e] );
			}
			details["escorted_targets"] = escorted;
		}
		jObj["details"] = details;
		objsArr.push_back( jObj );
	}
	doc["objectives"] = objsArr;

	json byUnitArr = json::array();
	for ( int i = 0; i < result->garrison_outcome.unit_type_count && i < MISSION_MAX_TROOP_TYPES; ++i ) {
		const missionUnitOutcome_t &u = result->garrison_outcome.by_unit_type[i];
		byUnitArr.push_back({
			{ "unit_type_id", u.unit_type_id },
			{ "initial", u.initial },
			{ "killed", u.killed },
			{ "incapacitated", u.incapacitated },
			{ "remaining", u.remaining }
		});
	}
	doc["garrison_outcome"] = {
		{ "initial_total", result->garrison_outcome.initial_total },
		{ "spawned_total", result->garrison_outcome.spawned_total },
		{ "killed_total", result->garrison_outcome.killed_total },
		{ "incapacitated_total", result->garrison_outcome.incapacitated_total },
		{ "remaining_pool", result->garrison_outcome.remaining_pool },
		{ "remaining_active", result->garrison_outcome.remaining_active },
		{ "by_unit_type", byUnitArr }
	};

	json telemetry;
	telemetry["alert_raised"] = ( result->telemetry.alert_raised != 0 );
	if ( result->telemetry.has_alert_raised_at ) {
		telemetry["alert_raised_at_sec"] = result->telemetry.alert_raised_at_sec;
	} else {
		telemetry["alert_raised_at_sec"] = nullptr;
	}
	telemetry["error_message"] = result->telemetry.error_message;
	doc["telemetry"] = telemetry;

	std::string text = doc.dump( 2 ) + "\n";
	if ( static_cast<int>( text.size() ) >= outBufSize ) {
		outBuf[0] = '\0';
		return -1;
	}

	std::memcpy( outBuf, text.data(), text.size() );
	outBuf[text.size()] = '\0';
	return static_cast<int>( text.size() );
}

extern "C" int G_Mission_ParseUnitDefJson( const char *jsonText, missionUnitDef_t *outDef, char *errBuf, int errBufSize ) {
	if ( !jsonText || !outDef ) {
		SetErr( errBuf, errBufSize, "NULL unit definition text or output struct" );
		return 0;
	}

	std::memset( outDef, 0, sizeof( *outDef ) );

	json doc = json::parse( jsonText, nullptr, false );
	if ( doc.is_discarded() || !doc.is_object() ) {
		SetErr( errBuf, errBufSize, "Malformed unit definition JSON or root is not an object" );
		return 0;
	}

	int schemaVersion = GetIntOr( doc, "schema_version", 0 );
	if ( schemaVersion != MISSION_SCHEMA_VERSION ) {
		SetErr( errBuf, errBufSize, "Unsupported unit definition schema_version (expected 1)" );
		return 0;
	}
	outDef->schema_version = schemaVersion;

	std::string unitTypeId = GetStringOr( doc, "unit_type_id", "" );
	if ( unitTypeId.empty() ) {
		SetErr( errBuf, errBufSize, "Missing or empty unit_type_id" );
		return 0;
	}
	std::string npcTemplate = GetStringOr( doc, "npc_template", "" );
	if ( npcTemplate.empty() ) {
		SetErr( errBuf, errBufSize, "Missing or empty npc_template" );
		return 0;
	}

	CopyCStr( outDef->unit_type_id, sizeof( outDef->unit_type_id ), unitTypeId );
	CopyCStr( outDef->npc_template, sizeof( outDef->npc_template ), npcTemplate );
	CopyCStr( outDef->faction_role, sizeof( outDef->faction_role ), GetStringOr( doc, "faction_role", "defender" ) );
	CopyCStr( outDef->model, sizeof( outDef->model ), GetStringOr( doc, "model", "" ) );
	CopyCStr( outDef->skin, sizeof( outDef->skin ), GetStringOr( doc, "skin", "" ) );
	CopyCStr( outDef->default_behavior, sizeof( outDef->default_behavior ), GetStringOr( doc, "default_behavior", "patrol" ) );
	outDef->reinforceable = GetBoolIntOr( doc, "reinforceable", 1 );

	if ( doc.contains( "stats" ) && doc["stats"].is_object() ) {
		const json &st = doc["stats"];
		outDef->health = GetIntOr( st, "health", 0 );
		outDef->armor = GetIntOr( st, "armor", 0 );
		outDef->aim = GetIntOr( st, "aim", 0 );
		outDef->reactions = GetIntOr( st, "reactions", 0 );
		outDef->visrange = GetIntOr( st, "visrange", 0 );
		outDef->earshot = GetIntOr( st, "earshot", 0 );
		outDef->aggression = GetIntOr( st, "aggression", 0 );
	}

	if ( doc.contains( "weapons" ) && doc["weapons"].is_array() ) {
		const json &weaps = doc["weapons"];
		for ( size_t i = 0; i < weaps.size() && outDef->weapon_count < MISSION_MAX_WEAPONS; ++i ) {
			if ( weaps[i].is_string() ) {
				CopyCStr( outDef->weapons[outDef->weapon_count], MISSION_MAX_ID_LEN, weaps[i].get<std::string>() );
				outDef->weapon_count++;
			}
		}
	}

	SetErr( errBuf, errBufSize, "" );
	return 1;
}
