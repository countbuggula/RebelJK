// g_garrison.c -- Data-driven garrison wave/reinforcement director & mission marker registry

#include "b_local.h"
#include "g_nav.h"
#include "g_mission.h"
#include "g_garrison.h"

extern gentity_t *NPC_Spawn_Do( gentity_t *ent );
extern void ChangeWeapon( gentity_t *ent, int newWeapon );

#define GARRISON_MAX_ANCHORS			128
#define GARRISON_ENTITY_HEADROOM		96
#define GARRISON_INITIAL_BATCH_SIZE		4
#define GARRISON_INITIAL_INTERVAL_MS	150
#define GARRISON_CORPSE_LIFETIME_MS		8000
#define GARRISON_CORPSE_PRESSURE_MS		1500
#define GARRISON_PRESSURE_FREE_SLOTS	160
#define GARRISON_MIN_REINFORCE_DIST_SQ	(384.0f * 384.0f)

/* =========================================================================
   Generic map marker registry (populated via SP_mission_marker)
   ========================================================================= */

static missionMarker_t	g_missionMarkers[MISSION_MAX_MARKERS];
static int				g_missionMarkerCount = 0;

void G_Mission_ClearMarkers( void ) {
	g_missionMarkerCount = 0;
	memset( g_missionMarkers, 0, sizeof( g_missionMarkers ) );
}

void SP_mission_marker( gentity_t *ent ) {
	char *val = NULL;
	missionMarker_t *m;

	if ( g_missionMarkerCount >= MISSION_MAX_MARKERS ) {
		trap->Print( S_COLOR_YELLOW "SP_mission_marker: marker limit (%d) reached, ignoring\n", MISSION_MAX_MARKERS );
		G_FreeEntity( ent );
		return;
	}

	m = &g_missionMarkers[g_missionMarkerCount++];
	memset( m, 0, sizeof( *m ) );

	G_SpawnString( "role", "", &val );
	Q_strncpyz( m->role, val ? val : "", sizeof( m->role ) );

	G_SpawnString( "tag", "", &val );
	Q_strncpyz( m->tag, val ? val : "", sizeof( m->tag ) );

	G_SpawnString( "sector", "", &val );
	Q_strncpyz( m->sector, val ? val : "", sizeof( m->sector ) );

	G_SpawnString( "patrol_group", "", &val );
	Q_strncpyz( m->patrol_group, val ? val : "", sizeof( m->patrol_group ) );

	G_SpawnInt( "patrol_order", "0", &m->patrol_order );

	VectorCopy( ent->s.origin, m->origin );
	VectorCopy( ent->s.angles, m->angles );

	/* Markers are data-only; free immediately so they consume zero GENTITY slots. */
	G_FreeEntity( ent );
}

int G_Mission_GetMarkerCount( void ) {
	return g_missionMarkerCount;
}

const missionMarker_t *G_Mission_GetMarker( int idx ) {
	if ( idx < 0 || idx >= g_missionMarkerCount ) {
		return NULL;
	}
	return &g_missionMarkers[idx];
}

/* =========================================================================
   Garrison wave & reinforcement director state
   ========================================================================= */

typedef struct garrisonAnchor_s {
	vec3_t	origin;
	vec3_t	angles;
	char	tag[MISSION_MAX_ID_LEN];
	char	patrol_group[MISSION_MAX_ID_LEN];
} garrisonAnchor_t;

typedef struct garrisonPoolEntry_s {
	char				unit_type_id[MISSION_MAX_ID_LEN];
	char				behavior[MISSION_MAX_ID_LEN];
	int					initial;
	int					remaining_pool;
	int					active_count;
	int					killed;
	int					incapacitated;
	missionUnitDef_t	def;
} garrisonPoolEntry_t;

typedef struct garrisonSlot_s {
	qboolean	inUse;
	qboolean	isDead;
	qboolean	isIncapacitated;
	qboolean	isSpecial;
	qboolean	pendingOverrides;
	int			poolIdx;
	int			specialDefIdx;
	int			deadTime;
	int			nextPatrolCheckTime;
	vec3_t		lastOrigin;
} garrisonSlot_t;

typedef struct garrisonState_s {
	qboolean				active;
	uint64_t				rngState;
	int						difficulty;
	int						maxConcurrent;
	int						reinforceIntervalMs;
	int						reinforceBatchSize;
	int						nextSpawnTime;
	int						nextAiTickTime;
	qboolean				initialWaveDone;
	qboolean				alertRaised;
	int						alertRaisedTime;
	int						initialTotal;
	int						spawnedTotal;
	int						killedTotal;
	int						incapacitatedTotal;
	int						poolCount;
	garrisonPoolEntry_t		pool[MISSION_MAX_TROOP_TYPES];
	int						spawnAnchorCount;
	garrisonAnchor_t		spawnAnchors[GARRISON_MAX_ANCHORS];
	int						patrolNodeCount;
	garrisonAnchor_t		patrolNodes[GARRISON_MAX_ANCHORS];
	garrisonSlot_t			slots[MAX_GENTITIES];
	int						unitDefCount;
	missionUnitDef_t		unitDefs[MISSION_MAX_UNIT_DEFS];
	int						specialDefCount;
	missionUnitDef_t		specialDefs[MISSION_MAX_OBJECTIVES];
} garrisonState_t;

static garrisonState_t g_garrison;

/* Deterministic xorshift64* PRNG seeded from manifest.seed */
static uint64_t G_Garrison_Rand( void ) {
	uint64_t x = g_garrison.rngState;
	if ( x == 0 ) {
		x = 0x9e3779b97f4a7c15ULL;
	}
	x ^= x >> 12;
	x ^= x << 25;
	x ^= x >> 27;
	g_garrison.rngState = x;
	return x * 2685821657736338717ULL;
}

static int G_Garrison_RandRange( int maxExclusive ) {
	if ( maxExclusive <= 1 ) {
		return 0;
	}
	return (int)( G_Garrison_Rand() % (uint64_t)maxExclusive );
}

static qboolean G_Garrison_SectorAllowed( const missionManifest_t *manifest, const char *sector ) {
	int i;
	if ( !sector || !sector[0] || !manifest || manifest->map.active_sector_count <= 0 ) {
		return qtrue;
	}
	for ( i = 0; i < manifest->map.active_sector_count; ++i ) {
		if ( !Q_stricmp( manifest->map.active_sectors[i], sector ) ) {
			return qtrue;
		}
	}
	return qfalse;
}

