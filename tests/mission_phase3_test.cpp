// mission_phase3_test.cpp -- Standalone C++11 unit test for capture & sabotage manifests/results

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

int main() {
	char err[MISSION_MAX_ERROR_LEN] = { 0 };

	// 1. Capture manifest fixture
	{
		missionManifest_t m;
		std::string txt = LoadFile( "tests/fixtures/mission_manifest_capture.json" );
		assert( G_Mission_ParseManifestJson( txt.c_str(), &m, err, sizeof( err ) ) == 1 );
		assert( m.mission_type == MISSION_TYPE_CAPTURE );
		assert( m.objective_count == 2 );
		assert( m.objectives[0].type == MISSION_OBJ_CAPTURE_TARGET );
		assert( std::strcmp( m.objectives[0].unit_type_id, "officer_target" ) == 0 );
		assert( m.objectives[0].allow_lethal == 0 );
		assert( m.objectives[0].require_escort == 1 );
		assert( std::fabs( m.objectives[0].subdue_hp_pct - 0.25 ) < 1e-6 );
		assert( std::fabs( m.objectives[0].secure_duration_sec - 3.0 ) < 1e-6 );
		assert( m.objectives[1].type == MISSION_OBJ_EXTRACT_ZONE );
	}

	// 2. Sabotage manifest fixture
	{
		missionManifest_t m;
		std::string txt = LoadFile( "tests/fixtures/mission_manifest_sabotage.json" );
		assert( G_Mission_ParseManifestJson( txt.c_str(), &m, err, sizeof( err ) ) == 1 );
		assert( m.mission_type == MISSION_TYPE_SABOTAGE );
		assert( m.objective_count == 2 );
		assert( m.objectives[0].type == MISSION_OBJ_DESTROY_TARGET );
		assert( std::strcmp( m.objectives[0].prop_archetype, "reactor_node" ) == 0 );
		assert( m.objectives[0].health == 1500 );
		assert( m.objectives[0].trigger_alert_on_complete == 1 );
	}

	// 3. Defeat result serialization
	{
		missionResult_t r;
		char outBuf[MISSION_RESULT_BUF_SIZE];
		std::memset( &r, 0, sizeof( r ) );
		r.schema_version = 1;
		std::strncpy( r.mission_id, "op_capture_0001", MISSION_MAX_ID_LEN - 1 );
		r.status = MISSION_STATUS_DEFEAT;
		std::strncpy( r.end_reason, "capture_target_killed", MISSION_MAX_REASON_LEN - 1 );
		r.objective_count = 1;
		std::strncpy( r.objectives[0].id, "obj_capture_vip", MISSION_MAX_ID_LEN - 1 );
		r.objectives[0].type = MISSION_OBJ_CAPTURE_TARGET;
		r.objectives[0].status = MISSION_OBJ_FAILED;

		assert( G_Mission_SerializeResultJson( &r, outBuf, sizeof( outBuf ) ) > 0 );
		nlohmann::json j = nlohmann::json::parse( outBuf, nullptr, false );
		assert( !j.is_discarded() );
		assert( j["status"] == "defeat" );
		assert( j["end_reason"] == "capture_target_killed" );
		assert( j["objectives"][0]["status"] == "failed" );
	}

	// 4. Victory result with escorted_targets
	{
		missionResult_t r;
		char outBuf[MISSION_RESULT_BUF_SIZE];
		std::memset( &r, 0, sizeof( r ) );
		r.schema_version = 1;
		std::strncpy( r.mission_id, "op_capture_0001", MISSION_MAX_ID_LEN - 1 );
		r.status = MISSION_STATUS_VICTORY;
		std::strncpy( r.end_reason, "all_required_objectives_completed", MISSION_MAX_REASON_LEN - 1 );
		r.player_outcome.survived = 1;
		r.player_outcome.extracted = 1;
		r.objective_count = 2;
		r.objectives[0].type = MISSION_OBJ_CAPTURE_TARGET;
		r.objectives[0].status = MISSION_OBJ_COMPLETED;
		r.objectives[0].progress = 1.0;
		r.objectives[1].type = MISSION_OBJ_EXTRACT_ZONE;
		r.objectives[1].status = MISSION_OBJ_COMPLETED;
		r.objectives[1].progress = 1.0;
		r.objectives[1].escorted_target_count = 1;
		std::strncpy( r.objectives[1].escorted_targets[0], "officer_target", MISSION_MAX_ID_LEN - 1 );

		assert( G_Mission_SerializeResultJson( &r, outBuf, sizeof( outBuf ) ) > 0 );
		nlohmann::json j = nlohmann::json::parse( outBuf, nullptr, false );
		assert( !j.is_discarded() );
		assert( j["status"] == "victory" );
		assert( j["objectives"][1]["details"]["escorted_targets"][0] == "officer_target" );
	}

	std::printf( "PASS: mission_phase3_test (capture + sabotage + defeat/escort results)\n" );
	return 0;
}
