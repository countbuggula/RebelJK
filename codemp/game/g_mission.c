// g_mission.c -- Phase 1 generic mission lifecycle stub and result reporting

#include "g_local.h"
#include "g_mission.h"
#include "g_garrison.h"

typedef struct missionState_s {
	qboolean			active;
	qboolean			finalized;
	qboolean			quitScheduled;
	int					quitAtTime;
	int					startTimeMs;
	missionManifest_t	manifest;
	missionResult_t		result;
} missionState_t;

static missionState_t g_missionState;
static char g_missionManifestBuf[MISSION_MANIFEST_BUF_SIZE];
static char g_missionResultBuf[MISSION_RESULT_BUF_SIZE];

static const char *G_Mission_TypeName( missionType_t t ) {
	switch ( t ) {
		case MISSION_TYPE_ESPIONAGE: return "espionage";
		case MISSION_TYPE_CAPTURE:   return "capture";
		case MISSION_TYPE_SABOTAGE:  return "sabotage";
		default:                     return "unknown";
	}
}

static const char *G_Mission_StatusName( missionStatus_t s ) {
	switch ( s ) {
		case MISSION_STATUS_VICTORY: return "victory";
		case MISSION_STATUS_DEFEAT:  return "defeat";
		case MISSION_STATUS_ABORTED: return "aborted";
		case MISSION_STATUS_ERROR:   return "error";
		default:                     return "error";
	}
}

static void G_Mission_FlushResult( qboolean triggerQuit ) {
	int len;

	if ( !trap->Mission_WriteResult ) {
		return;
	}

	G_Garrison_FillOutcome( &g_missionState.result.garrison_outcome );

	len = G_Mission_SerializeResultJson( &g_missionState.result, g_missionResultBuf, sizeof( g_missionResultBuf ) );
	if ( len <= 0 ) {
		trap->Print( S_COLOR_RED "G_Mission: failed to serialize mission result JSON\n" );
		return;
	}

	trap->Mission_WriteResult( g_missionResultBuf, triggerQuit );
}

static void G_Mission_SnapshotPlayer( void ) {
	gentity_t *player = &g_entities[0];
	if ( player->inuse && player->client ) {
		int hp = player->health;
		int armor = player->client->ps.stats[STAT_ARMOR];
		g_missionState.result.player_outcome.survived = ( hp > 0 ) ? 1 : 0;
		g_missionState.result.player_outcome.health_remaining = ( hp > 0 ) ? hp : 0;
		g_missionState.result.player_outcome.armor_remaining = ( armor > 0 ) ? armor : 0;
	}
}

qboolean G_Mission_IsActive( void ) {
	return g_missionState.active;
}

void G_Mission_Init( void ) {
	char errBuf[MISSION_MAX_ERROR_LEN];
	int len;
	int i;

	memset( &g_missionState, 0, sizeof( g_missionState ) );

	if ( !trap->Mission_IsActive || !trap->Mission_GetManifestText ) {
		return;
	}
	if ( !trap->Mission_IsActive() ) {
		return;
	}

	len = trap->Mission_GetManifestText( g_missionManifestBuf, sizeof( g_missionManifestBuf ) );
	if ( len <= 0 ) {
		trap->Print( S_COLOR_RED "G_Mission_Init: failed to retrieve manifest JSON from engine\n" );
		return;
	}

	errBuf[0] = '\0';
	if ( !G_Mission_ParseManifestJson( g_missionManifestBuf, &g_missionState.manifest, errBuf, sizeof( errBuf ) ) ) {
		trap->Print( S_COLOR_RED "G_Mission_Init: manifest parse error: %s\n", errBuf );
		return;
	}

	g_missionState.active = qtrue;
	g_missionState.startTimeMs = level.time;

	/* Initialize result document from manifest */
	g_missionState.result.schema_version = MISSION_SCHEMA_VERSION;
	Q_strncpyz( g_missionState.result.mission_id, g_missionState.manifest.mission_id, sizeof( g_missionState.result.mission_id ) );
	g_missionState.result.status = MISSION_STATUS_ABORTED;
	Q_strncpyz( g_missionState.result.end_reason, "in_progress", sizeof( g_missionState.result.end_reason ) );

	g_missionState.result.objective_count = g_missionState.manifest.objective_count;
	for ( i = 0; i < g_missionState.manifest.objective_count; ++i ) {
		const missionObjectiveDef_t *src = &g_missionState.manifest.objectives[i];
		missionObjOutcome_t *dst = &g_missionState.result.objectives[i];
		Q_strncpyz( dst->id, src->id, sizeof( dst->id ) );
		dst->type = src->type;
		dst->status = ( src->depends_on_count == 0 ) ? MISSION_OBJ_ACTIVE : MISSION_OBJ_PENDING;
		dst->progress = 0.0;
	}

	g_missionState.result.garrison_outcome.unit_type_count = g_missionState.manifest.garrison.troop_pool_count;
	for ( i = 0; i < g_missionState.manifest.garrison.troop_pool_count; ++i ) {
		const missionTroopPoolEntry_t *src = &g_missionState.manifest.garrison.troop_pool[i];
		missionUnitOutcome_t *dst = &g_missionState.result.garrison_outcome.by_unit_type[i];
		Q_strncpyz( dst->unit_type_id, src->unit_type_id, sizeof( dst->unit_type_id ) );
		dst->initial = src->count;
		dst->killed = 0;
		dst->incapacitated = 0;
		dst->remaining = src->count;
		g_missionState.result.garrison_outcome.initial_total += src->count;
	}
	g_missionState.result.garrison_outcome.remaining_pool = g_missionState.result.garrison_outcome.initial_total;

	G_Garrison_Init( &g_missionState.manifest );

	trap->Print( "=== Mission Loaded: %s | type=%s | template=%s | objectives=%d | garrison_total=%d ===\n",
		g_missionState.manifest.mission_id,
		G_Mission_TypeName( g_missionState.manifest.mission_type ),
		g_missionState.manifest.map.template_id,
		g_missionState.manifest.objective_count,
		g_missionState.result.garrison_outcome.initial_total );
}

