// g_mission_json.cpp -- C++11 JSON codec for generic mission manifest/result structs

#include "nlohmann/json.hpp"
#include "mission/mission_types.h"

#include <cstdio>
#include <cstring>
#include <cmath>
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
	outManifest->player.has_health = ( playerObj.contains( "health" ) && playerObj["health"].is_number_integer() && playerObj["health"].get<int>() > 0 ) ? 1 : 0;
	outManifest->player.has_armor = ( playerObj.contains( "armor" ) && playerObj["armor"].is_number_integer() && playerObj["armor"].get<int>() >= 0 ) ? 1 : 0;
	outManifest->player.health = GetIntOr( playerObj, "health", 100 );
	outManifest->player.armor = GetIntOr( playerObj, "armor", 0 );
	if ( playerObj.contains( "attributes" ) && playerObj["attributes"].is_object() ) {
		const json &attr = playerObj["attributes"];
		std::string alignStr = GetStringOr( attr, "alignment", "none" );
		outManifest->player.attributes.present = 1;
		outManifest->player.attributes.combat = GetIntOr( attr, "combat", 50 );
		outManifest->player.attributes.espionage = GetIntOr( attr, "espionage", 0 );
		outManifest->player.attributes.force_rating = GetIntOr( attr, "force_rating", 0 );
		if ( !alignStr.empty() && ( alignStr == "light" || alignStr == "LIGHT" || alignStr == "Light" ) ) {
			outManifest->player.attributes.alignment = MISSION_ALIGN_LIGHT;
		} else if ( !alignStr.empty() && ( alignStr == "dark" || alignStr == "DARK" || alignStr == "Dark" ) ) {
			outManifest->player.attributes.alignment = MISSION_ALIGN_DARK;
		} else {
			outManifest->player.attributes.alignment = MISSION_ALIGN_NONE;
		}
	}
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

extern "C" int G_Mission_ParseTransportCatalogJson( const char *jsonText, const char *factionId, missionTransportDef_t *outDef, char *errBuf, int errBufSize ) {
	if ( !jsonText || !factionId || !outDef ) {
		SetErr( errBuf, errBufSize, "NULL transport catalog input" );
		return 0;
	}
	std::memset( outDef, 0, sizeof( *outDef ) );
	json doc = json::parse( jsonText, nullptr, false );
	if ( doc.is_discarded() || !doc.is_object() || !doc.contains( "schema_version" ) ||
		!doc["schema_version"].is_number_integer() || doc["schema_version"] != 1 ||
		!doc.contains( "factions" ) || !doc["factions"].is_object() ) {
		SetErr( errBuf, errBufSize, "Invalid transport catalog" );
		return 0;
	}
	const json &factions = doc["factions"];
	if ( !factions.contains( factionId ) || !factions[factionId].is_object() ) {
		SetErr( errBuf, errBufSize, "No transport definition for player faction" );
		return 0;
	}
	const json &entry = factions[factionId];
	std::string model = GetStringOr( entry, "model", "" );
	if ( !IsSafeTemplateId( model ) || model.compare( 0, 7, "models/" ) != 0 ||
		model.size() < 5 || model.compare( model.size() - 4, 4, ".md3" ) != 0 ) {
		SetErr( errBuf, errBufSize, "Transport model must be a safe models/*.md3 path shorter than 64 characters" );
		return 0;
	}
	double radius = GetDoubleOr( entry, "radius", -1.0 );
	double height = GetDoubleOr( entry, "height", -1.0 );
	double floorOffset = GetDoubleOr( entry, "floor_offset", -1.0 );
	if ( entry.contains( "scale_percent" ) && !entry["scale_percent"].is_number_integer() ) {
		SetErr( errBuf, errBufSize, "Invalid transport scale" );
		return 0;
	}
	double scale = GetDoubleOr( entry, "scale_percent", 100.0 );
	if ( !std::isfinite( radius ) || radius < 8.0 || radius > 1024.0 ||
		!std::isfinite( height ) || height < 8.0 || height > 1024.0 ||
		!std::isfinite( floorOffset ) || floorOffset < 0.0 || floorOffset > height ||
		scale < 1 || scale > 1000 ) {
		SetErr( errBuf, errBufSize, "Invalid transport bounds or scale" );
		return 0;
	}
	CopyCStr( outDef->model, sizeof( outDef->model ), model );
	outDef->radius = static_cast<float>( radius );
	outDef->height = static_cast<float>( height );
	outDef->floor_offset = static_cast<float>( floorOffset );
	outDef->scale_percent = static_cast<int>( scale );
	if ( entry.contains( "collision_boxes" ) ) {
		const json &boxes = entry["collision_boxes"];
		if ( !boxes.is_array() || boxes.empty() || boxes.size() > MISSION_MAX_TRANSPORT_BOXES ) {
			SetErr( errBuf, errBufSize, "Invalid transport collision boxes" );
			return 0;
		}
		for ( const auto &box : boxes ) {
			if ( !box.is_array() || box.size() != 5 ) {
				SetErr( errBuf, errBufSize, "Invalid transport collision box" );
				return 0;
			}
			for ( const auto &value : box ) {
				if ( !value.is_number_integer() || value.get<double>() < -2048 || value.get<double>() > 2048 ) {
					SetErr( errBuf, errBufSize, "Invalid transport collision box value" );
					return 0;
				}
			}
			const double x = box[0].get<double>(), y = box[1].get<double>(), z = box[2].get<double>();
			const int boxRadius = box[3].get<int>(), halfHeight = box[4].get<int>();
			if ( boxRadius < 1 || boxRadius > 180 || halfHeight < 1 || halfHeight > 223 ||
				std::hypot( x, y ) + std::ceil( boxRadius * 1.414214 ) > radius ||
				z - halfHeight < -floorOffset || z + halfHeight > height - floorOffset ) {
				SetErr( errBuf, errBufSize, "Transport collision box exceeds supported bounds" );
				return 0;
			}
			missionTransportBox_t &outBox = outDef->boxes[outDef->box_count++];
			outBox.center[0] = static_cast<float>( x );
			outBox.center[1] = static_cast<float>( y );
			outBox.center[2] = static_cast<float>( z );
			outBox.radius = boxRadius;
			outBox.half_height = halfHeight;
		}
	}
	SetErr( errBuf, errBufSize, "" );
	return 1;
}

