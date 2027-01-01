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
static qboolean groundTrace;
static qboolean allBlocked;
static qboolean blockNegative;
static gentity_t spawned[110];
static int spawnCount, linkedCount, freedCount, failAt;

gentity_t *G_Spawn( qboolean essential ) {
	(void)essential;
	if ( spawnCount == failAt ) {
		return NULL;
	}
	assert( spawnCount < (int)( sizeof( spawned ) / sizeof( spawned[0] ) ) );
	memset( &spawned[spawnCount], 0, sizeof( spawned[0] ) );
	return &spawned[spawnCount++];
}
void G_FreeEntity( gentity_t *ent ) { (void)ent; ++freedCount; }
int G_ModelIndex( const char *name ) { (void)name; return 1; }
void G_SetOrigin( gentity_t *ent, vec3_t origin ) { VectorCopy( origin, ent->r.currentOrigin ); }
void G_SetAngles( gentity_t *ent, vec3_t angles ) { VectorCopy( angles, ent->s.angles ); }
static void TestLink( sharedEntity_t *ent ) { (void)ent; ++linkedCount; }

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
	tr->startsolid = allBlocked || ( blockNegative && start[0] < 0 ) || ( start[0] == blockedX );
	if ( groundTrace ) {
		tr->fraction = 0.5f;
		tr->plane.normal[2] = 1.0f;
		VectorSet( tr->endpos, start[0], start[1], 0 );
	}
}

int main( void ) {
	vec3_t origin, angles;
	vec3_t transportAnchors[1];
	gentity_t player;
	gclient_t client;

	imports.Print = TestPrint;
	imports.Trace = TestTrace;
	imports.LinkEntity = TestLink;
	failAt = -1;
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

	groundTrace = qtrue;
	blockedX = 180;
	g_missionState.manifest.objective_count = 0;
	g_missionState.transport.radius = 48;
	g_missionState.transport.height = 60;
	g_missionState.transport.floor_offset = 10;
	VectorSet( origin, 100, 0, 24 );
	assert( G_Mission_FindTransportSpot( origin, angles ) );
	assert( angles[0] == 100 && angles[1] == 80 && angles[2] == 11 );
	g_missionState.manifest.objective_count = 1;
	g_missionState.manifest.objectives[0].type = MISSION_OBJ_HACK_TERMINAL;
	g_missionState.objRt[0].hasAnchor = qtrue;
	VectorSet( g_missionState.objRt[0].origin, 100, 80, 56 );
	assert( G_Mission_FindTransportSpot( origin, angles ) );
	assert( angles[0] == 20 && angles[1] == 0 );
	g_missionState.manifest.objective_count = 0;
	g_missionState.transportCount = 1;
	VectorSet( g_missionState.transportOrigins[0], 100, 80, 11 );
	assert( G_Mission_FindTransportSpot( origin, angles ) );
	assert( angles[0] == 100 && angles[1] == -80 );
	g_missionState.transportCount = 0;
	allBlocked = qtrue;
	assert( !G_Mission_FindTransportSpot( origin, angles ) );
	allBlocked = qfalse;
	blockNegative = qtrue;
	blockedX = -9999;
	markerCount = 0;
	anchorCount = 1;
	VectorSet( anchors[0], 300, 0, 24 );
	g_missionState.manifest.objective_count = 0;
	g_missionState.hasTransport = qtrue;
	g_missionState.hasEntrance = qfalse;
	VectorSet( origin, -1000, 0, 24 );
	G_Mission_SelectPlayerSpawn( &player, origin, angles );
	assert( origin[0] == 300 );
	g_missionState.hasEntrance = qtrue;
	VectorSet( origin, -1000, 0, 24 );
	G_Mission_SelectPlayerSpawn( &player, origin, angles );
	assert( origin[0] == -1000 );
	VectorClear( transportAnchors[0] );
	VectorSet( origin, 128, 0, 0 );
	assert( !G_Mission_NeedsTransport( origin, transportAnchors, 1 ) );
	origin[0] = 129;
	assert( G_Mission_NeedsTransport( origin, transportAnchors, 1 ) );

	blockNegative = qfalse;
	g_missionState.transportCount = 0;
	g_missionState.transport.radius = 470;
	g_missionState.transport.height = 106;
	g_missionState.transport.floor_offset = 45;
	g_missionState.transport.box_count = 1;
	VectorSet( g_missionState.transport.boxes[0].center, 100, 0, 0 );
	g_missionState.transport.boxes[0].radius = 32;
	g_missionState.transport.boxes[0].half_height = 40;
	VectorClear( origin );
	VectorSet( angles, 0, 45, 0 );
	G_Mission_SpawnTransport( origin, angles );
	assert( spawnCount == 2 && linkedCount == 2 );
	assert( spawned[1].r.contents == CONTENTS_SOLID );
	assert( fabsf( spawned[1].r.currentOrigin[0] - 572.7107f ) < 0.01f );
	assert( fabsf( spawned[1].r.currentOrigin[1] - 70.7107f ) < 0.01f );
	assert( spawned[1].r.mins[0] == -46 && spawned[1].r.maxs[2] == 40 );

	spawnCount = linkedCount = 0;
	g_missionState.transportCount = 0;
	g_missionState.transport.box_count = 0;
	g_missionState.transport.radius = 1024;
	g_missionState.transport.height = 1024;
	g_missionState.transport.floor_offset = 260;
	VectorClear( angles );
	G_Mission_SpawnTransport( origin, angles );
	assert( spawnCount == 109 && linkedCount == 109 );
	for ( int i = 1; i < spawnCount; ++i ) {
		assert( spawned[i].r.contents == CONTENTS_SOLID );
		assert( spawned[i].r.maxs[0] <= 255 && spawned[i].r.maxs[2] <= 223 );
	}

	spawnCount = linkedCount = freedCount = 0;
	g_missionState.transportCount = 0;
	failAt = 3;
	G_Mission_SpawnTransport( origin, angles );
	assert( spawnCount == 3 && freedCount == 3 && g_missionState.transportCount == 0 );

	puts( "PASS: mission placement" );
	return 0;
}