/* Strictly generic weapon ID -> engine weapon_t mapping */
int G_Garrison_MapWeaponName( const char *name ) {
	if ( !name || !name[0] ) return WP_NONE;
	if ( !Q_stricmp( name, "weapon_melee" ) )       return WP_MELEE;
	if ( !Q_stricmp( name, "weapon_blade" ) )       return WP_SABER;
	if ( !Q_stricmp( name, "weapon_sidearm" ) )     return WP_BRYAR_PISTOL;
	if ( !Q_stricmp( name, "weapon_carbine" ) )     return WP_BLASTER;
	if ( !Q_stricmp( name, "weapon_sniper" ) )      return WP_DISRUPTOR;
	if ( !Q_stricmp( name, "weapon_rifle_heavy" ) ) return WP_BOWCASTER;
	if ( !Q_stricmp( name, "weapon_repeater" ) )    return WP_REPEATER;
	if ( !Q_stricmp( name, "weapon_emp" ) )         return WP_DEMP2;
	if ( !Q_stricmp( name, "weapon_shotgun" ) )     return WP_FLECHETTE;
	if ( !Q_stricmp( name, "weapon_launcher" ) )    return WP_ROCKET_LAUNCHER;
	if ( !Q_stricmp( name, "weapon_detonator" ) )   return WP_THERMAL;
	if ( !Q_stricmp( name, "weapon_mine" ) )        return WP_TRIP_MINE;
	if ( !Q_stricmp( name, "weapon_satchel" ) )     return WP_DET_PACK;
	return WP_NONE;
}

static void G_Garrison_LoadUnitCatalog( void ) {
	char fileListBuf[4096];
	char jsonBuf[8192];
	char errBuf[MISSION_MAX_ERROR_LEN];
	char *entry;
	int fileCnt;
	int i;

	g_garrison.unitDefCount = 0;
	fileCnt = trap->FS_GetFileList( "data/units", ".json", fileListBuf, sizeof( fileListBuf ) );
	entry = fileListBuf;

	for ( i = 0; i < fileCnt && g_garrison.unitDefCount < MISSION_MAX_UNIT_DEFS; ++i ) {
		int nameLen = (int)strlen( entry );
		fileHandle_t f = 0;
		int len;

		if ( nameLen <= 0 ) {
			break;
		}

		len = trap->FS_Open( va( "data/units/%s", entry ), &f, FS_READ );
		if ( len > 0 && len < (int)sizeof( jsonBuf ) && f ) {
			trap->FS_Read( jsonBuf, len, f );
			jsonBuf[len] = '\0';
			trap->FS_Close( f );

			errBuf[0] = '\0';
			if ( G_Mission_ParseUnitDefJson( jsonBuf, &g_garrison.unitDefs[g_garrison.unitDefCount], errBuf, sizeof( errBuf ) ) ) {
				g_garrison.unitDefCount++;
			} else {
				trap->Print( S_COLOR_YELLOW "G_Garrison: skipping invalid unit file data/units/%s (%s)\n", entry, errBuf );
			}
		} else if ( f ) {
			trap->FS_Close( f );
		}

		entry += nameLen + 1;
	}

	trap->Print( "G_Garrison: loaded %d unit definition(s) from data/units/\n", g_garrison.unitDefCount );
}

static void G_Garrison_ResolveUnitDef( const char *unitTypeId, const char *behavior, missionUnitDef_t *outDef ) {
	int i;
	for ( i = 0; i < g_garrison.unitDefCount; ++i ) {
		if ( !Q_stricmp( g_garrison.unitDefs[i].unit_type_id, unitTypeId ) ) {
			*outDef = g_garrison.unitDefs[i];
			if ( behavior && behavior[0] ) {
				Q_strncpyz( outDef->default_behavior, behavior, sizeof( outDef->default_behavior ) );
			}
			return;
		}
	}

	/* Fallback when no data/units/<id>.json exists: treat unit_type_id as raw .npc template name. */
	memset( outDef, 0, sizeof( *outDef ) );
	outDef->schema_version = MISSION_SCHEMA_VERSION;
	Q_strncpyz( outDef->unit_type_id, unitTypeId, sizeof( outDef->unit_type_id ) );
	Q_strncpyz( outDef->npc_template, unitTypeId, sizeof( outDef->npc_template ) );
	Q_strncpyz( outDef->faction_role, "defender", sizeof( outDef->faction_role ) );
	Q_strncpyz( outDef->default_behavior, ( behavior && behavior[0] ) ? behavior : "patrol", sizeof( outDef->default_behavior ) );
	outDef->reinforceable = 1;
}

