#pragma once

#include "mission/mission_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* C++ JSON codec (g_mission_json.cpp) */
int		G_Mission_ParseManifestJson( const char *jsonText, missionManifest_t *outManifest, char *errBuf, int errBufSize );
int		G_Mission_SerializeResultJson( const missionResult_t *result, char *outBuf, int outBufSize );
int		G_Mission_ParseUnitDefJson( const char *jsonText, missionUnitDef_t *outDef, char *errBuf, int errBufSize );
int		G_Mission_ParseTransportCatalogJson( const char *jsonText, const char *factionId, missionTransportDef_t *outDef, char *errBuf, int errBufSize );
void	G_Mission_ResolvePlayerLoadout( const missionPlayerDef_t *player, missionType_t missionType, missionResolvedLoadout_t *out );

/* Mission lifecycle & runtime hooks (g_mission.c) */
qboolean	G_Mission_IsActive( void );
void		G_Mission_Init( void );
void		G_Mission_RunFrame( void );
void		G_Mission_SelectPlayerSpawn( gentity_t *ent, vec3_t origin, vec3_t angles );
void		G_Mission_OnClientSpawn( gentity_t *ent );
qboolean	G_Mission_ApplyPlayerForcePowers( gentity_t *ent );
qboolean	G_Mission_TryUse( gentity_t *ent );
void		G_Mission_OnEntityDamaged( gentity_t *targ, gentity_t *attacker, int take );
void		G_Mission_OnEntityKilled( gentity_t *self, gentity_t *attacker );
void		G_Mission_OnAlertRaised( void );
void		G_Mission_Finish( missionStatus_t status, const char *endReason, qboolean immediateQuit );
void		G_Mission_Shutdown( int restart );

/* Dev/verification console commands */
void		Svcmd_MissionStatus_f( void );
void		Svcmd_MissionAdvance_f( void );
void		Svcmd_MissionComplete_f( void );
void		Svcmd_MissionFail_f( void );
void		Svcmd_MissionAbort_f( void );

#ifdef __cplusplus
}
#endif
