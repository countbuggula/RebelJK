// g_mission.c -- Phase 3 generic mission state machine, objectives, extraction & HUD sync

#include "b_local.h"
#include "g_mission.h"
#include "g_garrison.h"

extern qboolean G_SaberModelSetup( gentity_t *ent );

typedef char mission_fp_count_check[( MISSION_NUM_FORCE_POWERS == NUM_FORCE_POWERS ) ? 1 : -1];

#define MISSION_INTERACT_RANGE_SQ	(104.0f * 104.0f)
#define MISSION_EXTRACT_RANGE_SQ	(128.0f * 128.0f)
#define MISSION_ESCORT_RANGE_SQ		(240.0f * 240.0f)
#define MISSION_SPAWN_DELAY_MS		500
#define MISSION_HUD_UPDATE_MS		200
#define MISSION_HUD_MAX_OBJS		8
#define MISSION_MIN_SEPARATION_SQ	(256.0f * 256.0f)
#define MISSION_RECOMMENDED_SEPARATION_SQ (512.0f * 512.0f)
#define MISSION_MAX_TRANSPORT_COLLIDERS (6 * 6 * 3)

typedef enum vipCaptureState_e {
	VIP_NONE = 0,
	VIP_HOSTILE,
	VIP_SUBDUED,
	VIP_ESCORTING,
	VIP_EXTRACTED,
	VIP_KILLED
} vipCaptureState_t;

typedef struct missionObjRuntime_s {
	qboolean			spawned;
	qboolean			hasAnchor;
	qboolean			alertOnStartFired;
	vec3_t				origin;
	vec3_t				angles;
	int					entityNum;		/* -1 if none */
	double				holdElapsed;
	int					maxHealth;
	vipCaptureState_t	vipState;
} missionObjRuntime_t;