static void G_Garrison_CollectAnchors( const missionManifest_t *manifest ) {
	int i;

	g_garrison.spawnAnchorCount = 0;
	g_garrison.patrolNodeCount = 0;

	/* Prefer explicit mission_marker anchors from template maps */
	for ( i = 0; i < g_missionMarkerCount; ++i ) {
		const missionMarker_t *m = &g_missionMarkers[i];
		if ( !G_Garrison_SectorAllowed( manifest, m->sector ) ) {
			continue;
		}
		if ( !Q_stricmp( m->role, "garrison_spawn" ) && g_garrison.spawnAnchorCount < GARRISON_MAX_ANCHORS ) {
			garrisonAnchor_t *a = &g_garrison.spawnAnchors[g_garrison.spawnAnchorCount++];
			VectorCopy( m->origin, a->origin );
			VectorCopy( m->angles, a->angles );
			Q_strncpyz( a->tag, m->tag, sizeof( a->tag ) );
			Q_strncpyz( a->patrol_group, m->patrol_group, sizeof( a->patrol_group ) );
		} else if ( !Q_stricmp( m->role, "patrol_node" ) && g_garrison.patrolNodeCount < GARRISON_MAX_ANCHORS ) {
			garrisonAnchor_t *a = &g_garrison.patrolNodes[g_garrison.patrolNodeCount++];
			VectorCopy( m->origin, a->origin );
			VectorCopy( m->angles, a->angles );
			Q_strncpyz( a->tag, m->tag, sizeof( a->tag ) );
			Q_strncpyz( a->patrol_group, m->patrol_group, sizeof( a->patrol_group ) );
		}
	}

	/* Stock-map fallback: reuse info_player_* spawn points (networked or logical) on unmodified maps */
	if ( g_garrison.spawnAnchorCount == 0 ) {
		int pass;
		for ( pass = 0; pass < 2 && g_garrison.spawnAnchorCount < GARRISON_MAX_ANCHORS; ++pass ) {
			int start = ( pass == 0 ) ? MAX_CLIENTS : MAX_GENTITIES;
			int end = ( pass == 0 ) ? level.num_entities : ( MAX_GENTITIES + level.num_logicalents );
			for ( i = start; i < end && g_garrison.spawnAnchorCount < GARRISON_MAX_ANCHORS; ++i ) {
				gentity_t *ent = &g_entities[i];
				if ( !ent->inuse || !ent->classname ) {
					continue;
				}
				if ( !Q_stricmp( ent->classname, "info_player_deathmatch" ) ||
					!Q_stricmp( ent->classname, "info_player_start" ) ||
					!Q_stricmp( ent->classname, "info_player_duel" ) ||
					!Q_stricmp( ent->classname, "info_player_duel1" ) ||
					!Q_stricmp( ent->classname, "info_player_duel2" ) ) {
					garrisonAnchor_t *a = &g_garrison.spawnAnchors[g_garrison.spawnAnchorCount++];
					VectorCopy( ent->s.origin, a->origin );
					a->origin[2] += 16.0f;
					VectorCopy( ent->s.angles, a->angles );
					Q_strncpyz( a->tag, ent->classname, sizeof( a->tag ) );
				}
			}
		}
	}

	if ( g_garrison.patrolNodeCount == 0 && g_garrison.spawnAnchorCount > 0 ) {
		for ( i = 0; i < g_garrison.spawnAnchorCount && g_garrison.patrolNodeCount < GARRISON_MAX_ANCHORS; ++i ) {
			g_garrison.patrolNodes[g_garrison.patrolNodeCount++] = g_garrison.spawnAnchors[i];
		}
	}
}

static int G_Garrison_CountFreeNetEntities( void ) {
	int freeSlots = ENTITYNUM_MAX_NORMAL - level.num_entities;
	int i;
	for ( i = MAX_CLIENTS; i < level.num_entities; ++i ) {
		if ( !g_entities[i].inuse ) {
			freeSlots++;
		}
	}
	return freeSlots;
}

static int G_Garrison_CountActiveAlive( void ) {
	int i, total = 0;
	for ( i = 0; i < g_garrison.poolCount; ++i ) {
		total += g_garrison.pool[i].active_count;
	}
	return total;
}

static int G_Garrison_CountRemainingPool( void ) {
	int i, total = 0;
	for ( i = 0; i < g_garrison.poolCount; ++i ) {
		total += g_garrison.pool[i].remaining_pool;
	}
	return total;
}

static void G_Garrison_CleanupCorpses( qboolean underPressure ) {
	int i;
	int lifetime = underPressure ? GARRISON_CORPSE_PRESSURE_MS : GARRISON_CORPSE_LIFETIME_MS;

	for ( i = MAX_CLIENTS; i < MAX_GENTITIES; ++i ) {
		garrisonSlot_t *slot = &g_garrison.slots[i];
		gentity_t *ent;

		if ( !slot->inUse ) {
			continue;
		}

		ent = &g_entities[i];
		if ( !ent->inuse ) {
			/* Reconcile externally freed NPCs so pool accounting never drifts */
			if ( !slot->isSpecial && !slot->isDead && slot->poolIdx >= 0 && slot->poolIdx < g_garrison.poolCount ) {
				garrisonPoolEntry_t *p = &g_garrison.pool[slot->poolIdx];
				if ( p->active_count > 0 ) {
					p->active_count--;
				}
				if ( !slot->isIncapacitated ) {
					p->killed++;
					g_garrison.killedTotal++;
				}
			}
			memset( slot, 0, sizeof( *slot ) );
			continue;
		}

		if ( slot->isDead && ( level.time - slot->deadTime ) >= lifetime ) {
			G_FreeEntity( ent );
			memset( slot, 0, sizeof( *slot ) );
		}
	}
}

static qboolean G_Garrison_IsAnchorClear( const vec3_t origin ) {
	vec3_t mins, maxs;
	int touch[8];
	int num, i;

	VectorSet( mins, origin[0] - 20.0f, origin[1] - 20.0f, origin[2] - 24.0f );
	VectorSet( maxs, origin[0] + 20.0f, origin[1] + 20.0f, origin[2] + 36.0f );
	num = trap->EntitiesInBox( mins, maxs, touch, 8 );
	for ( i = 0; i < num; ++i ) {
		gentity_t *t = &g_entities[touch[i]];
		if ( t->inuse && t->client && t->health > 0 ) {
			return qfalse;
		}
	}
	return qtrue;
}

static qboolean G_Garrison_PickSpawnAnchor( qboolean preferOutOfLOS, vec3_t outOrigin, vec3_t outAngles ) {
	gentity_t *player = &g_entities[0];
	qboolean hasPlayer = ( player->inuse && player->client && player->health > 0 );
	int startIdx;
	int attempt;
	int bestIdx = -1;
	float bestScore = -1.0f;

	if ( g_garrison.spawnAnchorCount <= 0 ) {
		return qfalse;
	}

	startIdx = G_Garrison_RandRange( g_garrison.spawnAnchorCount );
	for ( attempt = 0; attempt < g_garrison.spawnAnchorCount; ++attempt ) {
		int idx = ( startIdx + attempt ) % g_garrison.spawnAnchorCount;
		const garrisonAnchor_t *a = &g_garrison.spawnAnchors[idx];
		qboolean clear = G_Garrison_IsAnchorClear( a->origin );
		float score = 100.0f;

		if ( !clear ) {
			score -= 50.0f;
		}
		if ( hasPlayer ) {
			float distSq = DistanceSquared( player->r.currentOrigin, a->origin );
			if ( preferOutOfLOS ) {
				if ( !trap->InPVS( player->r.currentOrigin, a->origin ) ) {
					score += 40.0f;
				}
				if ( distSq >= GARRISON_MIN_REINFORCE_DIST_SQ ) {
					score += 20.0f;
				}
			}
			/* Small bias away from directly on top of the player */
			if ( distSq < 128.0f * 128.0f ) {
				score -= 80.0f;
			}
		}

		if ( score > bestScore ) {
			bestScore = score;
			bestIdx = idx;
			if ( clear && ( !preferOutOfLOS || score >= 150.0f ) ) {
				break;
			}
		}
	}

	if ( bestIdx < 0 ) {
		return qfalse;
	}

	VectorCopy( g_garrison.spawnAnchors[bestIdx].origin, outOrigin );
	VectorCopy( g_garrison.spawnAnchors[bestIdx].angles, outAngles );

	if ( !G_Garrison_IsAnchorClear( outOrigin ) ) {
		/* Slight seeded offset if every anchor is currently occupied */
		outOrigin[0] += (float)( G_Garrison_RandRange( 65 ) - 32 );
		outOrigin[1] += (float)( G_Garrison_RandRange( 65 ) - 32 );
	}
	return qtrue;
}