namespace {

static void AddUniqueWeapon( missionResolvedLoadout_t *out, const char *weaponId ) {
	if ( !out || !weaponId || !weaponId[0] ) {
		return;
	}
	for ( int i = 0; i < out->weapon_count; ++i ) {
		if ( std::strcmp( out->weapons[i], weaponId ) == 0 ) {
			return;
		}
	}
	if ( out->weapon_count < MISSION_MAX_WEAPONS ) {
		CopyCStr( out->weapons[out->weapon_count], MISSION_MAX_ID_LEN, weaponId );
		out->weapon_count++;
	}
}

static bool HasWeaponInLoadout( const missionResolvedLoadout_t *out, const char *weaponId ) {
	for ( int i = 0; i < out->weapon_count; ++i ) {
		if ( std::strcmp( out->weapons[i], weaponId ) == 0 ) {
			return true;
		}
	}
	return false;
}

struct ForcePurchase {
	int power;
	int rank;
};

static void TryBuyPower( missionResolvedLoadout_t *out, const int costTable[MISSION_NUM_FORCE_POWERS][4], int *remaining, int power, int rank ) {
	if ( power < 0 || power >= MISSION_NUM_FORCE_POWERS || rank < 1 || rank > 3 ) {
		return;
	}
	if ( out->force_power_level[power] != rank - 1 ) {
		return;
	}
	int cost = costTable[power][rank];
	if ( cost <= *remaining ) {
		out->force_power_level[power] = rank;
		*remaining -= cost;
		out->force_points_spent += cost;
	}
}

} // namespace