typedef struct missionState_s {
	qboolean			active;
	qboolean			finalized;
	qboolean			objsSpawned;
	qboolean			introShown;
	qboolean			quitScheduled;
	int					quitAtTime;
	int					startTimeMs;
	int					lastHudUpdateMs;
	int					lastFrameMs;
	int					hudDirty;
	qboolean			hasEntrance;
	vec3_t				entranceOrigin;
	vec3_t				entranceAngles;
	qboolean			hasTransport;
	missionTransportDef_t transport;
	int					transportCount;
	vec3_t				transportOrigins[MISSION_MAX_OBJECTIVES + 1];
	missionManifest_t	manifest;
	missionResolvedLoadout_t resolvedLoadout;
	missionResult_t		result;
	missionObjRuntime_t	objRt[MISSION_MAX_OBJECTIVES];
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

static const char *G_Mission_RoleForObjType( missionObjType_t t ) {
	switch ( t ) {
		case MISSION_OBJ_HACK_TERMINAL:  return "terminal_slot";
		case MISSION_OBJ_CAPTURE_TARGET: return "target_slot";
		case MISSION_OBJ_DESTROY_TARGET: return "sabotage_slot";
		case MISSION_OBJ_EXTRACT_ZONE:   return "extract_zone";
		default:                         return "";
	}
}

static int G_Mission_ObjTypeCode( missionObjType_t t ) {
	switch ( t ) {
		case MISSION_OBJ_HACK_TERMINAL:  return 1;
		case MISSION_OBJ_CAPTURE_TARGET: return 2;
		case MISSION_OBJ_DESTROY_TARGET: return 3;
		case MISSION_OBJ_EXTRACT_ZONE:   return 4;
		default:                         return 0;
	}
}

static int G_Mission_HudStatusCode( void ) {
	if ( !g_missionState.finalized ) {
		return 0; /* in progress */
	}
	switch ( g_missionState.result.status ) {
		case MISSION_STATUS_VICTORY: return 1;
		case MISSION_STATUS_DEFEAT:  return 2;
		case MISSION_STATUS_ABORTED: return 3;
		case MISSION_STATUS_ERROR:   return 4;
		default:                     return 4;
	}
}

static void G_Mission_SanitizeLabel( const char *in, char *out, size_t outSize ) {
	size_t i = 0;
	if ( !out || outSize == 0 ) {
		return;
	}
	while ( in && in[i] && i + 1 < outSize ) {
		char c = in[i];
		if ( c == '|' || c == '~' || c == '\n' || c == '\r' ) {
			c = ' ';
		}
		out[i] = c;
		i++;
	}
	out[i] = '\0';
}

static void G_Mission_PublishHudState( qboolean force ) {
	char cs[MAX_STRING_CHARS];
	char safeLabel[48];
	int timeLeft = -1;
	int count;
	int i;
	int hasTarget = 0;
	int tx = 0, ty = 0, tz = 0;
	int activeObjType = 0;

	if ( !g_missionState.active ) {
		return;
	}
	if ( !force && !g_missionState.hudDirty && ( level.time - g_missionState.lastHudUpdateMs ) < MISSION_HUD_UPDATE_MS ) {
		return;
	}

	g_missionState.lastHudUpdateMs = level.time;
	g_missionState.hudDirty = 0;

	if ( g_missionState.manifest.map.time_limit_sec > 0.0 ) {
		double elapsed = ( level.time >= g_missionState.startTimeMs )
			? (double)( level.time - g_missionState.startTimeMs ) / 1000.0
			: 0.0;
		double rem = g_missionState.manifest.map.time_limit_sec - elapsed;
		timeLeft = ( rem > 0.0 ) ? (int)rem : 0;
	}

	count = g_missionState.result.objective_count;
	if ( count > MISSION_HUD_MAX_OBJS ) {
		count = MISSION_HUD_MAX_OBJS;
	}

	for ( i = 0; i < g_missionState.manifest.objective_count; ++i ) {
		const missionObjectiveDef_t *def = &g_missionState.manifest.objectives[i];
		const missionObjRuntime_t *rt = &g_missionState.objRt[i];
		const missionObjOutcome_t *out = &g_missionState.result.objectives[i];
		if ( out->status == MISSION_OBJ_ACTIVE ) {
			if ( rt->entityNum >= 0 && g_entities[rt->entityNum].inuse ) {
				tx = (int)g_entities[rt->entityNum].r.currentOrigin[0];
				ty = (int)g_entities[rt->entityNum].r.currentOrigin[1];
				tz = (int)g_entities[rt->entityNum].r.currentOrigin[2];
				hasTarget = 1;
				activeObjType = G_Mission_ObjTypeCode( def->type );
				break;
			} else if ( rt->hasAnchor ) {
				tx = (int)rt->origin[0];
				ty = (int)rt->origin[1];
				tz = (int)rt->origin[2];
				hasTarget = 1;
				activeObjType = G_Mission_ObjTypeCode( def->type );
				break;
			}
		}
	}

	Com_sprintf( cs, sizeof( cs ), "%d|%d|%d|%d|%d|%d|%d|%d|%d|%d|%d",
		G_Mission_HudStatusCode(),
		G_Garrison_IsAlertRaised() ? 1 : 0,
		timeLeft,
		G_Garrison_GetActiveCount(),
		G_Garrison_GetPoolCount(),
		hasTarget, tx, ty, tz, activeObjType,
		count );

	for ( i = 0; i < count; ++i ) {
		const missionObjectiveDef_t *def = &g_missionState.manifest.objectives[i];
		const missionObjOutcome_t *out = &g_missionState.result.objectives[i];
		int pct = (int)( out->progress * 100.0 + 0.5 );
		if ( pct < 0 ) pct = 0;
		if ( pct > 100 ) pct = 100;
		G_Mission_SanitizeLabel( def->label[0] ? def->label : def->id, safeLabel, sizeof( safeLabel ) );
		Q_strcat( cs, sizeof( cs ), va( "|%d~%d~%d~%s",
			G_Mission_ObjTypeCode( def->type ),
			(int)out->status,
			pct,
			safeLabel ) );
	}

	trap->SetConfigstring( CS_MISSION_STATE, cs );
}

static int G_Mission_FindObjIndexById( const char *id ) {
	int i;
	if ( !id || !id[0] ) {
		return -1;
	}
	for ( i = 0; i < g_missionState.manifest.objective_count; ++i ) {
		if ( !Q_stricmp( g_missionState.manifest.objectives[i].id, id ) ) {
			return i;
		}
	}
	return -1;
}

static double G_Mission_ElapsedSec( void ) {
	int ms = level.time - g_missionState.startTimeMs;
	return ( ms > 0 ) ? ( (double)ms / 1000.0 ) : 0.0;
}

static void G_Mission_MarkObjCompleted( int idx ) {
	missionObjOutcome_t *out;
	if ( idx < 0 || idx >= g_missionState.result.objective_count ) {
		return;
	}
	out = &g_missionState.result.objectives[idx];
	if ( out->status == MISSION_OBJ_COMPLETED ) {
		return;
	}
	out->status = MISSION_OBJ_COMPLETED;
	out->progress = 1.0;
	out->has_completed_at = 1;
	out->completed_at_sec = G_Mission_ElapsedSec();
	g_missionState.hudDirty = 1;
	trap->Print( "=== Objective Completed: %s ===\n", out->id );
}

static qboolean G_Mission_AreDepsReady( int objIdx ) {
	const missionObjectiveDef_t *def = &g_missionState.manifest.objectives[objIdx];
	int d;

	for ( d = 0; d < def->depends_on_count; ++d ) {
		int depIdx = G_Mission_FindObjIndexById( def->depends_on[d] );
		if ( depIdx < 0 ) {
			continue;
		}
		if ( g_missionState.result.objectives[depIdx].status == MISSION_OBJ_COMPLETED ) {
			continue;
		}
		/* Extract zone activates once any escorted capture target is secured & following */
		if ( def->type == MISSION_OBJ_EXTRACT_ZONE &&
			g_missionState.manifest.objectives[depIdx].type == MISSION_OBJ_CAPTURE_TARGET &&
			g_missionState.manifest.objectives[depIdx].require_escort &&
			g_missionState.objRt[depIdx].vipState == VIP_ESCORTING ) {
			continue;
		}
		return qfalse;
	}
	return qtrue;
}

static void G_Mission_UpdateDependencies( void ) {
	int i;
	for ( i = 0; i < g_missionState.manifest.objective_count; ++i ) {
		missionObjOutcome_t *out = &g_missionState.result.objectives[i];
		if ( out->status == MISSION_OBJ_PENDING && G_Mission_AreDepsReady( i ) ) {
			out->status = MISSION_OBJ_ACTIVE;
			g_missionState.hudDirty = 1;
			trap->Print( "=== Objective Active: %s ===\n", out->id );
		}
	}
}

static qboolean G_Mission_ObjectiveAnchorClear( int objIdx, const vec3_t origin ) {
	const missionObjectiveDef_t *def = &g_missionState.manifest.objectives[objIdx];
	trace_t tr;
	vec3_t mins, maxs;
	int i;

	if ( def->type == MISSION_OBJ_EXTRACT_ZONE ) {
		return qtrue;
	}
	if ( DistanceSquared( origin, g_missionState.entranceOrigin ) < MISSION_MIN_SEPARATION_SQ ) {
		return qfalse;
	}
	for ( i = 0; i < g_missionState.manifest.objective_count; ++i ) {
		const missionObjRuntime_t *other = &g_missionState.objRt[i];
		if ( i != objIdx && other->hasAnchor ) {
			float minDistSq = g_missionState.manifest.objectives[i].type == MISSION_OBJ_EXTRACT_ZONE
				? MISSION_MIN_SEPARATION_SQ : ( 96.0f * 96.0f );
			if ( DistanceSquared( origin, other->origin ) < minDistSq ) {
				return qfalse;
			}
		}
	}
	if ( def->type != MISSION_OBJ_HACK_TERMINAL && def->type != MISSION_OBJ_DESTROY_TARGET ) {
		return qtrue;
	}
	if ( def->type == MISSION_OBJ_HACK_TERMINAL ) {
		VectorSet( mins, -18, -18, 0 );
		VectorSet( maxs, 18, 18, 52 );
	} else {
		VectorSet( mins, -24, -24, 0 );
		VectorSet( maxs, 24, 24, 64 );
	}
	trap->Trace( &tr, origin, mins, maxs, origin, ENTITYNUM_NONE, MASK_PLAYERSOLID, qfalse, 0, 0 );
	return !tr.startsolid && !tr.allsolid;
}

static qboolean G_Mission_ResolveObjectiveAnchor( int objIdx, vec3_t outOrigin, vec3_t outAngles ) {
	const missionObjectiveDef_t *def = &g_missionState.manifest.objectives[objIdx];
	const char *role = G_Mission_RoleForObjType( def->type );
	int count = G_Mission_GetMarkerCount();
	const missionMarker_t *best = NULL;
	float bestDist = -1.0f;
	int i;

	/* An explicit tag is authoritative; do not silently substitute an unsafe marker. */
	if ( def->slot_tag[0] ) {
		for ( i = 0; i < count; ++i ) {
			const missionMarker_t *m = G_Mission_GetMarker( i );
			if ( m && !Q_stricmp( m->role, role ) && !Q_stricmp( m->tag, def->slot_tag ) ) {
				if ( !G_Mission_ObjectiveAnchorClear( objIdx, m->origin ) ) {
					trap->Print( S_COLOR_RED "G_Mission: objective '%s' tagged marker is blocked or too close to another mission location\n", def->id );
					return qfalse;
				}
				VectorCopy( m->origin, outOrigin );
				VectorCopy( m->angles, outAngles );
				return qtrue;
			}
		}
	}

	/* Prefer the most distant safe objective marker. */
	for ( i = 0; i < count; ++i ) {
		const missionMarker_t *m = G_Mission_GetMarker( i );
		if ( m && !Q_stricmp( m->role, role ) ) {
			float dist = DistanceSquared( m->origin, g_missionState.entranceOrigin );
			if ( G_Mission_ObjectiveAnchorClear( objIdx, m->origin ) &&
				( !best || ( def->type != MISSION_OBJ_EXTRACT_ZONE && dist > bestDist ) ) ) {
				best = m;
				bestDist = dist;
			}
		}
	}
	if ( best ) {
		VectorCopy( best->origin, outOrigin );
		VectorCopy( best->angles, outAngles );
		return qtrue;
	}

	if ( def->type == MISSION_OBJ_EXTRACT_ZONE ) {
		VectorCopy( g_missionState.entranceOrigin, outOrigin );
		VectorCopy( g_missionState.entranceAngles, outAngles );
		return qtrue;
	}

	/* On stock maps, choose the farthest clear spawn anchor from the actual entrance. */
	for ( i = 0; i < G_Garrison_GetFallbackAnchorCount(); ++i ) {
		vec3_t origin, angles;
		float dist;
		if ( !G_Garrison_GetFallbackAnchor( i, origin, angles ) ||
			!G_Mission_ObjectiveAnchorClear( objIdx, origin ) ) {
			continue;
		}
		dist = DistanceSquared( origin, g_missionState.entranceOrigin );
		if ( dist > bestDist ) {
			bestDist = dist;
			VectorCopy( origin, outOrigin );
			VectorCopy( angles, outAngles );
		}
	}
	return bestDist >= 0.0f;
}

static void G_Mission_SabotageDie( gentity_t *self, gentity_t *inflictor, gentity_t *attacker, int damage, int mod ) {
	int i;
	(void)inflictor;
	(void)attacker;
	(void)damage;
	(void)mod;

	for ( i = 0; i < g_missionState.manifest.objective_count; ++i ) {
		if ( g_missionState.objRt[i].entityNum == self->s.number ) {
			const missionObjectiveDef_t *def = &g_missionState.manifest.objectives[i];
			G_AddEvent( self, EV_MISSILE_MISS, 0 );
			G_Mission_MarkObjCompleted( i );
			if ( def->trigger_alert_on_complete ) {
				G_Garrison_RaiseAlert( self->r.currentOrigin );
			}
			g_missionState.objRt[i].entityNum = -1;
			break;
		}
	}

	G_FreeEntity( self );
}

static void G_Mission_LoadTransport( void ) {
	char json[8192], error[MISSION_MAX_ERROR_LEN];
	fileHandle_t f = 0;
	int len = trap->FS_Open( "data/mission_transports.json", &f, FS_READ );
	if ( !f ) {
		return;
	}
	if ( len <= 0 || len >= (int)sizeof( json ) ) {
		trap->FS_Close( f );
		trap->Print( S_COLOR_YELLOW "G_Mission: invalid transport catalog size\n" );
		return;
	}
	trap->FS_Read( json, len, f );
	trap->FS_Close( f );
	json[len] = '\0';
	if ( !G_Mission_ParseTransportCatalogJson( json, g_missionState.manifest.player.faction_id,
		&g_missionState.transport, error, sizeof( error ) ) ) {
		trap->Print( S_COLOR_YELLOW "G_Mission: transport catalog: %s\n", error );
		return;
	}
	f = 0;
	len = trap->FS_Open( g_missionState.transport.model, &f, FS_READ );
	if ( f ) {
		trap->FS_Close( f );
	}
	if ( len <= 0 || !f ) {
		trap->Print( S_COLOR_YELLOW "G_Mission: transport model '%s' is missing\n", g_missionState.transport.model );
		return;
	}
	g_missionState.hasTransport = qtrue;
}

static qboolean G_Mission_FindTransportSpot( const vec3_t anchor, vec3_t origin ) {
	static const float directions[8][2] = {
		{ 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 },
		{ 0.707107f, 0.707107f }, { -0.707107f, 0.707107f },
		{ -0.707107f, -0.707107f }, { 0.707107f, -0.707107f }
	};
	const missionTransportDef_t *def = &g_missionState.transport;
	vec3_t mins, maxs, start, end;
	float distance = def->radius + 32.0f;
	int i, j;
	VectorSet( mins, -def->radius, -def->radius, 0 );
	VectorSet( maxs, def->radius, def->radius, def->height );
	for ( i = 0; i < 8; ++i ) {
		trace_t tr;
		qboolean nearObjective = qfalse;
		VectorSet( start, anchor[0] + directions[i][0] * distance,
			anchor[1] + directions[i][1] * distance, anchor[2] + 32.0f );
		VectorCopy( start, end );
		end[2] -= 160.0f;
		for ( j = 0; j < g_missionState.manifest.objective_count; ++j ) {
			const missionObjRuntime_t *rt = &g_missionState.objRt[j];
			if ( rt->hasAnchor && g_missionState.manifest.objectives[j].type != MISSION_OBJ_EXTRACT_ZONE &&
				DistanceSquared( start, rt->origin ) < distance * distance ) {
				nearObjective = qtrue;
				break;
			}
		}
		if ( nearObjective ) {
			continue;
		}
		for ( j = 0; j < g_missionState.transportCount; ++j ) {
			const float *placed = g_missionState.transportOrigins[j];
			if ( start[0] > placed[0] - 2 * def->radius && start[0] < placed[0] + 2 * def->radius &&
				start[1] > placed[1] - 2 * def->radius && start[1] < placed[1] + 2 * def->radius ) {
				break;
			}
		}
		if ( j < g_missionState.transportCount ) {
			continue;
		}
		trap->Trace( &tr, start, mins, maxs, end, ENTITYNUM_NONE, MASK_SOLID, qfalse, 0, 0 );
		if ( !tr.startsolid && !tr.allsolid && tr.fraction < 1.0f && tr.plane.normal[2] >= 0.7f ) {
			VectorCopy( tr.endpos, origin );
			origin[2] += def->floor_offset + 1.0f;
			return qtrue;
		}
	}
	return qfalse;
}

static void G_Mission_SpawnTransport( const vec3_t anchor, const vec3_t angles ) {
	const missionTransportDef_t *def = &g_missionState.transport;
	vec3_t origin, modelAngles;
	gentity_t *ent, *colliders[MISSION_MAX_TRANSPORT_COLLIDERS];
	int count = 0, i, x, y, z, nx, nz, radius, halfHeight;
	float yaw, cosine, sine;
	if ( !G_Mission_FindTransportSpot( anchor, origin ) ) {
		trap->Print( S_COLOR_YELLOW "G_Mission: no clear transport location near (%.0f %.0f %.0f)\n",
			anchor[0], anchor[1], anchor[2] );
		return;
	}
	ent = G_Spawn( qtrue );
	if ( !ent ) {
		trap->Print( S_COLOR_YELLOW "G_Mission: failed to allocate transport entity\n" );
		return;
	}
	ent->classname = "mission_transport";
	ent->s.eType = ET_GENERAL;
	ent->s.modelindex = G_ModelIndex( def->model );
	ent->s.iModelScale = def->scale_percent;
	VectorSet( ent->r.mins, -def->radius, -def->radius, -def->floor_offset );
	VectorSet( ent->r.maxs, def->radius, def->radius, def->height - def->floor_offset );
	G_SetOrigin( ent, origin );
	VectorCopy( angles, modelAngles );
	G_SetAngles( ent, modelAngles );

	/* Non-brush entity bounds have limited, symmetric network encoding. */
	nx = (int)ceilf( def->radius / 180.0f );
	nz = (int)ceilf( def->height / 446.0f );
	radius = (int)ceilf( def->radius / nx );
	halfHeight = (int)ceilf( def->height / ( 2 * nz ) );
	yaw = DEG2RAD( angles[YAW] );
	cosine = cosf( yaw );
	sine = sinf( yaw );
	for ( i = 0; i < ( def->box_count ? def->box_count : nx * nx * nz ); ++i ) {
		vec3_t center;
		int boxRadius, boxHalfHeight;
		gentity_t *box = G_Spawn( qfalse );
		if ( !box ) {
			while ( count > 0 ) {
				G_FreeEntity( colliders[--count] );
			}
			G_FreeEntity( ent );
			trap->Print( S_COLOR_YELLOW "G_Mission: insufficient entities for transport collision\n" );
			return;
		}
		colliders[count++] = box;
		if ( def->box_count ) {
			const missionTransportBox_t *shape = &def->boxes[i];
			VectorSet( center, origin[0] + shape->center[0] * cosine - shape->center[1] * sine,
				origin[1] + shape->center[0] * sine + shape->center[1] * cosine,
				origin[2] + shape->center[2] );
			boxRadius = (int)ceilf( shape->radius * ( fabsf( cosine ) + fabsf( sine ) ) );
			boxHalfHeight = shape->half_height;
		} else {
			x = i % nx;
			y = ( i / nx ) % nx;
			z = i / ( nx * nx );
			VectorSet( center, origin[0] + ( 2 * x + 1 - nx ) * radius,
				origin[1] + ( 2 * y + 1 - nx ) * radius,
				origin[2] - def->floor_offset + ( 2 * z + 1 ) * halfHeight );
			boxRadius = radius;
			boxHalfHeight = halfHeight;
		}
		box->classname = "mission_transport_collision";
		box->s.eType = ET_GENERAL;
		box->s.eFlags |= EF_NODRAW;
		box->r.contents = CONTENTS_SOLID;
		VectorSet( box->r.mins, -boxRadius, -boxRadius, -boxHalfHeight );
		VectorSet( box->r.maxs, boxRadius, boxRadius, boxHalfHeight );
		G_SetOrigin( box, center );
		trap->LinkEntity( (sharedEntity_t *)box );
	}
	trap->LinkEntity( (sharedEntity_t *)ent );
	VectorCopy( origin, g_missionState.transportOrigins[g_missionState.transportCount++] );
	trap->Print( "G_Mission: transport at (%.0f %.0f %.0f)\n", origin[0], origin[1], origin[2] );
}

static qboolean G_Mission_NeedsTransport( const vec3_t anchor, vec3_t *previousAnchors, int count ) {
	int i;
	for ( i = 0; i < count; ++i ) {
		if ( DistanceSquared( anchor, previousAnchors[i] ) <= MISSION_EXTRACT_RANGE_SQ ) {
			return qfalse;
		}
	}
	return qtrue;
}

static void G_Mission_SpawnObjectives( void ) {
	int i, pass;
	if ( g_missionState.objsSpawned ) {
		return;
	}
	g_missionState.objsSpawned = qtrue;

	/* Resolve extraction first so every objective is checked against it. */
	for ( pass = 0; pass < 2; ++pass ) {
		for ( i = 0; i < g_missionState.manifest.objective_count; ++i ) {
			missionObjectiveDef_t *def = &g_missionState.manifest.objectives[i];
			missionObjRuntime_t *rt = &g_missionState.objRt[i];
			if ( ( def->type == MISSION_OBJ_EXTRACT_ZONE ) != ( pass == 0 ) ) {
				continue;
			}
			rt->entityNum = -1;
			rt->hasAnchor = G_Mission_ResolveObjectiveAnchor( i, rt->origin, rt->angles );
			if ( !rt->hasAnchor ) {
				trap->Print( S_COLOR_RED "G_Mission: no safe anchor found for objective '%s'\n", def->id );
				G_Mission_Finish( MISSION_STATUS_ERROR, "objective_anchor_unavailable", qfalse );
				return;
			}
			trap->Print( "G_Mission: %s anchor '%s' at (%.0f %.0f %.0f)\n",
				def->type == MISSION_OBJ_EXTRACT_ZONE ? "extraction" : "objective", def->id,
				rt->origin[0], rt->origin[1], rt->origin[2] );
			if ( def->type != MISSION_OBJ_EXTRACT_ZONE &&
				DistanceSquared( rt->origin, g_missionState.entranceOrigin ) < MISSION_RECOMMENDED_SEPARATION_SQ ) {
				trap->Print( S_COLOR_YELLOW "G_Mission: objective '%s' is less than 512 units from the entrance\n", def->id );
			}
			if ( def->type != MISSION_OBJ_EXTRACT_ZONE ) {
				int j;
				for ( j = 0; j < g_missionState.manifest.objective_count; ++j ) {
					if ( g_missionState.manifest.objectives[j].type == MISSION_OBJ_EXTRACT_ZONE &&
						g_missionState.objRt[j].hasAnchor &&
						DistanceSquared( rt->origin, g_missionState.objRt[j].origin ) < MISSION_RECOMMENDED_SEPARATION_SQ ) {
						trap->Print( S_COLOR_YELLOW "G_Mission: objective '%s' is less than 512 units from extraction '%s'\n",
							def->id, g_missionState.manifest.objectives[j].id );
					}
				}
			}
		}
	}

	if ( g_missionState.hasTransport ) {
		vec3_t transportAnchors[MISSION_MAX_OBJECTIVES + 1];
		int transportCount = 1;
		VectorCopy( g_missionState.entranceOrigin, transportAnchors[0] );
		G_Mission_SpawnTransport( g_missionState.entranceOrigin, g_missionState.entranceAngles );
		for ( i = 0; i < g_missionState.manifest.objective_count; ++i ) {
			missionObjRuntime_t *rt = &g_missionState.objRt[i];
			if ( g_missionState.manifest.objectives[i].type != MISSION_OBJ_EXTRACT_ZONE || !rt->hasAnchor ) {
				continue;
			}
			if ( G_Mission_NeedsTransport( rt->origin, transportAnchors, transportCount ) ) {
				VectorCopy( rt->origin, transportAnchors[transportCount++] );
				G_Mission_SpawnTransport( rt->origin, rt->angles );
			}
		}
	}

	for ( i = 0; i < g_missionState.manifest.objective_count; ++i ) {
		missionObjectiveDef_t *def = &g_missionState.manifest.objectives[i];
		missionObjRuntime_t *rt = &g_missionState.objRt[i];
		gentity_t *ent = NULL;

		if ( def->type == MISSION_OBJ_HACK_TERMINAL ) {
			ent = G_Spawn( qtrue );
			if ( ent ) {
				ent->classname = "mission_terminal";
				ent->s.eType = ET_GENERAL;
				ent->s.eFlags |= EF_RADAROBJECT;
				ent->s.constantLight = ( 64 | ( 220 << 8 ) | ( 255 << 16 ) | ( 48 << 24 ) );
				ent->r.svFlags |= SVF_PLAYER_USABLE;
				ent->r.contents = CONTENTS_SOLID;
				VectorSet( ent->r.mins, -18, -18, 0 );
				VectorSet( ent->r.maxs, 18, 18, 52 );
				G_SetOrigin( ent, rt->origin );
				VectorCopy( rt->angles, ent->s.angles );
				trap->LinkEntity( (sharedEntity_t *)ent );
				rt->entityNum = ent->s.number;
				rt->spawned = qtrue;
			}
		} else if ( def->type == MISSION_OBJ_DESTROY_TARGET ) {
			ent = G_Spawn( qtrue );
			if ( ent ) {
				int hp = ( def->health > 0 ) ? def->health : 1000;
				ent->classname = "mission_sabotage_target";
				ent->s.eType = ET_GENERAL;
				ent->s.constantLight = ( 255 | ( 96 << 8 ) | ( 32 << 16 ) | ( 48 << 24 ) );
				ent->takedamage = qtrue;
				ent->health = hp;
				ent->maxHealth = hp;
				ent->die = G_Mission_SabotageDie;
				ent->r.contents = CONTENTS_SOLID;
				VectorSet( ent->r.mins, -24, -24, 0 );
				VectorSet( ent->r.maxs, 24, 24, 64 );
				G_SetOrigin( ent, rt->origin );
				VectorCopy( rt->angles, ent->s.angles );
				trap->LinkEntity( (sharedEntity_t *)ent );
				rt->entityNum = ent->s.number;
				rt->maxHealth = hp;
				rt->spawned = qtrue;
			}
		} else if ( def->type == MISSION_OBJ_CAPTURE_TARGET ) {
			const char *unitId = def->unit_type_id[0] ? def->unit_type_id : "officer_target";
			gentity_t *vip = G_Garrison_SpawnSpecialUnit( unitId, rt->origin, rt->angles );
			if ( vip ) {
				rt->entityNum = vip->s.number;
				rt->vipState = VIP_HOSTILE;
				rt->spawned = qtrue;
			} else {
				/* Keep objective trackable even on maps where the special unit template is missing */
				trap->Print( S_COLOR_YELLOW "G_Mission: VIP spawn failed for '%s' (unit '%s')\n", def->id, unitId );
				rt->vipState = VIP_HOSTILE;
				rt->spawned = qtrue;
			}
		} else if ( def->type == MISSION_OBJ_EXTRACT_ZONE ) {
			rt->spawned = qtrue;
	}
	}

	g_missionState.hudDirty = 1;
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
	for ( i = 0; i < MISSION_MAX_OBJECTIVES; ++i ) {
		g_missionState.objRt[i].entityNum = -1;
	}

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
	g_missionState.lastFrameMs = level.time;
	g_missionState.hudDirty = 1;
	G_Mission_ResolvePlayerLoadout( &g_missionState.manifest.player, g_missionState.manifest.mission_type, &g_missionState.resolvedLoadout );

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

	G_Mission_LoadTransport();
	G_Garrison_Init( &g_missionState.manifest );
	G_Mission_PublishHudState( qtrue );

	trap->Print( "=== Mission Loaded: %s | type=%s | template=%s | objectives=%d | garrison_total=%d ===\n",
		g_missionState.manifest.mission_id,
		G_Mission_TypeName( g_missionState.manifest.mission_type ),
		g_missionState.manifest.map.template_id,
		g_missionState.manifest.objective_count,
		g_missionState.result.garrison_outcome.initial_total );
}

void G_Mission_SelectPlayerSpawn( gentity_t *ent, vec3_t origin, vec3_t angles ) {
	int i, count;
	const missionMarker_t *spawnMarker = NULL;

	if ( !g_missionState.active || !ent || !ent->client || ent->s.number != 0 ) {
		return;
	}

	/* Place player at player_spawn marker matching spawn_tag if present */
	count = G_Mission_GetMarkerCount();
	for ( i = 0; i < count; ++i ) {
		const missionMarker_t *m = G_Mission_GetMarker( i );
		if ( m && !Q_stricmp( m->role, "player_spawn" ) ) {
			if ( !spawnMarker ) {
				spawnMarker = m;
			}
			if ( g_missionState.manifest.player.spawn_tag[0] &&
				!Q_stricmp( m->tag, g_missionState.manifest.player.spawn_tag ) ) {
				spawnMarker = m;
				break;
			}
		}
	}
	if ( spawnMarker ) {
		trace_t tr;
		vec3_t mins = { -15, -15, DEFAULT_MINS_2 };
		vec3_t maxs = { 15, 15, DEFAULT_MAXS_2 };
		trap->Trace( &tr, spawnMarker->origin, mins, maxs, spawnMarker->origin,
			ent->s.number, MASK_PLAYERSOLID, qfalse, 0, 0 );
		if ( !tr.startsolid && !tr.allsolid ) {
			VectorCopy( spawnMarker->origin, origin );
			VectorCopy( spawnMarker->angles, angles );
		} else {
			trap->Print( S_COLOR_YELLOW "G_Mission: player spawn marker is blocked; using stock spawn\n" );
		}
	} else if ( count == 0 && g_missionState.hasTransport && !g_missionState.hasEntrance ) {
		vec3_t transportOrigin;
		if ( !G_Mission_FindTransportSpot( origin, transportOrigin ) ) {
			for ( i = 0; i < G_Garrison_GetFallbackAnchorCount(); ++i ) {
				trace_t tr;
				vec3_t candidate, candidateAngles;
				vec3_t mins = { -15, -15, DEFAULT_MINS_2 };
				vec3_t maxs = { 15, 15, DEFAULT_MAXS_2 };
				if ( !G_Garrison_GetFallbackAnchor( i, candidate, candidateAngles ) ) {
					continue;
				}
				trap->Trace( &tr, candidate, mins, maxs, candidate, ent->s.number,
					MASK_PLAYERSOLID, qfalse, 0, 0 );
				if ( !tr.startsolid && !tr.allsolid && G_Mission_FindTransportSpot( candidate, transportOrigin ) ) {
					VectorCopy( candidate, origin );
					VectorCopy( candidateAngles, angles );
					trap->Print( "G_Mission: selected stock spawn with transport clearance\n" );
					break;
				}
			}
		}
	}
}

qboolean G_Mission_ApplyPlayerForcePowers( gentity_t *ent ) {
	const missionResolvedLoadout_t *r = &g_missionState.resolvedLoadout;
	int i;
	int firstActive = -1;

	if ( !g_missionState.active || !ent || !ent->client || ent->s.number != 0 || !r->force_configured ) {
		return qfalse;
	}

	ent->client->ps.fd.forceRank = r->force_rank;
	ent->client->ps.fd.forceSide = r->force_side;
	ent->client->ps.fd.forcePowersKnown = 0;

	for ( i = 0; i < NUM_FORCE_POWERS; ++i ) {
		int lvl = r->force_power_level[i];
		ent->client->ps.fd.forcePowerLevel[i] = lvl;
		ent->client->ps.fd.forcePowerBaseLevel[i] = lvl;
		if ( lvl > 0 ) {
			ent->client->ps.fd.forcePowersKnown |= ( 1 << i );
			if ( firstActive < 0 && i != FP_LEVITATION &&
				i != FP_SABER_OFFENSE && i != FP_SABER_DEFENSE && i != FP_SABERTHROW ) {
				firstActive = i;
			}
		}
	}

	ent->client->ps.fd.forceUsingAdded = 0;
	ent->client->ps.fd.forcePower = ent->client->ps.fd.forcePowerMax = ( r->force_rank > 0 ) ? ammoData[AMMO_FORCE].max : 0;
	ent->client->ps.fd.forcePowerSelected = ( firstActive >= 0 ) ? firstActive : 0;

	if ( r->force_power_level[FP_SABER_OFFENSE] >= FORCE_LEVEL_1 ) {
		int style = r->force_power_level[FP_SABER_OFFENSE];
		if ( style > FORCE_LEVEL_3 ) style = FORCE_LEVEL_3;
		ent->client->ps.fd.saberAnimLevel = style;
	} else {
		ent->client->ps.fd.saberAnimLevel = FORCE_LEVEL_1;
	}

	ent->client->sess.setForce = qtrue;
	trap->SendServerCommand( ent->s.number, va( "nfr %i %i %i", r->force_rank, 0, ent->client->sess.sessionTeam ) );
	return qtrue;
}

void G_Mission_OnClientSpawn( gentity_t *ent ) {
	const missionResolvedLoadout_t *r = &g_missionState.resolvedLoadout;
	int i;
	if ( !g_missionState.active || !ent || !ent->client || ent->s.number != 0 ) {
		return;
	}
	if ( !g_missionState.hasEntrance ) {
		VectorCopy( ent->client->ps.origin, g_missionState.entranceOrigin );
		VectorCopy( ent->client->ps.viewangles, g_missionState.entranceAngles );
		g_missionState.hasEntrance = qtrue;
		trap->Print( "G_Mission: entrance at (%.0f %.0f %.0f)\n",
			g_missionState.entranceOrigin[0], g_missionState.entranceOrigin[1], g_missionState.entranceOrigin[2] );
	}

	/* Apply resolved HP & armor (from player.attributes or explicit manifest values) */
	if ( r->health > 0 ) {
		ent->health = ent->client->pers.maxHealth =
			ent->client->ps.stats[STAT_MAX_HEALTH] =
			ent->client->ps.stats[STAT_HEALTH] = r->health;
	}
	if ( r->armor >= 0 ) {
		ent->client->ps.stats[STAT_ARMOR] = r->armor;
	}

	/* Apply resolved weapons and per-ammo starting caps */
	if ( r->weapon_count > 0 ) {
		int weapBits = 0;
		int startWeap = G_Garrison_MapWeaponName( r->starting_weapon );
		int firstWeap = WP_NONE;
		for ( i = 0; i < r->weapon_count; ++i ) {
			int w = G_Garrison_MapWeaponName( r->weapons[i] );
			if ( w > WP_NONE && w < WP_NUM_WEAPONS ) {
				int ammoIdx = weaponData[w].ammoIndex;
				int amt = 200;
				weapBits |= ( 1 << w );
				if ( ammoIdx == AMMO_THERMAL || ammoIdx == AMMO_TRIPMINE || ammoIdx == AMMO_DETPACK ) {
					amt = 6;
				} else if ( ammoIdx == AMMO_ROCKETS ) {
					amt = 10;
				}
				if ( ammoIdx > AMMO_NONE && ammoIdx < AMMO_MAX ) {
					if ( ammoData[ammoIdx].max > 0 && amt > ammoData[ammoIdx].max ) {
						amt = ammoData[ammoIdx].max;
					}
					ent->client->ps.ammo[ammoIdx] = amt;
				}
				if ( firstWeap == WP_NONE ) {
					firstWeap = w;
				}
			}
		}
		if ( firstWeap != WP_NONE ) {
			ent->client->ps.stats[STAT_WEAPONS] = weapBits;
			if ( startWeap <= WP_NONE || !( weapBits & ( 1 << startWeap ) ) ) {
				startWeap = firstWeap;
			}
			ent->client->ps.weapon = startWeap;
			ent->s.weapon = startWeap;
			ent->client->ps.weaponstate = WEAPON_READY;
			if ( weapBits & ( 1 << WP_SABER ) ) {
				if ( !ent->client->saber[0].model[0] ) {
					WP_SaberInitBladeData( ent );
					G_SaberModelSetup( ent );
				}
				if ( startWeap == WP_SABER ) {
					ent->client->ps.saberHolstered = 0;
				}
			}
		}
	}

	if ( r->force_configured && r->force_rank == 0 ) {
		ent->client->ps.fd.forcePower = ent->client->ps.fd.forcePowerMax = 0;
	}

	trap->Print( "G_Mission: player loadout HP=%d Armor=%d Weapons=%d ForceRank=%d (%d/%d pts, side=%d)\n",
		ent->health, ent->client->ps.stats[STAT_ARMOR], r->weapon_count,
		r->force_rank, r->force_points_spent, r->force_points_budget, r->force_side );

	ent->flags &= ~FL_NOTARGET;
	ent->client->tempSpectate = 0;
	ent->client->playerTeam = ent->s.teamowner = NPCTEAM_PLAYER;
	ent->client->enemyTeam = NPCTEAM_ENEMY;

	if ( !g_missionState.introShown ) {
		const char *firstLabel = "Complete mission objectives";
		g_missionState.introShown = qtrue;
		if ( g_missionState.manifest.objective_count > 0 ) {
			const missionObjectiveDef_t *firstObj = &g_missionState.manifest.objectives[0];
			firstLabel = firstObj->label[0] ? firstObj->label : firstObj->id;
		}
		trap->SendServerCommand( 0, va( "cp \"MISSION ACTIVE\n%s\n\"", firstLabel ) );
		G_Mission_PublishHudState( qtrue );
	}
}

static void G_Mission_CompleteExtraction( int extractIdx ) {
	missionObjOutcome_t *extOut = &g_missionState.result.objectives[extractIdx];
	int i;

	for ( i = 0; i < g_missionState.manifest.objective_count; ++i ) {
		if ( g_missionState.manifest.objectives[i].type == MISSION_OBJ_CAPTURE_TARGET &&
			g_missionState.objRt[i].vipState == VIP_ESCORTING ) {
			g_missionState.objRt[i].vipState = VIP_EXTRACTED;
			if ( extOut->escorted_target_count < MISSION_MAX_ESCORT_TARGETS ) {
				const char *uid = g_missionState.manifest.objectives[i].unit_type_id[0]
					? g_missionState.manifest.objectives[i].unit_type_id
					: "officer_target";
				Q_strncpyz( extOut->escorted_targets[extOut->escorted_target_count], uid, MISSION_MAX_ID_LEN );
				extOut->escorted_target_count++;
			}
			G_Mission_MarkObjCompleted( i );
		}
	}

	G_Mission_MarkObjCompleted( extractIdx );
	g_missionState.result.player_outcome.extracted = 1;
}

qboolean G_Mission_TryUse( gentity_t *ent ) {
	int i;
	if ( !g_missionState.active || g_missionState.finalized || !ent || ent->s.number != 0 ) {
		return qfalse;
	}

	for ( i = 0; i < g_missionState.manifest.objective_count; ++i ) {
		const missionObjectiveDef_t *def = &g_missionState.manifest.objectives[i];
		missionObjRuntime_t *rt = &g_missionState.objRt[i];
		missionObjOutcome_t *out = &g_missionState.result.objectives[i];
		if ( out->status != MISSION_OBJ_ACTIVE || !rt->hasAnchor ) {
			continue;
		}
		if ( def->type == MISSION_OBJ_HACK_TERMINAL ) {
			if ( DistanceSquared( ent->r.currentOrigin, rt->origin ) <= MISSION_INTERACT_RANGE_SQ ) {
				if ( def->trigger_alert_on_start && !rt->alertOnStartFired ) {
					rt->alertOnStartFired = qtrue;
					G_Garrison_RaiseAlert( rt->origin );
				}
				return qtrue;
			}
		} else if ( def->type == MISSION_OBJ_CAPTURE_TARGET && rt->vipState == VIP_SUBDUED && rt->entityNum >= 0 ) {
			gentity_t *vip = &g_entities[rt->entityNum];
			if ( vip->inuse && DistanceSquared( ent->r.currentOrigin, vip->r.currentOrigin ) <= MISSION_INTERACT_RANGE_SQ ) {
				return qtrue;
			}
		}
	}
	return qfalse;
}

void G_Mission_OnEntityDamaged( gentity_t *targ, gentity_t *attacker, int take ) {
	int i;
	(void)attacker;
	(void)take;

	if ( !g_missionState.active || g_missionState.finalized || !targ ) {
		return;
	}

	for ( i = 0; i < g_missionState.manifest.objective_count; ++i ) {
		const missionObjectiveDef_t *def = &g_missionState.manifest.objectives[i];
		missionObjRuntime_t *rt = &g_missionState.objRt[i];
		missionObjOutcome_t *out = &g_missionState.result.objectives[i];

		if ( rt->entityNum != targ->s.number ) {
			continue;
		}

		if ( def->type == MISSION_OBJ_DESTROY_TARGET && rt->maxHealth > 0 && out->status == MISSION_OBJ_ACTIVE ) {
			double frac = 1.0 - ( (double)targ->health / (double)rt->maxHealth );
			if ( frac < 0.0 ) frac = 0.0;
			if ( frac > 1.0 ) frac = 1.0;
			out->progress = frac;
			g_missionState.hudDirty = 1;
		} else if ( def->type == MISSION_OBJ_CAPTURE_TARGET ) {
			if ( rt->vipState == VIP_ESCORTING ) {
				/* Protect escorted VIP from lethal friendly damage once secured */
				if ( targ->health < 1 ) {
					targ->health = 1;
					if ( targ->client ) {
						targ->client->ps.stats[STAT_HEALTH] = 1;
					}
				}
			} else if ( rt->vipState == VIP_HOSTILE && targ->client ) {
				int maxHp = ( targ->client->pers.maxHealth > 0 ) ? targ->client->pers.maxHealth : 100;
				double pct = ( def->subdue_hp_pct > 0.0 && def->subdue_hp_pct < 1.0 ) ? def->subdue_hp_pct : 0.25;
				int threshold = (int)( (double)maxHp * pct );
				if ( threshold < 1 ) threshold = 1;

				if ( targ->health <= threshold && !def->allow_lethal ) {
					targ->health = threshold;
					targ->client->ps.stats[STAT_HEALTH] = threshold;
					targ->client->ps.stats[STAT_WEAPONS] = 0;
					targ->client->ps.weapon = WP_NONE;
					targ->client->playerTeam = targ->s.teamowner = NPCTEAM_NEUTRAL;
					targ->client->enemyTeam = NPCTEAM_FREE;
					if ( targ->NPC ) {
						targ->NPC->behaviorState = targ->NPC->defaultBehavior = BS_WAIT;
					}
					rt->vipState = VIP_SUBDUED;
					out->progress = 0.5;
					g_missionState.hudDirty = 1;
					trap->Print( "=== Capture Target Subdued: %s (use to secure) ===\n", out->id );
				}
			}
		}
	}
}

void G_Mission_OnEntityKilled( gentity_t *self, gentity_t *attacker ) {
	int i;
	(void)attacker;

	if ( !g_missionState.active || g_missionState.finalized || !self ) {
		return;
	}

	if ( self->s.number == 0 ) {
		G_Mission_Finish( MISSION_STATUS_DEFEAT, "player_killed", qfalse );
		return;
	}

	for ( i = 0; i < g_missionState.manifest.objective_count; ++i ) {
		const missionObjectiveDef_t *def = &g_missionState.manifest.objectives[i];
		missionObjRuntime_t *rt = &g_missionState.objRt[i];
		missionObjOutcome_t *out = &g_missionState.result.objectives[i];

		if ( def->type == MISSION_OBJ_CAPTURE_TARGET && rt->entityNum == self->s.number ) {
			rt->vipState = VIP_KILLED;
			if ( !def->allow_lethal ) {
				out->status = MISSION_OBJ_FAILED;
				g_missionState.hudDirty = 1;
				G_Mission_Finish( MISSION_STATUS_DEFEAT, "capture_target_killed", qfalse );
			} else {
				G_Mission_MarkObjCompleted( i );
			}
			return;
		}
	}
}

static void G_Mission_CheckAllComplete( void ) {
	int i;
	for ( i = 0; i < g_missionState.manifest.objective_count; ++i ) {
		if ( g_missionState.manifest.objectives[i].required &&
			g_missionState.result.objectives[i].status != MISSION_OBJ_COMPLETED ) {
			return;
		}
	}
	G_Mission_Finish( MISSION_STATUS_VICTORY, "all_required_objectives_completed", qfalse );
}

void G_Mission_RunFrame( void ) {
	gentity_t *player = &g_entities[0];
	qboolean hasLivePlayer = ( player->inuse && player->client && player->health > 0 );
	qboolean holdingUse = ( hasLivePlayer && ( player->client->pers.cmd.buttons & BUTTON_USE ) ) ? qtrue : qfalse;
	double dtSec;
	int i;

	if ( !g_missionState.active ) {
		return;
	}

	dtSec = (double)( level.time - g_missionState.lastFrameMs ) / 1000.0;
	if ( dtSec < 0.0 ) dtSec = 0.0;
	if ( dtSec > 0.25 ) dtSec = 0.25;
	g_missionState.lastFrameMs = level.time;

	if ( g_missionState.quitScheduled && level.time >= g_missionState.quitAtTime ) {
		g_missionState.quitScheduled = qfalse;
		G_Mission_FlushResult( qtrue );
		return;
	}

	if ( g_missionState.finalized ) {
		G_Mission_PublishHudState( qfalse );
		return;
	}

	if ( g_missionState.hasEntrance && !g_missionState.objsSpawned &&
		( level.time - g_missionState.startTimeMs ) >= MISSION_SPAWN_DELAY_MS ) {
		G_Mission_SpawnObjectives();
	}
	if ( g_missionState.finalized ) {
		return;
	}
	if ( g_missionState.objsSpawned ) {
		G_Garrison_RunFrame();
	}

	if ( g_missionState.manifest.map.time_limit_sec > 0.0 &&
		G_Mission_ElapsedSec() >= g_missionState.manifest.map.time_limit_sec ) {
		G_Mission_Finish( MISSION_STATUS_DEFEAT, "time_limit_expired", qfalse );
		return;
	}

	G_Mission_UpdateDependencies();

	for ( i = 0; i < g_missionState.manifest.objective_count; ++i ) {
		const missionObjectiveDef_t *def = &g_missionState.manifest.objectives[i];
		missionObjRuntime_t *rt = &g_missionState.objRt[i];
		missionObjOutcome_t *out = &g_missionState.result.objectives[i];

		if ( out->status != MISSION_OBJ_ACTIVE ) {
			continue;
		}

		if ( def->type == MISSION_OBJ_HACK_TERMINAL && rt->hasAnchor && hasLivePlayer ) {
			if ( holdingUse && DistanceSquared( player->r.currentOrigin, rt->origin ) <= MISSION_INTERACT_RANGE_SQ ) {
				double dur = ( def->hack_duration_sec > 0.1 ) ? def->hack_duration_sec : 10.0;
				if ( def->trigger_alert_on_start && !rt->alertOnStartFired ) {
					rt->alertOnStartFired = qtrue;
					G_Garrison_RaiseAlert( rt->origin );
				}
				rt->holdElapsed += dtSec;
				out->progress = rt->holdElapsed / dur;
				if ( out->progress >= 1.0 ) {
					G_Mission_MarkObjCompleted( i );
					if ( def->trigger_alert_on_complete ) {
						G_Garrison_RaiseAlert( rt->origin );
					}
				} else {
					g_missionState.hudDirty = 1;
				}
			}
		} else if ( def->type == MISSION_OBJ_CAPTURE_TARGET && rt->entityNum >= 0 ) {
			gentity_t *vip = &g_entities[rt->entityNum];
			if ( !vip->inuse ) {
				continue;
			}
			if ( rt->vipState == VIP_SUBDUED && holdingUse && hasLivePlayer &&
				DistanceSquared( player->r.currentOrigin, vip->r.currentOrigin ) <= MISSION_INTERACT_RANGE_SQ ) {
				double dur = ( def->secure_duration_sec > 0.1 ) ? def->secure_duration_sec : 3.0;
				rt->holdElapsed += dtSec;
				if ( rt->holdElapsed >= dur ) {
					if ( def->require_escort ) {
						rt->vipState = VIP_ESCORTING;
						out->progress = 0.8;
						vip->client->playerTeam = vip->s.teamowner = NPCTEAM_PLAYER;
						vip->client->enemyTeam = NPCTEAM_ENEMY;
						if ( vip->NPC ) {
							vip->NPC->behaviorState = vip->NPC->defaultBehavior = BS_FOLLOW_LEADER;
							vip->NPC->goalEntity = player;
						}
						g_missionState.hudDirty = 1;
						trap->Print( "=== Capture Target Secured: escort %s to extraction ===\n", out->id );
					} else {
						rt->vipState = VIP_EXTRACTED;
						G_Mission_MarkObjCompleted( i );
					}
				} else {
					out->progress = 0.5 + 0.3 * ( rt->holdElapsed / dur );
					g_missionState.hudDirty = 1;
				}
			} else if ( rt->vipState == VIP_ESCORTING && hasLivePlayer && vip->NPC ) {
				vip->NPC->goalEntity = player;
			}
		} else if ( def->type == MISSION_OBJ_EXTRACT_ZONE && rt->hasAnchor && hasLivePlayer ) {
			if ( DistanceSquared( player->r.currentOrigin, rt->origin ) <= MISSION_EXTRACT_RANGE_SQ ) {
				qboolean allVipsPresent = qtrue;
				int j;
				for ( j = 0; j < g_missionState.manifest.objective_count; ++j ) {
					if ( g_missionState.manifest.objectives[j].type == MISSION_OBJ_CAPTURE_TARGET &&
						g_missionState.objRt[j].vipState == VIP_ESCORTING ) {
						gentity_t *vip = &g_entities[g_missionState.objRt[j].entityNum];
						if ( !vip->inuse || DistanceSquared( vip->r.currentOrigin, rt->origin ) > MISSION_ESCORT_RANGE_SQ ) {
							allVipsPresent = qfalse;
							break;
						}
					}
				}

				if ( allVipsPresent ) {
					double dur = ( def->hold_duration_sec > 0.1 ) ? def->hold_duration_sec : 2.0;
					rt->holdElapsed += dtSec;
					out->progress = rt->holdElapsed / dur;
					if ( out->progress >= 1.0 ) {
						G_Mission_CompleteExtraction( i );
					} else {
						g_missionState.hudDirty = 1;
					}
				}
			}
		}
	}

	G_Mission_UpdateDependencies();
	G_Mission_CheckAllComplete();
	G_Mission_PublishHudState( qfalse );
}

void G_Mission_Finish( missionStatus_t status, const char *endReason, qboolean immediateQuit ) {
	int elapsedMs;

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
	G_Mission_PublishHudState( qtrue );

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
	g_missionState.result.telemetry.alert_raised_at_sec = G_Mission_ElapsedSec();
	g_missionState.hudDirty = 1;
}

void G_Mission_Shutdown( int restart ) {
	if ( restart || !g_missionState.active || g_missionState.finalized ) {
		return;
	}

	g_missionState.finalized = qtrue;
	g_missionState.result.status = MISSION_STATUS_ABORTED;
	Q_strncpyz( g_missionState.result.end_reason, "server_shutdown", sizeof( g_missionState.result.end_reason ) );
	g_missionState.result.duration_sec = G_Mission_ElapsedSec();
	G_Mission_SnapshotPlayer();
	G_Mission_FlushResult( qfalse );
}

void Svcmd_MissionStatus_f( void ) {
	int i;
	if ( !g_missionState.active ) {
		trap->Print( "No active mission manifest.\n" );
		return;
	}

	trap->Print( "Mission '%s' | type=%s | template=%s | objectives=%d | alert=%d | finalized=%d\n",
		g_missionState.manifest.mission_id,
		G_Mission_TypeName( g_missionState.manifest.mission_type ),
		g_missionState.manifest.map.template_id,
		g_missionState.manifest.objective_count,
		G_Garrison_IsAlertRaised() ? 1 : 0,
		g_missionState.finalized ? 1 : 0 );

	for ( i = 0; i < g_missionState.result.objective_count; ++i ) {
		const missionObjOutcome_t *o = &g_missionState.result.objectives[i];
		trap->Print( "  [%d] %s status=%d progress=%.0f%%\n", i, o->id, (int)o->status, o->progress * 100.0 );
	}
}

void Svcmd_MissionAdvance_f( void ) {
	int i;
	if ( !g_missionState.active || g_missionState.finalized ) {
		trap->Print( "No active unfinalized mission.\n" );
		return;
	}

	G_Mission_UpdateDependencies();

	for ( i = 0; i < g_missionState.manifest.objective_count; ++i ) {
		const missionObjectiveDef_t *def = &g_missionState.manifest.objectives[i];
		missionObjRuntime_t *rt = &g_missionState.objRt[i];
		missionObjOutcome_t *out = &g_missionState.result.objectives[i];

		if ( out->status != MISSION_OBJ_ACTIVE ) {
			continue;
		}

		if ( def->type == MISSION_OBJ_HACK_TERMINAL ) {
			if ( def->trigger_alert_on_start && !rt->alertOnStartFired ) {
				rt->alertOnStartFired = qtrue;
				G_Garrison_RaiseAlert( rt->origin );
			}
			G_Mission_MarkObjCompleted( i );
			if ( def->trigger_alert_on_complete ) {
				G_Garrison_RaiseAlert( rt->origin );
			}
			break;
		} else if ( def->type == MISSION_OBJ_CAPTURE_TARGET ) {
			if ( rt->vipState == VIP_HOSTILE || rt->vipState == VIP_NONE ) {
				rt->vipState = VIP_SUBDUED;
				out->progress = 0.5;
				g_missionState.hudDirty = 1;
				trap->Print( "=== [advance] Capture target subdued: %s ===\n", out->id );
				break;
			} else if ( rt->vipState == VIP_SUBDUED ) {
				if ( def->require_escort ) {
					rt->vipState = VIP_ESCORTING;
					out->progress = 0.8;
					g_missionState.hudDirty = 1;
					trap->Print( "=== [advance] Capture target secured for escort: %s ===\n", out->id );
					break;
				} else {
					rt->vipState = VIP_EXTRACTED;
					G_Mission_MarkObjCompleted( i );
					break;
				}
			}
		} else if ( def->type == MISSION_OBJ_DESTROY_TARGET ) {
			G_Mission_MarkObjCompleted( i );
			if ( def->trigger_alert_on_complete ) {
				G_Garrison_RaiseAlert( rt->origin );
			}
			if ( rt->entityNum >= 0 && g_entities[rt->entityNum].inuse ) {
				G_FreeEntity( &g_entities[rt->entityNum] );
				rt->entityNum = -1;
			}
			break;
		} else if ( def->type == MISSION_OBJ_EXTRACT_ZONE ) {
			G_Mission_CompleteExtraction( i );
			break;
		}
	}

	G_Mission_UpdateDependencies();
	G_Mission_CheckAllComplete();
	G_Mission_PublishHudState( qtrue );
}

void Svcmd_MissionComplete_f( void ) {
	int i;
	if ( !g_missionState.active ) {
		trap->Print( "No active mission manifest.\n" );
		return;
	}
	for ( i = 0; i < g_missionState.result.objective_count; ++i ) {
		G_Mission_MarkObjCompleted( i );
	}
	g_missionState.result.player_outcome.extracted = 1;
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