static int G_Garrison_PickPoolIndex( void ) {
	int candidates[MISSION_MAX_TROOP_TYPES];
	int numCand = 0;
	int i;

	for ( i = 0; i < g_garrison.poolCount; ++i ) {
		if ( g_garrison.pool[i].remaining_pool > 0 ) {
			if ( g_garrison.initialWaveDone && !g_garrison.pool[i].def.reinforceable ) {
				continue;
			}
			candidates[numCand++] = i;
		}
	}

	if ( numCand == 0 ) {
		return -1;
	}
	return candidates[G_Garrison_RandRange( numCand )];
}

static qboolean G_Garrison_SpawnUnit( int poolIdx, qboolean isReinforcement ) {
	garrisonPoolEntry_t *entry;
	gentity_t *spawner;
	gentity_t *npc;
	vec3_t origin, angles;
	int freeSlots;

	if ( poolIdx < 0 || poolIdx >= g_garrison.poolCount ) {
		return qfalse;
	}
	entry = &g_garrison.pool[poolIdx];
	if ( entry->remaining_pool <= 0 ) {
		return qfalse;
	}

	freeSlots = G_Garrison_CountFreeNetEntities();
	if ( freeSlots < GARRISON_PRESSURE_FREE_SLOTS ) {
		G_Garrison_CleanupCorpses( qtrue );
		freeSlots = G_Garrison_CountFreeNetEntities();
	}
	if ( freeSlots < GARRISON_ENTITY_HEADROOM ) {
		trap->Print( S_COLOR_YELLOW "G_Garrison: deferring spawn (free networked entity slots=%d < %d)\n",
			freeSlots, GARRISON_ENTITY_HEADROOM );
		return qfalse;
	}

	if ( !G_Garrison_PickSpawnAnchor( isReinforcement, origin, angles ) ) {
		return qfalse;
	}

	spawner = G_SpawnLogical();
	if ( !spawner ) {
		trap->Print( S_COLOR_RED "G_Garrison: G_SpawnLogical failed for spawner\n" );
		return qfalse;
	}

	spawner->classname = "NPC_spawner";
	spawner->count = 1;
	spawner->NPC_type = G_NewString( entry->def.npc_template );
	VectorCopy( origin, spawner->s.origin );
	VectorCopy( origin, spawner->r.currentOrigin );
	VectorCopy( angles, spawner->s.angles );

	npc = NPC_Spawn_Do( spawner );
	if ( spawner->inuse ) {
		G_FreeEntity( spawner );
	}

	if ( !npc || npc->s.number < MAX_CLIENTS || npc->s.number >= MAX_GENTITIES ) {
		trap->Print( S_COLOR_YELLOW "G_Garrison: NPC_Spawn_Do failed for unit_type '%s' (template '%s')\n",
			entry->unit_type_id, entry->def.npc_template );
		return qfalse;
	}

	memset( &g_garrison.slots[npc->s.number], 0, sizeof( g_garrison.slots[npc->s.number] ) );
	g_garrison.slots[npc->s.number].inUse = qtrue;
	g_garrison.slots[npc->s.number].poolIdx = poolIdx;
	g_garrison.slots[npc->s.number].pendingOverrides = qtrue;

	entry->remaining_pool--;
	entry->active_count++;
	g_garrison.spawnedTotal++;
	return qtrue;
}

static void G_Garrison_AssignPatrolNode( gentity_t *ent ) {
	int count = g_garrison.patrolNodeCount;
	int startIdx, i;
	int chosen = -1;

	if ( !ent || !ent->NPC || count <= 0 ) {
		return;
	}

	startIdx = G_Garrison_RandRange( count );
	for ( i = 0; i < count; ++i ) {
		int idx = ( startIdx + i ) % count;
		if ( DistanceSquared( ent->r.currentOrigin, g_garrison.patrolNodes[idx].origin ) >= 192.0f * 192.0f ) {
			chosen = idx;
			break;
		}
	}
	if ( chosen < 0 ) {
		chosen = startIdx;
	}

	{
		int wp = trap->Nav_GetNearestNode( (sharedEntity_t *)ent, WAYPOINT_NONE, NF_CLEAR_PATH, WAYPOINT_NONE );
		if ( wp != WAYPOINT_NONE ) {
			ent->waypoint = ent->NPC->homeWp = wp;
		}
	}
	NPC_SetMoveGoal( ent, g_garrison.patrolNodes[chosen].origin, 48, qtrue, -1, NULL );
}

