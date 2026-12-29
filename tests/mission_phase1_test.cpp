// mission_phase1_test.cpp -- Standalone C++11 unit test for mission JSON codec

#include "mission/mission_types.h"
#include "nlohmann/json.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

extern "C" int G_Mission_ParseManifestJson( const char *jsonText, missionManifest_t *outManifest, char *errBuf, int errBufSize );
extern "C" int G_Mission_SerializeResultJson( const missionResult_t *result, char *outBuf, int outBufSize );

static std::string LoadFile( const char *path ) {
	std::ifstream f( path );
	assert( f.is_open() );
	std::stringstream ss;
	ss << f.rdbuf();
	return ss.str();
}

static bool ApproxEq( double a, double b ) {
	return std::fabs( a - b ) < 1e-6;
}

int main() {
	// 1. Parse valid espionage fixture
	std::string fixtureText = LoadFile( "tests/fixtures/mission_manifest_espionage.json" );
	missionManifest_t m;
	char err[MISSION_MAX_ERROR_LEN] = { 0 };

	int ok = G_Mission_ParseManifestJson( fixtureText.c_str(), &m, err, sizeof( err ) );
	assert( ok == 1 );
	assert( err[0] == '\0' );
	assert( m.schema_version == 1 );
	assert( std::strcmp( m.mission_id, "op_2026_0042" ) == 0 );
	assert( m.seed == 918273645LL );
	assert( m.mission_type == MISSION_TYPE_ESPIONAGE );
	assert( std::strcmp( m.map.template_id, "facility_outpost_01" ) == 0 );
	assert( std::strcmp( m.map.biome_theme, "temperate_industrial" ) == 0 );
	assert( m.map.facility_tier == 2 );
	assert( m.map.active_sector_count == 3 );
	assert( std::strcmp( m.map.active_sectors[1], "sector_core" ) == 0 );
	assert( ApproxEq( m.map.time_limit_sec, 900.0 ) );

	assert( std::strcmp( m.player.faction_id, "faction_attacker" ) == 0 );
	assert( m.player.health == 100 );
	assert( m.player.armor == 50 );
	assert( m.player.weapon_count == 3 );
	assert( std::strcmp( m.player.starting_weapon, "weapon_carbine" ) == 0 );

	assert( std::strcmp( m.garrison.faction_id, "faction_defender" ) == 0 );
	assert( m.garrison.max_concurrent_npcs == 28 );
	assert( m.garrison.troop_pool_count == 3 );
	assert( std::strcmp( m.garrison.troop_pool[0].unit_type_id, "trooper_standard" ) == 0 );
	assert( m.garrison.troop_pool[0].count == 24 );
	assert( std::strcmp( m.garrison.troop_pool[2].unit_type_id, "officer_commander" ) == 0 );
	assert( m.garrison.troop_pool[2].count == 2 );

	assert( m.objective_count == 2 );
	assert( std::strcmp( m.objectives[0].id, "obj_download_intel" ) == 0 );
	assert( m.objectives[0].type == MISSION_OBJ_HACK_TERMINAL );
	assert( m.objectives[0].required == 1 );
	assert( ApproxEq( m.objectives[0].hack_duration_sec, 12.0 ) );
	assert( m.objectives[0].trigger_alert_on_start == 1 );
	assert( std::strcmp( m.objectives[1].id, "obj_extract" ) == 0 );
	assert( m.objectives[1].type == MISSION_OBJ_EXTRACT_ZONE );
	assert( m.objectives[1].depends_on_count == 1 );
	assert( std::strcmp( m.objectives[1].depends_on[0], "obj_download_intel" ) == 0 );
	assert( ApproxEq( m.objectives[1].hold_duration_sec, 2.0 ) );

	assert( std::strcmp( m.runtime.result_output_path, "/tmp/rebeljk_test_result.json" ) == 0 );
	assert( m.runtime.auto_quit_on_end == 1 );
	assert( ApproxEq( m.runtime.end_screen_delay_sec, 5.0 ) );
	assert( std::strcmp( m.runtime.renderer_profile, "vulkan_high" ) == 0 );

	// 2. Reject bad schema_version
	{
		nlohmann::json bad = nlohmann::json::parse( fixtureText );
		bad["schema_version"] = 99;
		ok = G_Mission_ParseManifestJson( bad.dump().c_str(), &m, err, sizeof( err ) );
		assert( ok == 0 );
		assert( err[0] != '\0' );
	}

	// 3. Reject missing mission_id
	{
		nlohmann::json bad = nlohmann::json::parse( fixtureText );
		bad.erase( "mission_id" );
		ok = G_Mission_ParseManifestJson( bad.dump().c_str(), &m, err, sizeof( err ) );
		assert( ok == 0 );
	}

	// 4. Reject invalid mission_type
	{
		nlohmann::json bad = nlohmann::json::parse( fixtureText );
		bad["mission_type"] = "invalid_mode";
		ok = G_Mission_ParseManifestJson( bad.dump().c_str(), &m, err, sizeof( err ) );
		assert( ok == 0 );
	}

	// 5. Allow safe relative map subdirectories; reject traversal, absolute paths, and command injection
	{
		nlohmann::json good = nlohmann::json::parse( fixtureText );
		good["map"]["template_id"] = "mp/duel1";
		ok = G_Mission_ParseManifestJson( good.dump().c_str(), &m, err, sizeof( err ) );
		assert( ok == 1 );
		assert( std::strcmp( m.map.template_id, "mp/duel1" ) == 0 );

		good["map"]["template_id"] = "facilities/outpost_01";
		ok = G_Mission_ParseManifestJson( good.dump().c_str(), &m, err, sizeof( err ) );
		assert( ok == 1 );
		assert( std::strcmp( m.map.template_id, "facilities/outpost_01" ) == 0 );

		const char *badIds[] = {
			"/abs/path",
			"../evil",
			"a//b",
			"trailing/",
			"facility_01; quit"
		};
		for ( size_t i = 0; i < sizeof( badIds ) / sizeof( badIds[0] ); ++i ) {
			nlohmann::json bad = nlohmann::json::parse( fixtureText );
			bad["map"]["template_id"] = badIds[i];
			ok = G_Mission_ParseManifestJson( bad.dump().c_str(), &m, err, sizeof( err ) );
			assert( ok == 0 );
		}
	}

	// 6. Serialize missionResult_t and verify schema-v1 round-trip
	missionResult_t r;
	std::memset( &r, 0, sizeof( r ) );
	r.schema_version = 1;
	std::strncpy( r.mission_id, "op_2026_0042", sizeof( r.mission_id ) - 1 );
	r.status = MISSION_STATUS_VICTORY;
	std::strncpy( r.end_reason, "all_required_objectives_completed", sizeof( r.end_reason ) - 1 );
	r.duration_sec = 342.6;
	r.player_outcome.survived = 1;
	r.player_outcome.extracted = 1;
	r.player_outcome.health_remaining = 64;
	r.player_outcome.armor_remaining = 15;

	r.objective_count = 2;
	std::strncpy( r.objectives[0].id, "obj_download_intel", MISSION_MAX_ID_LEN - 1 );
	r.objectives[0].type = MISSION_OBJ_HACK_TERMINAL;
	r.objectives[0].status = MISSION_OBJ_COMPLETED;
	r.objectives[0].progress = 1.0;
	r.objectives[0].has_completed_at = 1;
	r.objectives[0].completed_at_sec = 218.4;

	std::strncpy( r.objectives[1].id, "obj_extract", MISSION_MAX_ID_LEN - 1 );
	r.objectives[1].type = MISSION_OBJ_EXTRACT_ZONE;
	r.objectives[1].status = MISSION_OBJ_COMPLETED;
	r.objectives[1].progress = 1.0;
	r.objectives[1].has_completed_at = 1;
	r.objectives[1].completed_at_sec = 342.6;
	r.objectives[1].escorted_target_count = 1;
	std::strncpy( r.objectives[1].escorted_targets[0], "officer_target", MISSION_MAX_ID_LEN - 1 );

	r.garrison_outcome.initial_total = 32;
	r.garrison_outcome.spawned_total = 26;
	r.garrison_outcome.killed_total = 19;
	r.garrison_outcome.incapacitated_total = 1;
	r.garrison_outcome.remaining_pool = 6;
	r.garrison_outcome.remaining_active = 6;
	r.garrison_outcome.unit_type_count = 2;
	std::strncpy( r.garrison_outcome.by_unit_type[0].unit_type_id, "trooper_standard", MISSION_MAX_ID_LEN - 1 );
	r.garrison_outcome.by_unit_type[0].initial = 24;
	r.garrison_outcome.by_unit_type[0].killed = 15;
	r.garrison_outcome.by_unit_type[0].incapacitated = 0;
	r.garrison_outcome.by_unit_type[0].remaining = 9;
	std::strncpy( r.garrison_outcome.by_unit_type[1].unit_type_id, "officer_commander", MISSION_MAX_ID_LEN - 1 );
	r.garrison_outcome.by_unit_type[1].initial = 2;
	r.garrison_outcome.by_unit_type[1].killed = 1;
	r.garrison_outcome.by_unit_type[1].incapacitated = 1;
	r.garrison_outcome.by_unit_type[1].remaining = 0;

	r.telemetry.alert_raised = 1;
	r.telemetry.has_alert_raised_at = 1;
	r.telemetry.alert_raised_at_sec = 141.2;
	std::strncpy( r.telemetry.error_message, "", sizeof( r.telemetry.error_message ) - 1 );

	char outBuf[MISSION_RESULT_BUF_SIZE];
	int outLen = G_Mission_SerializeResultJson( &r, outBuf, sizeof( outBuf ) );
	assert( outLen > 0 );

	nlohmann::json parsed = nlohmann::json::parse( outBuf, nullptr, false );
	assert( !parsed.is_discarded() );
	assert( parsed["schema_version"] == 1 );
	assert( parsed["mission_id"] == "op_2026_0042" );
	assert( parsed["status"] == "victory" );
	assert( parsed["player_outcome"]["survived"] == true );
	assert( parsed["player_outcome"]["extracted"] == true );
	assert( parsed["player_outcome"]["health_remaining"] == 64 );
	assert( parsed["objectives"].size() == 2 );
	assert( parsed["objectives"][1]["details"]["escorted_targets"][0] == "officer_target" );
	assert( parsed["garrison_outcome"]["initial_total"] == 32 );
	assert( parsed["garrison_outcome"]["by_unit_type"][1]["incapacitated"] == 1 );
	assert( parsed["telemetry"]["alert_raised"] == true );
	assert( ApproxEq( parsed["telemetry"]["alert_raised_at_sec"].get<double>(), 141.2 ) );

	std::printf( "PASS: mission_phase1_test (%d bytes result JSON)\n", outLen );
	return 0;
}
