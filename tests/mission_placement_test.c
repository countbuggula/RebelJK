#include "../codemp/game/g_mission.c"

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <strings.h>

static gameImport_t imports;
gameImport_t *trap = &imports;
static missionMarker_t markers[8];
static int markerCount;
static vec3_t anchors[8];
static int anchorCount;
static float blockedX;

int Q_stricmp( const char *a, const char *b ) {
	return strcasecmp( a, b );
}

float DistanceSquared( const vec3_t a, const vec3_t b ) {
	float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
	return x * x + y * y + z * z;
}
void VectorSet( vec3_t v, float x, float y, float z ) { v[0] = x; v[1] = y; v[2] = z; }
void VectorClear( vec3_t v ) { VectorSet( v, 0, 0, 0 ); }
void VectorCopy( const vec3_t in, vec3_t out ) { VectorSet( out, in[0], in[1], in[2] ); }

int G_Mission_GetMarkerCount( void ) { return markerCount; }
const missionMarker_t *G_Mission_GetMarker( int i ) { return &markers[i]; }
int G_Garrison_GetFallbackAnchorCount( void ) { return anchorCount; }
qboolean G_Garrison_GetFallbackAnchor( int i, vec3_t origin, vec3_t angles ) {
	VectorCopy( anchors[i], origin );
	VectorClear( angles );
	return qtrue;
}

static void TestPrint( const char *fmt, ... ) { (void)fmt; }
static void TestTrace( trace_t *tr, const vec3_t start, const vec3_t mins, const vec3_t maxs,
	const vec3_t end, int pass, int mask, int capsule, int flags, int lod ) {
	(void)mins; (void)maxs; (void)end; (void)pass; (void)mask;
	(void)capsule; (void)flags; (void)lod;
	memset( tr, 0, sizeof( *tr ) );
	tr->startsolid = ( start[0] == blockedX );
}

int main( void ) {
	vec3_t origin, angles;
	gentity_t player;
	gclient_t client;

	imports.Print = TestPrint;
	imports.Trace = TestTrace;
	blockedX = -9999;
	g_missionState.active = qtrue;
	g_missionState.manifest.objective_count = 2;
	g_missionState.manifest.objectives[0].type = MISSION_OBJ_HACK_TERMINAL;
	g_missionState.manifest.objectives[1].type = MISSION_OBJ_EXTRACT_ZONE;
	g_missionState.entranceOrigin[0] = 100;
	anchorCount = 4;
	anchors[0][0] = 100;
	anchors[1][0] = 200;
	anchors[2][0] = 700;
	anchors[3][0] = 1100;

	assert( G_Mission_ResolveObjectiveAnchor( 1, origin, angles ) );
	assert( origin[0] == 100 );
	g_missionState.objRt[1].hasAnchor = qtrue;
	VectorCopy( origin, g_missionState.objRt[1].origin );
	assert( G_Mission_ResolveObjectiveAnchor( 0, origin, angles ) );
	assert( origin[0] == 1100 );
	blockedX = 1100;
	assert( G_Mission_ResolveObjectiveAnchor( 0, origin, angles ) );
	assert( origin[0] == 700 );
	g_missionState.objRt[1].origin[0] = 700;
	assert( !G_Mission_ResolveObjectiveAnchor( 0, origin, angles ) );
	g_missionState.objRt[1].origin[0] = 100;
	anchorCount = 2;
	assert( !G_Mission_ResolveObjectiveAnchor( 0, origin, angles ) );
	anchors[1][0] = 355;
	assert( !G_Mission_ResolveObjectiveAnchor( 0, origin, angles ) );
	anchors[1][0] = 356;
	assert( G_Mission_ResolveObjectiveAnchor( 0, origin, angles ) && origin[0] == 356 );

	markerCount = 2;
	strcpy( markers[0].role, "terminal_slot" );
	strcpy( markers[0].tag, "requested" );
	markers[0].origin[0] = 200;
	strcpy( markers[1].role, "terminal_slot" );
	markers[1].origin[0] = 800;
	strcpy( g_missionState.manifest.objectives[0].slot_tag, "requested" );
	assert( !G_Mission_ResolveObjectiveAnchor( 0, origin, angles ) );
	markers[0].origin[0] = 600;
	assert( G_Mission_ResolveObjectiveAnchor( 0, origin, angles ) && origin[0] == 600 );
	blockedX = 600;
	assert( !G_Mission_ResolveObjectiveAnchor( 0, origin, angles ) );
	blockedX = -9999;
	g_missionState.manifest.objectives[0].slot_tag[0] = '\0';
	assert( G_Mission_ResolveObjectiveAnchor( 0, origin, angles ) && origin[0] == 800 );
	g_missionState.manifest.objective_count = 3;
	g_missionState.manifest.objectives[2].type = MISSION_OBJ_DESTROY_TARGET;
	g_missionState.objRt[2].hasAnchor = qtrue;
	g_missionState.objRt[2].origin[0] = 800;
	assert( G_Mission_ResolveObjectiveAnchor( 0, origin, angles ) && origin[0] == 600 );
	g_missionState.manifest.objective_count = 2;

	strcpy( markers[1].role, "extract_zone" );
	strcpy( markers[1].tag, "exit" );
	strcpy( g_missionState.manifest.objectives[1].slot_tag, "exit" );
	assert( G_Mission_ResolveObjectiveAnchor( 1, origin, angles ) && origin[0] == 800 );

	memset( &player, 0, sizeof( player ) );
	memset( &client, 0, sizeof( client ) );
	player.client = &client;
	strcpy( markers[0].role, "player_spawn" );
	markers[0].origin[0] = 400;
	VectorClear( origin );
	VectorClear( angles );
	G_Mission_SelectPlayerSpawn( &player, origin, angles );
	assert( origin[0] == 400 );
	blockedX = 400;
	origin[0] = 42;
	G_Mission_SelectPlayerSpawn( &player, origin, angles );
	assert( origin[0] == 42 );

	puts( "PASS: mission placement" );
	return 0;
}