static void G_Garrison_ApplyBehavior( gentity_t *ent, const char *behavior ) {
	gentity_t *player = &g_entities[0];
	qboolean hasLivePlayer = ( player->inuse && player->client && player->health > 0 );

	if ( !ent->NPC ) {
		return;
	}

	ent->NPC->scriptFlags |= ( SCF_CHASE_ENEMIES | SCF_LOOK_FOR_ENEMIES );
	ent->NPC->scriptFlags &= ~SCF_IGNORE_ALERTS;

	if ( g_garrison.alertRaised && ent->client->playerTeam == NPCTEAM_ENEMY ) {
		ent->NPC->behaviorState = ent->NPC->defaultBehavior = BS_HUNT_AND_KILL;
		if ( hasLivePlayer ) {
			G_SetEnemy( ent, player );
			ent->NPC->enemyLastSeenTime = level.time;
			VectorCopy( player->r.currentOrigin, ent->NPC->enemyLastSeenLocation );
			NPC_SetMoveGoal( ent, player->r.currentOrigin, 96, qtrue, -1, NULL );
		}
		return;
	}

	if ( !behavior || !behavior[0] || !Q_stricmp( behavior, "patrol" ) ) {
		ent->NPC->behaviorState = ent->NPC->defaultBehavior = BS_PATROL;
		G_Garrison_AssignPatrolNode( ent );
	} else if ( !Q_stricmp( behavior, "hunt" ) ) {
		ent->NPC->behaviorState = ent->NPC->defaultBehavior = BS_HUNT_AND_KILL;
		if ( hasLivePlayer ) {
			G_SetEnemy( ent, player );
			ent->NPC->enemyLastSeenTime = level.time;
			VectorCopy( player->r.currentOrigin, ent->NPC->enemyLastSeenLocation );
			NPC_SetMoveGoal( ent, player->r.currentOrigin, 96, qtrue, -1, NULL );
		}
	} else if ( !Q_stricmp( behavior, "stand" ) ) {
		ent->NPC->behaviorState = ent->NPC->defaultBehavior = BS_STAND_AND_SHOOT;
	} else {
		/* guard / guard_objective */
		ent->NPC->behaviorState = ent->NPC->defaultBehavior = BS_DEFAULT;
		G_Garrison_AssignPatrolNode( ent );
	}
}

void G_Garrison_OnNPCSpawned( gentity_t *ent ) {
	garrisonSlot_t *slot;
	garrisonPoolEntry_t *entry;
	const missionUnitDef_t *def;
	int i;

	if ( !g_garrison.active || !ent || !ent->NPC || !ent->client ) {
		return;
	}
	if ( ent->s.number < MAX_CLIENTS || ent->s.number >= MAX_GENTITIES ) {
		return;
	}

	slot = &g_garrison.slots[ent->s.number];
	if ( !slot->inUse || !slot->pendingOverrides ) {
		return;
	}
	slot->pendingOverrides = qfalse;

	if ( slot->isSpecial ) {
		if ( slot->specialDefIdx < 0 || slot->specialDefIdx >= g_garrison.specialDefCount ) {
			return;
		}
		entry = NULL;
		def = &g_garrison.specialDefs[slot->specialDefIdx];
	} else {
		if ( slot->poolIdx < 0 || slot->poolIdx >= g_garrison.poolCount ) {
			return;
		}
		entry = &g_garrison.pool[slot->poolIdx];
		def = &entry->def;
	}

	/* Team assignment strictly from generic faction_role */
	if ( !Q_stricmp( def->faction_role, "attacker" ) ) {
		ent->client->playerTeam = ent->s.teamowner = NPCTEAM_PLAYER;
		ent->client->enemyTeam = NPCTEAM_ENEMY;
	} else if ( !Q_stricmp( def->faction_role, "neutral" ) ) {
		ent->client->playerTeam = ent->s.teamowner = NPCTEAM_NEUTRAL;
		ent->client->enemyTeam = NPCTEAM_FREE;
	} else {
		ent->client->playerTeam = ent->s.teamowner = NPCTEAM_ENEMY;
		ent->client->enemyTeam = NPCTEAM_PLAYER;
	}
	ent->client->ps.persistant[PERS_TEAM] = ent->client->playerTeam;

	/* Apply external unit stat overrides */
	if ( def->health > 0 ) {
		ent->health = ent->client->pers.maxHealth =
			ent->client->ps.stats[STAT_MAX_HEALTH] =
			ent->client->ps.stats[STAT_HEALTH] = def->health;
	}
	if ( def->armor > 0 ) {
		ent->client->ps.stats[STAT_ARMOR] = def->armor;
	}
	if ( def->aim > 0 )        ent->NPC->stats.aim = def->aim;
	if ( def->reactions > 0 )  ent->NPC->stats.reactions = def->reactions;
	if ( def->visrange > 0 )   ent->NPC->stats.visrange = def->visrange;
	if ( def->earshot > 0 )    ent->NPC->stats.earshot = def->earshot;
	if ( def->aggression > 0 ) ent->NPC->stats.aggression = def->aggression;

	/* Apply generic weapon overrides if supplied */
	if ( def->weapon_count > 0 ) {
		int firstWeap = WP_NONE;
		int weapBits = 0;
		for ( i = 0; i < def->weapon_count; ++i ) {
			int w = G_Garrison_MapWeaponName( def->weapons[i] );
			if ( w > WP_NONE && w < WP_NUM_WEAPONS ) {
				weapBits |= ( 1 << w );
				ent->client->ps.ammo[weaponData[w].ammoIndex] = 200;
				if ( firstWeap == WP_NONE ) {
					firstWeap = w;
				}
			}
		}
		if ( firstWeap != WP_NONE ) {
			ent->client->ps.stats[STAT_WEAPONS] = weapBits;
			ent->client->ps.weapon = firstWeap;
			ent->NPC->currentAmmo = ent->client->ps.ammo[weaponData[firstWeap].ammoIndex];
			ChangeWeapon( ent, firstWeap );
		}
	}

	G_Garrison_ApplyBehavior( ent, entry ? entry->behavior : def->default_behavior );
}

void G_Garrison_OnNPCDamaged( gentity_t *self, gentity_t *attacker ) {
	if ( !g_garrison.active || !self || self->s.eType != ET_NPC || self->health <= 0 || !self->NPC || !self->client ) {
		return;
	}
	if ( self->client->playerTeam != NPCTEAM_ENEMY ) {
		return;
	}
	if ( !attacker || attacker->s.number >= MAX_CLIENTS || !attacker->client || attacker->health <= 0 ) {
		return;
	}

	G_SetEnemy( self, attacker );
	self->NPC->behaviorState = self->NPC->defaultBehavior = BS_HUNT_AND_KILL;
	self->NPC->enemyLastSeenTime = level.time;
	VectorCopy( attacker->r.currentOrigin, self->NPC->enemyLastSeenLocation );
	G_Garrison_RaiseAlert( attacker->r.currentOrigin );
}

