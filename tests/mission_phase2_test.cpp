// mission_phase2_test.cpp -- Standalone C++11 unit test for Phase 2 unit catalog & 100-troop manifest

#include "mission/mission_types.h"
#include "nlohmann/json.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

extern "C" int G_Mission_ParseManifestJson( const char *jsonText, missionManifest_t *outManifest, char *errBuf, int errBufSize );
extern "C" int G_Mission_ParseUnitDefJson( const char *jsonText, missionUnitDef_t *outDef, char *errBuf, int errBufSize );
extern "C" int G_Mission_ParseTransportCatalogJson( const char *jsonText, const char *factionId, missionTransportDef_t *outDef, char *errBuf, int errBufSize );

static std::string LoadFile( const char *path ) {
	std::ifstream f( path );
	assert( f.is_open() );
	std::stringstream ss;
	ss << f.rdbuf();
	return ss.str();
}

int main() {
	char err[MISSION_MAX_ERROR_LEN] = { 0 };

	// 1. Parse all three generic unit definition fixtures
	{
		missionUnitDef_t u;
		std::string txt = LoadFile( "tests/fixtures/units/trooper_standard.json" );
		assert( G_Mission_ParseUnitDefJson( txt.c_str(), &u, err, sizeof( err ) ) == 1 );
		assert( u.schema_version == 1 );
		assert( std::strcmp( u.unit_type_id, "trooper_standard" ) == 0 );
		assert( std::strcmp( u.npc_template, "base_ranged_trooper" ) == 0 );
		assert( std::strcmp( u.faction_role, "defender" ) == 0 );
		assert( u.health == 60 );
		assert( u.aim == 3 );
		assert( u.weapon_count == 1 );
		assert( std::strcmp( u.weapons[0], "weapon_carbine" ) == 0 );
		assert( std::strcmp( u.default_behavior, "patrol" ) == 0 );
		assert( u.reinforceable == 1 );
	}
	{
		missionUnitDef_t u;
		std::string txt = LoadFile( "tests/fixtures/units/trooper_heavy.json" );
		assert( G_Mission_ParseUnitDefJson( txt.c_str(), &u, err, sizeof( err ) ) == 1 );
		assert( u.health == 110 );
		assert( u.armor == 40 );
		assert( u.weapon_count == 2 );
		assert( std::strcmp( u.weapons[1], "weapon_detonator" ) == 0 );
	}
	{
		missionUnitDef_t u;
		std::string txt = LoadFile( "tests/fixtures/units/officer_commander.json" );
		assert( G_Mission_ParseUnitDefJson( txt.c_str(), &u, err, sizeof( err ) ) == 1 );
		assert( u.visrange == 1280 );
		assert( u.reactions == 4 );
	}

	// 2. Defaults & validation errors
	{
		missionUnitDef_t u;
		std::string minimal = R"({"schema_version":1,"unit_type_id":"scout_a","npc_template":"base_scout"})";
		assert( G_Mission_ParseUnitDefJson( minimal.c_str(), &u, err, sizeof( err ) ) == 1 );
		assert( std::strcmp( u.faction_role, "defender" ) == 0 );
		assert( std::strcmp( u.default_behavior, "patrol" ) == 0 );
		assert( u.reinforceable == 1 );
		assert( u.health == 0 );

		std::string badSchema = R"({"schema_version":2,"unit_type_id":"scout_a","npc_template":"base_scout"})";
		assert( G_Mission_ParseUnitDefJson( badSchema.c_str(), &u, err, sizeof( err ) ) == 0 );

		std::string missingTemplate = R"({"schema_version":1,"unit_type_id":"scout_a"})";
		assert( G_Mission_ParseUnitDefJson( missingTemplate.c_str(), &u, err, sizeof( err ) ) == 0 );
	}

	// 3. Transport catalog selects the player faction and rejects unsafe models or bounds.
	{
		missionTransportDef_t transport;
		const char *catalog = R"({"schema_version":1,"factions":{
			"faction_a":{"model":"models/vehicles/a.md3","radius":48,"height":60,"floor_offset":10,"scale_percent":50},
			"faction_b":{"model":"models/vehicles/b.md3","radius":80,"height":100,"floor_offset":20}
		}})";
		assert( G_Mission_ParseTransportCatalogJson( catalog, "faction_a", &transport, err, sizeof( err ) ) );
		assert( std::strcmp( transport.model, "models/vehicles/a.md3" ) == 0 && transport.scale_percent == 50 );
		assert( G_Mission_ParseTransportCatalogJson( catalog, "faction_b", &transport, err, sizeof( err ) ) );
		assert( std::strcmp( transport.model, "models/vehicles/b.md3" ) == 0 && transport.scale_percent == 100 );
		assert( G_Mission_ParseTransportCatalogJson(
			R"({"schema_version":1,"factions":{"a":{"model":"models/a.md3","radius":1024,"height":1024,"floor_offset":260}}})",
			"a", &transport, err, sizeof( err ) ) );
		assert( G_Mission_ParseTransportCatalogJson(
			R"({"schema_version":1,"factions":{"a":{"model":"models/a.md3","radius":100,"height":100,"floor_offset":50,"collision_boxes":[[20,0,0,20,30]]}}})",
			"a", &transport, err, sizeof( err ) ) );
		assert( transport.box_count == 1 && transport.boxes[0].center[0] == 20 && transport.boxes[0].half_height == 30 );
		assert( !G_Mission_ParseTransportCatalogJson(
			R"({"schema_version":1,"factions":{"a":{"model":"models/a.md3","radius":100,"height":100,"floor_offset":50,"collision_boxes":[]}}})",
			"a", &transport, err, sizeof( err ) ) );
		assert( !G_Mission_ParseTransportCatalogJson(
			R"({"schema_version":1,"factions":{"a":{"model":"models/a.md3","radius":100,"height":100,"floor_offset":50,"collision_boxes":[[80,0,0,20,30]]}}})",
			"a", &transport, err, sizeof( err ) ) );
		assert( !G_Mission_ParseTransportCatalogJson(
			R"({"schema_version":1,"factions":{"a":{"model":"models/a.md3","radius":100,"height":100,"floor_offset":50,"collision_boxes":[[0,0,40,20,20]]}}})",
			"a", &transport, err, sizeof( err ) ) );
		assert( !G_Mission_ParseTransportCatalogJson(
			R"({"schema_version":1,"factions":{"a":{"model":"models/a.md3","radius":500,"height":500,"floor_offset":250,"collision_boxes":[[0,0,0,181,20]]}}})",
			"a", &transport, err, sizeof( err ) ) );
		assert( !G_Mission_ParseTransportCatalogJson(
			R"({"schema_version":1,"factions":{"a":{"model":"models/a.md3","radius":1025,"height":727,"floor_offset":260}}})",
			"a", &transport, err, sizeof( err ) ) );
		assert( !G_Mission_ParseTransportCatalogJson(
			R"({"schema_version":1,"factions":{"a":{"model":"models/a.md3","radius":523,"height":1025,"floor_offset":260}}})",
			"a", &transport, err, sizeof( err ) ) );
		assert( !G_Mission_ParseTransportCatalogJson( catalog, "unknown", &transport, err, sizeof( err ) ) );
		assert( !G_Mission_ParseTransportCatalogJson(
			R"({"schema_version":1,"factions":{"a":{"model":"models/../a.md3","radius":48,"height":60,"floor_offset":10}}})",
			"a", &transport, err, sizeof( err ) ) );
		assert( !G_Mission_ParseTransportCatalogJson(
			R"({"schema_version":1,"factions":{"a":{"model":"models/a.md3","radius":48,"height":60,"floor_offset":61}}})",
			"a", &transport, err, sizeof( err ) ) );
		assert( !G_Mission_ParseTransportCatalogJson(
			R"({"schema_version":1,"factions":{"a":{"model":"models/a.md3","radius":48,"height":60,"floor_offset":10,"scale_percent":"50"}}})",
			"a", &transport, err, sizeof( err ) ) );
		assert( !G_Mission_ParseTransportCatalogJson(
			R"({"schema_version":1,"factions":{"a":{"model":"models/a.md3","radius":48,"height":60,"floor_offset":10,"scale_percent":4294967396}}})",
			"a", &transport, err, sizeof( err ) ) );
	}

	// 4. Parse 100-troop garrison stress manifest fixture
	{
		missionManifest_t m;
		std::string txt = LoadFile( "tests/fixtures/mission_manifest_garrison_stress.json" );
		assert( G_Mission_ParseManifestJson( txt.c_str(), &m, err, sizeof( err ) ) == 1 );
		assert( m.garrison.max_concurrent_npcs == 28 );
		assert( m.garrison.reinforcement_batch_size == 6 );
		int total = 0;
		for ( int i = 0; i < m.garrison.troop_pool_count; ++i ) {
			total += m.garrison.troop_pool[i].count;
		}
		assert( total == 100 );
	}

	std::printf( "PASS: mission_phase2_test (unit catalog + 100-troop manifest)\n" );
	return 0;
}