extern "C" void G_Mission_ResolvePlayerLoadout( const missionPlayerDef_t *player, missionType_t missionType, missionResolvedLoadout_t *out ) {
	if ( !out ) {
		return;
	}
	std::memset( out, 0, sizeof( *out ) );
	if ( !player ) {
		out->health = 100;
		out->armor = 0;
		return;
	}

	// Force power indices match forcePowers_t in codemp/qcommon/q_shared.h (0..17)
	enum {
		M_FP_HEAL = 0,
		M_FP_LEVITATION = 1,
		M_FP_SPEED = 2,
		M_FP_PUSH = 3,
		M_FP_PULL = 4,
		M_FP_TELEPATHY = 5,
		M_FP_GRIP = 6,
		M_FP_LIGHTNING = 7,
		M_FP_RAGE = 8,
		M_FP_PROTECT = 9,
		M_FP_ABSORB = 10,
		M_FP_TEAM_HEAL = 11,
		M_FP_TEAM_FORCE = 12,
		M_FP_DRAIN = 13,
		M_FP_SEE = 14,
		M_FP_SABER_OFFENSE = 15,
		M_FP_SABER_DEFENSE = 16,
		M_FP_SABERTHROW = 17
	};

	// Costs match bgForcePowerCost in codemp/game/bg_misc.c verbatim
	static const int kForceCost[MISSION_NUM_FORCE_POWERS][4] = {
		{ 0, 2, 4, 6 }, // M_FP_HEAL
		{ 0, 0, 2, 6 }, // M_FP_LEVITATION
		{ 0, 2, 4, 6 }, // M_FP_SPEED
		{ 0, 1, 3, 6 }, // M_FP_PUSH
		{ 0, 1, 3, 6 }, // M_FP_PULL
		{ 0, 4, 6, 8 }, // M_FP_TELEPATHY
		{ 0, 1, 3, 6 }, // M_FP_GRIP
		{ 0, 2, 5, 8 }, // M_FP_LIGHTNING
		{ 0, 4, 6, 8 }, // M_FP_RAGE
		{ 0, 2, 5, 8 }, // M_FP_PROTECT
		{ 0, 1, 3, 6 }, // M_FP_ABSORB
		{ 0, 1, 3, 6 }, // M_FP_TEAM_HEAL (never purchased solo)
		{ 0, 1, 3, 6 }, // M_FP_TEAM_FORCE (never purchased solo)
		{ 0, 2, 4, 6 }, // M_FP_DRAIN
		{ 0, 2, 5, 8 }, // M_FP_SEE
		{ 0, 1, 5, 8 }, // M_FP_SABER_OFFENSE
		{ 0, 1, 5, 8 }, // M_FP_SABER_DEFENSE
		{ 0, 4, 6, 8 }  // M_FP_SABERTHROW
	};

	// Backwards-compatible legacy path when player.attributes is absent
	if ( !player->attributes.present ) {
		out->health = ( player->health > 0 ) ? player->health : 100;
		out->armor = ( player->armor >= 0 ) ? player->armor : 0;
		for ( int i = 0; i < player->weapon_count && i < MISSION_MAX_WEAPONS; ++i ) {
			AddUniqueWeapon( out, player->weapons[i] );
		}
		if ( player->starting_weapon[0] ) {
			CopyCStr( out->starting_weapon, sizeof( out->starting_weapon ), player->starting_weapon );
		} else if ( out->weapon_count > 0 ) {
			CopyCStr( out->starting_weapon, sizeof( out->starting_weapon ), out->weapons[0] );
		}
		return;
	}

	const int combat = player->attributes.combat;
	const int espionage = player->attributes.espionage;
	const int forceRating = player->attributes.force_rating;
	const bool hasBlade = ( forceRating >= 80 );

	// 1. Health & Shields (armor) from combat skill (floor 25 HP; >100 adds shields capped at 100)
	if ( player->has_health ) {
		out->health = player->health;
	} else if ( combat <= 100 ) {
		int hp = combat;
		if ( hp < 25 ) hp = 25;
		out->health = hp;
	} else {
		out->health = 100;
	}

	if ( player->has_armor ) {
		out->armor = player->armor;
	} else if ( combat > 100 ) {
		int shields = combat - 100;
		if ( shields > 100 ) shields = 100;
		out->armor = shields;
	} else {
		out->armor = 0;
	}

	// 2. Force rank & 8-tier mastery point budget
	out->force_configured = 1;
	if ( forceRating < 10 ) {
		out->force_rank = 0;
		out->force_points_budget = 0;
	} else if ( forceRating < 20 ) {
		out->force_rank = 1;
		out->force_points_budget = 5;
	} else if ( forceRating < 40 ) {
		out->force_rank = 2;
		out->force_points_budget = 10;
	} else if ( forceRating < 60 ) {
		out->force_rank = 3;
		out->force_points_budget = 20;
	} else if ( forceRating < 80 ) {
		out->force_rank = 4;
		out->force_points_budget = 30;
	} else if ( forceRating < 100 ) {
		out->force_rank = 5;
		out->force_points_budget = 50;
	} else if ( forceRating < 120 ) {
		out->force_rank = 6;
		out->force_points_budget = 75;
	} else {
		out->force_rank = 7;
		out->force_points_budget = 100;
	}

	if ( out->force_rank >= 1 ) {
		const bool isDark = ( player->attributes.alignment == MISSION_ALIGN_DARK );
		const bool isEspionage = ( missionType == MISSION_TYPE_ESPIONAGE );
		int remaining = out->force_points_budget;

		out->force_side = isDark ? 2 : 1;
		// Free rank-1 Force Jump for Force users (0 cost in bgForcePowerCost)
		out->force_power_level[M_FP_LEVITATION] = 1;

		// Deterministic tiered purchase list (no team powers, no opposite-side powers)
		ForcePurchase plan[64];
		int planCount = 0;
		auto pushBuy = [&plan, &planCount]( int p, int r ) {
			if ( planCount < 64 ) {
				plan[planCount].power = p;
				plan[planCount].rank = r;
				planCount++;
			}
		};

		// Blade fundamentals first for force_rating >= 80 (rank 5+)
		if ( hasBlade ) {
			pushBuy( M_FP_SABER_OFFENSE, 1 );
			pushBuy( M_FP_SABER_DEFENSE, 1 );
		}

		// Pass 1: Rank 1 core & alignment essentials
		if ( isEspionage ) {
			pushBuy( M_FP_SEE, 1 );
			pushBuy( M_FP_SPEED, 1 );
			if ( !isDark ) {
				pushBuy( M_FP_TELEPATHY, 1 );
			}
		}
		pushBuy( M_FP_PUSH, 1 );
		pushBuy( M_FP_PULL, 1 );
		if ( !isEspionage ) {
			pushBuy( M_FP_SEE, 1 );
			pushBuy( M_FP_SPEED, 1 );
		}
		if ( isDark ) {
			pushBuy( M_FP_GRIP, 1 );
			pushBuy( M_FP_LIGHTNING, 1 );
			pushBuy( M_FP_DRAIN, 1 );
			pushBuy( M_FP_RAGE, 1 );
		} else {
			pushBuy( M_FP_HEAL, 1 );
			pushBuy( M_FP_ABSORB, 1 );
			pushBuy( M_FP_PROTECT, 1 );
			if ( !isEspionage ) {
				pushBuy( M_FP_TELEPATHY, 1 );
			}
		}

		// Pass 2: Rank 2 upgrades (+ Saber Throw 1 for blade bearers)
		if ( hasBlade ) {
			pushBuy( M_FP_SABER_OFFENSE, 2 );
			pushBuy( M_FP_SABER_DEFENSE, 2 );
			pushBuy( M_FP_SABERTHROW, 1 );
		}
		pushBuy( M_FP_LEVITATION, 2 );
		if ( isEspionage ) {
			pushBuy( M_FP_SPEED, 2 );
			pushBuy( M_FP_SEE, 2 );
			if ( !isDark ) {
				pushBuy( M_FP_TELEPATHY, 2 );
			}
		}
		if ( isDark ) {
			pushBuy( M_FP_GRIP, 2 );
			pushBuy( M_FP_LIGHTNING, 2 );
			pushBuy( M_FP_DRAIN, 2 );
			pushBuy( M_FP_RAGE, 2 );
		} else {
			pushBuy( M_FP_HEAL, 2 );
			pushBuy( M_FP_PROTECT, 2 );
			pushBuy( M_FP_ABSORB, 2 );
			if ( !isEspionage ) {
				pushBuy( M_FP_TELEPATHY, 2 );
			}
		}
		pushBuy( M_FP_PUSH, 2 );
		pushBuy( M_FP_PULL, 2 );
		if ( !isEspionage ) {
			pushBuy( M_FP_SPEED, 2 );
			pushBuy( M_FP_SEE, 2 );
		}

		// Pass 3: Rank 3 mastery
		if ( hasBlade ) {
			pushBuy( M_FP_SABER_OFFENSE, 3 );
			pushBuy( M_FP_SABER_DEFENSE, 3 );
			pushBuy( M_FP_SABERTHROW, 2 );
		}
		pushBuy( M_FP_LEVITATION, 3 );
		if ( isDark ) {
			pushBuy( M_FP_LIGHTNING, 3 );
			pushBuy( M_FP_GRIP, 3 );
			pushBuy( M_FP_DRAIN, 3 );
			pushBuy( M_FP_RAGE, 3 );
		} else {
			pushBuy( M_FP_HEAL, 3 );
			pushBuy( M_FP_PROTECT, 3 );
			pushBuy( M_FP_ABSORB, 3 );
			pushBuy( M_FP_TELEPATHY, 3 );
		}
		pushBuy( M_FP_PUSH, 3 );
		pushBuy( M_FP_PULL, 3 );
		pushBuy( M_FP_SPEED, 3 );
		pushBuy( M_FP_SEE, 3 );
		if ( hasBlade ) {
			pushBuy( M_FP_SABERTHROW, 3 );
		}

		for ( int i = 0; i < planCount; ++i ) {
			TryBuyPower( out, kForceCost, &remaining, plan[i].power, plan[i].rank );
		}
	}

	// 3. Weapon allocation from combat, espionage, and Force blade threshold
	if ( player->weapon_count > 0 ) {
		for ( int i = 0; i < player->weapon_count && i < MISSION_MAX_WEAPONS; ++i ) {
			AddUniqueWeapon( out, player->weapons[i] );
		}
	} else {
		AddUniqueWeapon( out, "weapon_sidearm" );
		if ( hasBlade ) {
			AddUniqueWeapon( out, "weapon_blade" );
		}
		if ( combat >= 50 )  AddUniqueWeapon( out, "weapon_carbine" );
		if ( combat >= 65 )  AddUniqueWeapon( out, "weapon_shotgun" );
		if ( combat >= 80 )  AddUniqueWeapon( out, "weapon_repeater" );
		if ( combat >= 95 )  AddUniqueWeapon( out, "weapon_emp" );
		if ( combat >= 110 ) AddUniqueWeapon( out, "weapon_launcher" );

		if ( espionage >= 50 ) AddUniqueWeapon( out, "weapon_detonator" );
		if ( espionage >= 65 ) AddUniqueWeapon( out, "weapon_mine" );
		if ( espionage >= 75 ) AddUniqueWeapon( out, "weapon_sniper" );
		if ( espionage >= 90 ) AddUniqueWeapon( out, "weapon_satchel" );
	}

	if ( player->starting_weapon[0] && HasWeaponInLoadout( out, player->starting_weapon ) ) {
		CopyCStr( out->starting_weapon, sizeof( out->starting_weapon ), player->starting_weapon );
	} else if ( hasBlade && combat < 50 && HasWeaponInLoadout( out, "weapon_blade" ) ) {
		CopyCStr( out->starting_weapon, sizeof( out->starting_weapon ), "weapon_blade" );
	} else if ( HasWeaponInLoadout( out, "weapon_carbine" ) ) {
		CopyCStr( out->starting_weapon, sizeof( out->starting_weapon ), "weapon_carbine" );
	} else if ( HasWeaponInLoadout( out, "weapon_sidearm" ) ) {
		CopyCStr( out->starting_weapon, sizeof( out->starting_weapon ), "weapon_sidearm" );
	} else if ( out->weapon_count > 0 ) {
		CopyCStr( out->starting_weapon, sizeof( out->starting_weapon ), out->weapons[0] );
	}
}