void G_Garrison_OnNPCKilled( gentity_t *self, gentity_t *attacker ) {
	garrisonSlot_t *slot;
	garrisonPoolEntry_t *entry;

	if ( !g_garrison.active || !self || self->s.eType != ET_NPC ) {
		return;
	}
	if ( self->s.number < MAX_CLIENTS || self->s.number >= MAX_GENTITIES ) {
		return;
	}

	slot = &g_garrison.slots[self->s.number];
	if ( !slot->inUse || slot->isDead ) {
		return;
	}

	slot->isDead = qtrue;
	slot->deadTime = level.time;

	if ( !slot->isSpecial && slot->poolIdx >= 0 && slot->poolIdx < g_garrison.poolCount ) {
		entry = &g_garrison.pool[slot->poolIdx];
		if ( entry->active_count > 0 ) {
			entry->active_count--;
		}
		if ( !slot->isIncapacitated ) {
			entry->killed++;
			g_garrison.killedTotal++;
		}
	}

	if ( !g_garrison.alertRaised && ( !attacker || attacker->s.number < MAX_CLIENTS ) ) {
		G_Garrison_RaiseAlert( self->r.currentOrigin );
	}
}

void G_Garrison_RaiseAlert( const vec3_t alertOrigin ) {
	int i;
	gentity_t *player = &g_entities[0];
	qboolean hasLivePlayer = ( player->inuse && player->client && player->health > 0 );

	if ( !g_garrison.active ) {
		return;
	}

	if ( !g_garrison.alertRaised ) {
		g_garrison.alertRaised = qtrue;
		g_garrison.alertRaisedTime = level.time;
		G_Mission_OnAlertRaised();
		trap->Print( "G_Garrison: facility alert raised!\n" );
	}

	for ( i = MAX_CLIENTS; i < MAX_GENTITIES; ++i ) {
		garrisonSlot_t *slot = &g_garrison.slots[i];
		gentity_t *ent = &g_entities[i];
		vec3_t targetPos;
		if ( !slot->inUse || slot->isDead || slot->isSpecial || !ent->inuse || !ent->NPC || !ent->client ) {
			continue;
		}
		if ( ent->client->playerTeam != NPCTEAM_ENEMY ) {
			continue;
		}
		ent->NPC->scriptFlags |= ( SCF_CHASE_ENEMIES | SCF_LOOK_FOR_ENEMIES );
		ent->NPC->scriptFlags &= ~SCF_IGNORE_ALERTS;
		ent->NPC->behaviorState = ent->NPC->defaultBehavior = BS_HUNT_AND_KILL;
		if ( hasLivePlayer ) {
			G_SetEnemy( ent, player );
			ent->NPC->enemyLastSeenTime = level.time;
			VectorCopy( player->r.currentOrigin, ent->NPC->enemyLastSeenLocation );
			VectorCopy( player->r.currentOrigin, targetPos );
			NPC_SetMoveGoal( ent, targetPos, 96, qtrue, -1, NULL );
		} else if ( alertOrigin ) {
			VectorCopy( alertOrigin, targetPos );
			NPC_SetMoveGoal( ent, targetPos, 96, qtrue, -1, NULL );
		}
	}
}

static void G_Garrison_UpdateAI( void ) {
	gentity_t *player = &g_entities[0];
	qboolean hasLivePlayer = ( player->inuse && player->client && player->health > 0 &&
		player->client->sess.sessionTeam != TEAM_SPECTATOR && !( player->flags & FL_NOTARGET ) );
	int i;

	if ( level.time < g_garrison.nextAiTickTime ) {
		return;
	}
	g_garrison.nextAiTickTime = level.time + 400;

	for ( i = MAX_CLIENTS; i < MAX_GENTITIES; ++i ) {
		garrisonSlot_t *slot = &g_garrison.slots[i];
		gentity_t *ent = &g_entities[i];

		if ( !slot->inUse || slot->isDead || slot->isSpecial || !ent->inuse || !ent->NPC || !ent->client || ent->health <= 0 ) {
			continue;
		}
		if ( ent->client->playerTeam != NPCTEAM_ENEMY ) {
			continue;
		}

		/* 1. Proactive detection against live player */
		if ( hasLivePlayer && !ent->enemy ) {
			float distSq = DistanceSquared( ent->r.currentOrigin, player->r.currentOrigin );
			float visRange = ( ent->NPC->stats.visrange > 256 ) ? (float)ent->NPC->stats.visrange : 1024.0f;
			if ( distSq <= visRange * visRange &&
				trap->InPVS( ent->r.currentOrigin, player->r.currentOrigin ) &&
				G_ClearLOS4( ent, player ) ) {
				qboolean closeNotice = ( distSq <= 280.0f * 280.0f );
				qboolean noisyNotice = ( distSq <= 512.0f * 512.0f &&
					( VectorLengthSquared( player->client->ps.velocity ) > 100.0f * 100.0f ||
					( player->client->pers.cmd.buttons & ( BUTTON_ATTACK | BUTTON_ALT_ATTACK ) ) ) );
				qboolean fovNotice = InFOV( player, ent, 100, 75 );
				if ( closeNotice || noisyNotice || fovNotice ) {
					G_SetEnemy( ent, player );
					ent->NPC->behaviorState = ent->NPC->defaultBehavior = BS_HUNT_AND_KILL;
					ent->NPC->enemyLastSeenTime = level.time;
					VectorCopy( player->r.currentOrigin, ent->NPC->enemyLastSeenLocation );
					TIMER_Set( ent, "attackDelay", Q_irand( 200, 600 ) );
				}
			}
		}

		/* 2. Squad alert propagation */
		if ( hasLivePlayer && ent->enemy == player && !g_garrison.alertRaised ) {
			G_Garrison_RaiseAlert( player->r.currentOrigin );
		}

		/* 3. Alerted pursuit */
		if ( hasLivePlayer && g_garrison.alertRaised ) {
			if ( !ent->enemy ) {
				G_SetEnemy( ent, player );
			}
			ent->NPC->behaviorState = BS_HUNT_AND_KILL;
			if ( !ent->NPC->goalEntity ||
				( ent->NPC->goalEntity == ent->NPC->tempGoal &&
				DistanceSquared( ent->NPC->tempGoal->r.currentOrigin, player->r.currentOrigin ) > 160.0f * 160.0f ) ) {
				NPC_SetMoveGoal( ent, player->r.currentOrigin, 96, qtrue, -1, NULL );
			}
		} else if ( !g_garrison.alertRaised && !ent->enemy ) {
			/* 4. Continuous patrol cycling */
			if ( !ent->NPC->goalEntity ) {
				G_Garrison_AssignPatrolNode( ent );
				VectorCopy( ent->r.currentOrigin, slot->lastOrigin );
				slot->nextPatrolCheckTime = level.time + 4000;
			} else if ( level.time >= slot->nextPatrolCheckTime ) {
				if ( DistanceSquared( ent->r.currentOrigin, slot->lastOrigin ) < 24.0f * 24.0f ) {
					G_Garrison_AssignPatrolNode( ent );
				}
				VectorCopy( ent->r.currentOrigin, slot->lastOrigin );
				slot->nextPatrolCheckTime = level.time + 4000;
			}
		}
	}
}

