// mission_attributes_test.cpp -- Standalone C++11 unit test for player.attributes derivation

#include <cassert>
#include <cstdio>
#include <cstring>

#include "mission/mission_types.h"

extern "C" {
int G_Mission_ParseManifestJson( const char *jsonText, missionManifest_t *outManifest, char *errBuf, int errBufSize );
void G_Mission_ResolvePlayerLoadout( const missionPlayerDef_t *player, missionType_t missionType, missionResolvedLoadout_t *out );
}

namespace {

bool HasWeapon( const missionResolvedLoadout_t &r, const char *name ) {
	for ( int i = 0; i < r.weapon_count; ++i ) {
		if ( std::strcmp( r.weapons[i], name ) == 0 ) {
			return true;
		}
	}
	return false;
}

missionPlayerDef_t MakeAttrPlayer( int combat, int espionage, int forceRating, missionForceAlign_t align ) {
	missionPlayerDef_t p;
	std::memset( &p, 0, sizeof( p ) );
	p.attributes.present = 1;
	p.attributes.combat = combat;
	p.attributes.espionage = espionage;
	p.attributes.force_rating = forceRating;
	p.attributes.alignment = align;
	return p;
}

void CheckForceBuckets() {
	struct Case {
		int rating;
		int expectRank;
		int expectBudget;
	};
	const Case cases[] = {
		{ 0, 0, 0 },
		{ 9, 0, 0 },
		{ 10, 1, 5 },
		{ 19, 1, 5 },
		{ 20, 2, 10 },
		{ 39, 2, 10 },
		{ 40, 3, 20 },
		{ 59, 3, 20 },
		{ 60, 4, 30 },
		{ 79, 4, 30 },
		{ 80, 5, 50 },
		{ 99, 5, 50 },
		{ 100, 6, 75 },
		{ 119, 6, 75 },
		{ 120, 7, 100 },
		{ 150, 7, 100 }
	};

	const int lightOnly[] = { 0, 5, 9, 10 }; // Heal, Telepathy, Protect, Absorb
	const int darkOnly[]  = { 6, 7, 8, 13 }; // Grip, Lightning, Rage, Drain

	for ( size_t c = 0; c < sizeof( cases ) / sizeof( cases[0] ); ++c ) {
		const Case &tc = cases[c];
		for ( int side = 0; side < 2; ++side ) {
			missionForceAlign_t align = ( side == 0 ) ? MISSION_ALIGN_LIGHT : MISSION_ALIGN_DARK;
			missionPlayerDef_t p = MakeAttrPlayer( 60, 40, tc.rating, align );
			missionResolvedLoadout_t r;
			G_Mission_ResolvePlayerLoadout( &p, MISSION_TYPE_SABOTAGE, &r );

			assert( r.force_configured == 1 );
			assert( r.force_rank == tc.expectRank );
			assert( r.force_points_budget == tc.expectBudget );
			assert( r.force_points_spent <= r.force_points_budget );

			// Never buy team powers (11, 12) in solo missions
			assert( r.force_power_level[11] == 0 );
			assert( r.force_power_level[12] == 0 );

			if ( tc.rating < 10 ) {
				assert( r.force_side == 0 );
				for ( int i = 0; i < MISSION_NUM_FORCE_POWERS; ++i ) {
					assert( r.force_power_level[i] == 0 );
				}
			} else {
				assert( r.force_side == ( side == 0 ? 1 : 2 ) );
				assert( r.force_power_level[1] >= 1 ); // Levitation rank 1
				assert( r.force_points_spent > 0 );
				if ( side == 0 ) {
					for ( int i = 0; i < 4; ++i ) assert( r.force_power_level[darkOnly[i]] == 0 );
				} else {
					for ( int i = 0; i < 4; ++i ) assert( r.force_power_level[lightOnly[i]] == 0 );
				}
			}

			// Blade & saber powers strictly unlocked at rating >= 80
			if ( tc.rating < 80 ) {
				assert( !HasWeapon( r, "weapon_blade" ) );
				assert( r.force_power_level[15] == 0 );
				assert( r.force_power_level[16] == 0 );
				assert( r.force_power_level[17] == 0 );
			} else {
				assert( HasWeapon( r, "weapon_blade" ) );
				assert( r.force_power_level[15] >= 1 );
				assert( r.force_power_level[16] >= 1 );
			}
		}
	}
}

void CheckHealthArmorAndWeapons() {
	// Low combat (<50): HP floor 25, armor 0, sidearm only
	{
		missionPlayerDef_t p = MakeAttrPlayer( 5, 10, 0, MISSION_ALIGN_NONE );
		missionResolvedLoadout_t r;
		G_Mission_ResolvePlayerLoadout( &p, MISSION_TYPE_ESPIONAGE, &r );
		assert( r.health == 25 );
		assert( r.armor == 0 );
		assert( r.weapon_count == 1 );
		assert( HasWeapon( r, "weapon_sidearm" ) );
		assert( std::strcmp( r.starting_weapon, "weapon_sidearm" ) == 0 );
	}

	// Combat 49: HP 49, armor 0, sidearm only
	{
		missionPlayerDef_t p = MakeAttrPlayer( 49, 49, 0, MISSION_ALIGN_NONE );
		missionResolvedLoadout_t r;
		G_Mission_ResolvePlayerLoadout( &p, MISSION_TYPE_ESPIONAGE, &r );
		assert( r.health == 49 );
		assert( r.armor == 0 );
		assert( r.weapon_count == 1 );
		assert( HasWeapon( r, "weapon_sidearm" ) );
	}

	// Combat 50, espionage 50: carbine + detonator added
	{
		missionPlayerDef_t p = MakeAttrPlayer( 50, 50, 0, MISSION_ALIGN_NONE );
		missionResolvedLoadout_t r;
		G_Mission_ResolvePlayerLoadout( &p, MISSION_TYPE_ESPIONAGE, &r );
		assert( r.health == 50 );
		assert( r.armor == 0 );
		assert( HasWeapon( r, "weapon_sidearm" ) );
		assert( HasWeapon( r, "weapon_carbine" ) );
		assert( HasWeapon( r, "weapon_detonator" ) );
		assert( !HasWeapon( r, "weapon_shotgun" ) );
		assert( !HasWeapon( r, "weapon_mine" ) );
		assert( std::strcmp( r.starting_weapon, "weapon_carbine" ) == 0 );
	}

	// Combat 65/80/95/110 + Espionage 65/75/90 + shields cap
	{
		missionPlayerDef_t p = MakeAttrPlayer( 135, 90, 0, MISSION_ALIGN_NONE );
		missionResolvedLoadout_t r;
		G_Mission_ResolvePlayerLoadout( &p, MISSION_TYPE_SABOTAGE, &r );
		assert( r.health == 100 );
		assert( r.armor == 35 );
		assert( HasWeapon( r, "weapon_sidearm" ) );
		assert( HasWeapon( r, "weapon_carbine" ) );
		assert( HasWeapon( r, "weapon_shotgun" ) );
		assert( HasWeapon( r, "weapon_repeater" ) );
		assert( HasWeapon( r, "weapon_emp" ) );
		assert( HasWeapon( r, "weapon_launcher" ) );
		assert( HasWeapon( r, "weapon_detonator" ) );
		assert( HasWeapon( r, "weapon_mine" ) );
		assert( HasWeapon( r, "weapon_sniper" ) );
		assert( HasWeapon( r, "weapon_satchel" ) );
	}

	// Extreme combat caps shields at 100
	{
		missionPlayerDef_t p = MakeAttrPlayer( 250, 0, 0, MISSION_ALIGN_NONE );
		missionResolvedLoadout_t r;
		G_Mission_ResolvePlayerLoadout( &p, MISSION_TYPE_SABOTAGE, &r );
		assert( r.health == 100 );
		assert( r.armor == 100 );
	}

	// Blade bearer with combat < 50 starts with blade
	{
		missionPlayerDef_t p = MakeAttrPlayer( 30, 20, 85, MISSION_ALIGN_LIGHT );
		missionResolvedLoadout_t r;
		G_Mission_ResolvePlayerLoadout( &p, MISSION_TYPE_CAPTURE, &r );
		assert( r.health == 30 );
		assert( HasWeapon( r, "weapon_blade" ) );
		assert( HasWeapon( r, "weapon_sidearm" ) );
		assert( !HasWeapon( r, "weapon_carbine" ) );
		assert( std::strcmp( r.starting_weapon, "weapon_blade" ) == 0 );
	}
}

void CheckJsonParsingAndOverrides() {
	const char *manifestWithAttrs =
		"{\n"
		"  \"schema_version\": 1,\n"
		"  \"mission_id\": \"attr_test_01\",\n"
		"  \"mission_type\": \"espionage\",\n"
		"  \"map\": { \"template_id\": \"facility_outpost_01\" },\n"
		"  \"player\": {\n"
		"    \"attributes\": {\n"
		"      \"combat\": 72,\n"
		"      \"espionage\": 82,\n"
		"      \"force_rating\": 90,\n"
		"      \"alignment\": \"light\"\n"
		"    }\n"
		"  },\n"
		"  \"garrison\": { \"troop_pool\": [] },\n"
		"  \"objectives\": [ { \"id\": \"obj_1\", \"type\": \"extract_zone\", \"required\": true } ]\n"
		"}\n";

	missionManifest_t m;
	char err[256] = { 0 };
	assert( G_Mission_ParseManifestJson( manifestWithAttrs, &m, err, sizeof( err ) ) == 1 );
	assert( m.player.attributes.present == 1 );
	assert( m.player.has_health == 0 );
	assert( m.player.has_armor == 0 );

	missionResolvedLoadout_t r;
	G_Mission_ResolvePlayerLoadout( &m.player, m.mission_type, &r );
	assert( r.health == 72 );
	assert( r.armor == 0 );
	assert( r.force_rank == 5 );
	assert( r.force_side == 1 );
	assert( HasWeapon( r, "weapon_blade" ) );
	assert( HasWeapon( r, "weapon_carbine" ) );
	assert( HasWeapon( r, "weapon_shotgun" ) );
	assert( HasWeapon( r, "weapon_sniper" ) );
	assert( r.force_power_level[14] >= 1 ); // See prioritized on espionage

	// Explicit override precedence
	const char *manifestOverride =
		"{\n"
		"  \"schema_version\": 1,\n"
		"  \"mission_id\": \"attr_override_01\",\n"
		"  \"mission_type\": \"sabotage\",\n"
		"  \"map\": { \"template_id\": \"facility_outpost_01\" },\n"
		"  \"player\": {\n"
		"    \"health\": 150,\n"
		"    \"armor\": 40,\n"
		"    \"weapons\": [\"weapon_sidearm\"],\n"
		"    \"attributes\": {\n"
		"      \"combat\": 90,\n"
		"      \"espionage\": 90,\n"
		"      \"force_rating\": 120,\n"
		"      \"alignment\": \"dark\"\n"
		"    }\n"
		"  },\n"
		"  \"garrison\": { \"troop_pool\": [] },\n"
		"  \"objectives\": [ { \"id\": \"obj_1\", \"type\": \"extract_zone\", \"required\": true } ]\n"
		"}\n";

	assert( G_Mission_ParseManifestJson( manifestOverride, &m, err, sizeof( err ) ) == 1 );
	assert( m.player.has_health == 1 );
	assert( m.player.has_armor == 1 );
	G_Mission_ResolvePlayerLoadout( &m.player, m.mission_type, &r );
	assert( r.health == 150 );
	assert( r.armor == 40 );
	assert( r.weapon_count == 1 );
	assert( HasWeapon( r, "weapon_sidearm" ) );
	assert( r.force_rank == 7 );
	assert( r.force_side == 2 );
}

} // namespace

int main() {
	CheckForceBuckets();
	CheckHealthArmorAndWeapons();
	CheckJsonParsingAndOverrides();
	std::printf( "PASS: mission_attributes_test (8-tier force + light/dark + HP/shields + weapons + JSON overrides)\n" );
	return 0;
}