void G_Mission_RunFrame( void ) {
	if ( !g_missionState.active ) {
		return;
	}

	G_Garrison_RunFrame();

	if ( g_missionState.quitScheduled && level.time >= g_missionState.quitAtTime ) {
		g_missionState.quitScheduled = qfalse;
		G_Mission_FlushResult( qtrue );
	}
}

void G_Mission_Finish( missionStatus_t status, const char *endReason, qboolean immediateQuit ) {
	int elapsedMs;
	int i;

	if ( !g_missionState.active || g_missionState.finalized ) {
		return;
	}

	g_missionState.finalized = qtrue;
	elapsedMs = level.time - g_missionState.startTimeMs;
	if ( elapsedMs < 0 ) {
		elapsedMs = 0;
	}

	g_missionState.result.status = status;
	Q_strncpyz( g_missionState.result.end_reason, endReason ? endReason : "unspecified", sizeof( g_missionState.result.end_reason ) );
	g_missionState.result.duration_sec = (double)elapsedMs / 1000.0;

	G_Mission_SnapshotPlayer();
	if ( status == MISSION_STATUS_VICTORY ) {
		g_missionState.result.player_outcome.extracted = 1;
		for ( i = 0; i < g_missionState.result.objective_count; ++i ) {
			missionObjOutcome_t *o = &g_missionState.result.objectives[i];
			o->status = MISSION_OBJ_COMPLETED;
			o->progress = 1.0;
			o->has_completed_at = 1;
			o->completed_at_sec = g_missionState.result.duration_sec;
		}
	}

	trap->Print( "=== Mission Ended: %s | status=%s | reason=%s | duration=%.2fs ===\n",
		g_missionState.manifest.mission_id,
		G_Mission_StatusName( status ),
		g_missionState.result.end_reason,
		g_missionState.result.duration_sec );

	if ( immediateQuit || g_missionState.manifest.runtime.end_screen_delay_sec <= 0.0 ) {
		G_Mission_FlushResult( immediateQuit );
	} else {
		/* Flush immediately without quitting so result exists even if engine is killed during delay. */
		G_Mission_FlushResult( qfalse );
		g_missionState.quitScheduled = qtrue;
		g_missionState.quitAtTime = level.time + (int)( g_missionState.manifest.runtime.end_screen_delay_sec * 1000.0 );
	}
}

void G_Mission_OnAlertRaised( void ) {
	if ( !g_missionState.active || g_missionState.result.telemetry.alert_raised ) {
		return;
	}
	g_missionState.result.telemetry.alert_raised = 1;
	g_missionState.result.telemetry.has_alert_raised_at = 1;
	g_missionState.result.telemetry.alert_raised_at_sec = ( level.time >= g_missionState.startTimeMs )
		? (double)( level.time - g_missionState.startTimeMs ) / 1000.0
		: 0.0;
}

void G_Mission_Shutdown( int restart ) {
	if ( restart || !g_missionState.active || g_missionState.finalized ) {
		return;
	}

	g_missionState.finalized = qtrue;
	g_missionState.result.status = MISSION_STATUS_ABORTED;
	Q_strncpyz( g_missionState.result.end_reason, "server_shutdown", sizeof( g_missionState.result.end_reason ) );
	g_missionState.result.duration_sec = ( level.time >= g_missionState.startTimeMs )
		? (double)( level.time - g_missionState.startTimeMs ) / 1000.0
		: 0.0;
	G_Mission_SnapshotPlayer();
	G_Mission_FlushResult( qfalse );
}

void Svcmd_MissionStatus_f( void ) {
	if ( !g_missionState.active ) {
		trap->Print( "No active mission manifest.\n" );
		return;
	}

	trap->Print( "Mission '%s' | type=%s | template=%s | objectives=%d | garrison_initial=%d | finalized=%d\n",
		g_missionState.manifest.mission_id,
		G_Mission_TypeName( g_missionState.manifest.mission_type ),
		g_missionState.manifest.map.template_id,
		g_missionState.manifest.objective_count,
		g_missionState.result.garrison_outcome.initial_total,
		g_missionState.finalized ? 1 : 0 );
}

void Svcmd_MissionComplete_f( void ) {
	if ( !g_missionState.active ) {
		trap->Print( "No active mission manifest.\n" );
		return;
	}
	G_Mission_Finish( MISSION_STATUS_VICTORY, "stub_console_complete", qtrue );
}

void Svcmd_MissionFail_f( void ) {
	if ( !g_missionState.active ) {
		trap->Print( "No active mission manifest.\n" );
		return;
	}
	G_Mission_Finish( MISSION_STATUS_DEFEAT, "stub_console_fail", qtrue );
}

void Svcmd_MissionAbort_f( void ) {
	if ( !g_missionState.active ) {
		trap->Print( "No active mission manifest.\n" );
		return;
	}
	G_Mission_Finish( MISSION_STATUS_ABORTED, "stub_console_abort", qtrue );
}