qboolean G_Garrison_IsAlertRaised( void ) {
	return g_garrison.alertRaised;
}

void G_Garrison_Init( const missionManifest_t *manifest ) {
	int i;

	memset( &g_garrison, 0, sizeof( g_garrison ) );
	if ( !manifest ) {
		return;
	}

	g_garrison.active = qtrue;
	g_garrison.rngState = (uint64_t)( manifest->seed ? manifest->seed : 1337 );
	g_garrison.difficulty = manifest->garrison.difficulty;
	g_garrison.maxConcurrent = manifest->garrison.max_concurrent_npcs;
	if ( g_garrison.maxConcurrent < 1 ) g_garrison.maxConcurrent = 1;
	if ( g_garrison.maxConcurrent > 48 ) g_garrison.maxConcurrent = 48;

	g_garrison.reinforceIntervalMs = (int)( manifest->garrison.reinforcement_interval_sec * 1000.0 );
	if ( g_garrison.reinforceIntervalMs < 500 ) g_garrison.reinforceIntervalMs = 500;

	g_garrison.reinforceBatchSize = manifest->garrison.reinforcement_batch_size;
	if ( g_garrison.reinforceBatchSize < 1 ) g_garrison.reinforceBatchSize = 1;
	if ( g_garrison.reinforceBatchSize > 16 ) g_garrison.reinforceBatchSize = 16;

	if ( !Q_stricmp( manifest->garrison.initial_alert_state, "alert" ) ||
		!Q_stricmp( manifest->garrison.initial_alert_state, "combat" ) ) {
		g_garrison.alertRaised = qtrue;
		g_garrison.alertRaisedTime = level.time;
		G_Mission_OnAlertRaised();
	}

	G_Garrison_LoadUnitCatalog();
	G_Garrison_CollectAnchors( manifest );

	g_garrison.poolCount = manifest->garrison.troop_pool_count;
	for ( i = 0; i < g_garrison.poolCount; ++i ) {
		const missionTroopPoolEntry_t *src = &manifest->garrison.troop_pool[i];
		garrisonPoolEntry_t *dst = &g_garrison.pool[i];
		Q_strncpyz( dst->unit_type_id, src->unit_type_id, sizeof( dst->unit_type_id ) );
		Q_strncpyz( dst->behavior, src->behavior, sizeof( dst->behavior ) );
		dst->initial = src->count;
		dst->remaining_pool = src->count;
		dst->active_count = 0;
		dst->killed = 0;
		dst->incapacitated = 0;
		G_Garrison_ResolveUnitDef( src->unit_type_id, src->behavior, &dst->def );
		g_garrison.initialTotal += src->count;
	}

	g_garrison.nextSpawnTime = level.time + 500;

	trap->Print( "G_Garrison: initialized pool=%d (max_concurrent=%d, reinforce=%dms batch=%d, anchors=%d, patrol_nodes=%d)\n",
		g_garrison.initialTotal,
		g_garrison.maxConcurrent,
		g_garrison.reinforceIntervalMs,
		g_garrison.reinforceBatchSize,
		g_garrison.spawnAnchorCount,
		g_garrison.patrolNodeCount );
}

void G_Garrison_RunFrame( void ) {
	int activeAlive;
	int remainingPool;
	int freeSlots;
	int batch;
	int spawned = 0;
	int i;

	if ( !g_garrison.active ) {
		return;
	}

	freeSlots = G_Garrison_CountFreeNetEntities();
	G_Garrison_CleanupCorpses( ( freeSlots < GARRISON_PRESSURE_FREE_SLOTS ) ? qtrue : qfalse );
	G_Garrison_UpdateAI();

	activeAlive = G_Garrison_CountActiveAlive();
	remainingPool = G_Garrison_CountRemainingPool();

	if ( remainingPool <= 0 || activeAlive >= g_garrison.maxConcurrent ) {
		if ( !g_garrison.initialWaveDone && activeAlive >= g_garrison.maxConcurrent ) {
			g_garrison.initialWaveDone = qtrue;
			g_garrison.nextSpawnTime = level.time + g_garrison.reinforceIntervalMs;
		}
		return;
	}

	if ( level.time < g_garrison.nextSpawnTime ) {
		return;
	}

	batch = g_garrison.initialWaveDone ? g_garrison.reinforceBatchSize : GARRISON_INITIAL_BATCH_SIZE;
	for ( i = 0; i < batch && ( activeAlive + spawned ) < g_garrison.maxConcurrent; ++i ) {
		int poolIdx = G_Garrison_PickPoolIndex();
		if ( poolIdx < 0 ) {
			break;
		}
		if ( G_Garrison_SpawnUnit( poolIdx, g_garrison.initialWaveDone ) ) {
			spawned++;
		} else {
			break;
		}
	}

	if ( !g_garrison.initialWaveDone ) {
		activeAlive = G_Garrison_CountActiveAlive();
		remainingPool = G_Garrison_CountRemainingPool();
		if ( activeAlive >= g_garrison.maxConcurrent || remainingPool <= 0 ) {
			g_garrison.initialWaveDone = qtrue;
			g_garrison.nextSpawnTime = level.time + g_garrison.reinforceIntervalMs;
		} else {
			g_garrison.nextSpawnTime = level.time + GARRISON_INITIAL_INTERVAL_MS;
		}
	} else {
		g_garrison.nextSpawnTime = level.time + g_garrison.reinforceIntervalMs;
	}
}

void G_Garrison_FillOutcome( missionGarrisonOutcome_t *out ) {
	int i;
	if ( !out || !g_garrison.active ) {
		return;
	}

	/* Ensure counters are up to date before serializing */
	G_Garrison_CleanupCorpses( qfalse );

	out->initial_total = g_garrison.initialTotal;
	out->spawned_total = g_garrison.spawnedTotal;
	out->killed_total = g_garrison.killedTotal;
	out->incapacitated_total = g_garrison.incapacitatedTotal;
	out->remaining_active = G_Garrison_CountActiveAlive();
	out->remaining_pool = G_Garrison_CountRemainingPool();
	out->unit_type_count = g_garrison.poolCount;

	for ( i = 0; i < g_garrison.poolCount; ++i ) {
		const garrisonPoolEntry_t *p = &g_garrison.pool[i];
		missionUnitOutcome_t *dst = &out->by_unit_type[i];
		Q_strncpyz( dst->unit_type_id, p->unit_type_id, sizeof( dst->unit_type_id ) );
		dst->initial = p->initial;
		dst->killed = p->killed;
		dst->incapacitated = p->incapacitated;
		dst->remaining = p->active_count + p->remaining_pool;
	}
}

void Svcmd_GarrisonStatus_f( void ) {
	int i;
	if ( !g_garrison.active ) {
		trap->Print( "G_Garrison: inactive\n" );
		return;
	}

	trap->Print( "G_Garrison: total=%d spawned=%d active=%d pool=%d killed=%d incap=%d alert=%d free_ents=%d\n",
		g_garrison.initialTotal,
		g_garrison.spawnedTotal,
		G_Garrison_CountActiveAlive(),
		G_Garrison_CountRemainingPool(),
		g_garrison.killedTotal,
		g_garrison.incapacitatedTotal,
		g_garrison.alertRaised ? 1 : 0,
		G_Garrison_CountFreeNetEntities() );

	for ( i = 0; i < g_garrison.poolCount; ++i ) {
		const garrisonPoolEntry_t *p = &g_garrison.pool[i];
		trap->Print( "  [%s] init=%d active=%d pool=%d killed=%d incap=%d\n",
			p->unit_type_id, p->initial, p->active_count, p->remaining_pool, p->killed, p->incapacitated );
	}
}

void Svcmd_GarrisonAlert_f( void ) {
	if ( !g_garrison.active ) {
		trap->Print( "G_Garrison: inactive\n" );
		return;
	}
	G_Garrison_RaiseAlert( g_entities[0].inuse ? g_entities[0].r.currentOrigin : vec3_origin );
}

void Svcmd_GarrisonKillWave_f( void ) {
	int i, killed = 0;
	if ( !g_garrison.active ) {
		trap->Print( "G_Garrison: inactive\n" );
		return;
	}

	for ( i = MAX_CLIENTS; i < MAX_GENTITIES; ++i ) {
		garrisonSlot_t *slot = &g_garrison.slots[i];
		gentity_t *ent = &g_entities[i];
		if ( !slot->inUse || slot->isDead || slot->isSpecial || !ent->inuse || ent->s.eType != ET_NPC ) {
			continue;
		}
		if ( ent->health > 0 ) {
			G_Damage( ent, &g_entities[0], &g_entities[0], NULL, ent->r.currentOrigin, 10000, DAMAGE_NO_PROTECTION, MOD_UNKNOWN );
			killed++;
		}
	}

	trap->Print( "G_Garrison: killed %d active garrison NPC(s)\n", killed );
}

gentity_t *G_Garrison_SpawnSpecialUnit( const char *unitTypeId, const vec3_t origin, const vec3_t angles ) {
	gentity_t *spawner;
	gentity_t *npc;
	missionUnitDef_t *def;
	int defIdx;

	if ( !g_garrison.active || !unitTypeId || !unitTypeId[0] ) {
		return NULL;
	}
	if ( g_garrison.specialDefCount >= MISSION_MAX_OBJECTIVES ) {
		return NULL;
	}
	if ( G_Garrison_CountFreeNetEntities() < GARRISON_ENTITY_HEADROOM ) {
		trap->Print( S_COLOR_RED "G_Garrison_SpawnSpecialUnit: insufficient entity headroom for '%s'\n", unitTypeId );
		return NULL;
	}

	defIdx = g_garrison.specialDefCount++;
	def = &g_garrison.specialDefs[defIdx];
	G_Garrison_ResolveUnitDef( unitTypeId, "guard_objective", def );

	spawner = G_SpawnLogical();
	if ( !spawner ) {
		return NULL;
	}

	spawner->classname = "NPC_spawner";
	spawner->count = 1;
	spawner->NPC_type = G_NewString( def->npc_template );
	VectorCopy( origin, spawner->s.origin );
	VectorCopy( origin, spawner->r.currentOrigin );
	VectorCopy( angles, spawner->s.angles );

	npc = NPC_Spawn_Do( spawner );
	if ( spawner->inuse ) {
		G_FreeEntity( spawner );
	}
	if ( !npc || npc->s.number < MAX_CLIENTS || npc->s.number >= MAX_GENTITIES ) {
		trap->Print( S_COLOR_YELLOW "G_Garrison_SpawnSpecialUnit: failed for '%s' (template '%s')\n",
			unitTypeId, def->npc_template );
		return NULL;
	}

	memset( &g_garrison.slots[npc->s.number], 0, sizeof( g_garrison.slots[npc->s.number] ) );
	g_garrison.slots[npc->s.number].inUse = qtrue;
	g_garrison.slots[npc->s.number].isSpecial = qtrue;
	g_garrison.slots[npc->s.number].poolIdx = -1;
	g_garrison.slots[npc->s.number].specialDefIdx = defIdx;
	g_garrison.slots[npc->s.number].pendingOverrides = qtrue;

	return npc;
}

int G_Garrison_GetActiveCount( void ) {
	return g_garrison.active ? G_Garrison_CountActiveAlive() : 0;
}

int G_Garrison_GetPoolCount( void ) {
	return g_garrison.active ? G_Garrison_CountRemainingPool() : 0;
}

int G_Garrison_GetFallbackAnchorCount( void ) {
	return g_garrison.spawnAnchorCount;
}

qboolean G_Garrison_GetFallbackAnchor( int index, vec3_t outOrigin, vec3_t outAngles ) {
	if ( index < 0 || index >= g_garrison.spawnAnchorCount ) {
		return qfalse;
	}
	VectorCopy( g_garrison.spawnAnchors[index].origin, outOrigin );
	VectorCopy( g_garrison.spawnAnchors[index].angles, outAngles );
	return qtrue;
}
