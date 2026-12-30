#pragma once

#include "mission/mission_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Generic map marker registry (populated during SP_mission_marker, zero permanent ent cost) */
void					G_Mission_ClearMarkers( void );
void					SP_mission_marker( gentity_t *ent );
int						G_Mission_GetMarkerCount( void );
const missionMarker_t	*G_Mission_GetMarker( int idx );

/* Garrison wave & reinforcement director */
void		G_Garrison_Init( const missionManifest_t *manifest );
void		G_Garrison_RunFrame( void );
void		G_Garrison_OnNPCSpawned( gentity_t *ent );
void		G_Garrison_OnNPCDamaged( gentity_t *self, gentity_t *attacker );
void		G_Garrison_OnNPCKilled( gentity_t *self, gentity_t *attacker );
void		G_Garrison_RaiseAlert( const vec3_t alertOrigin );
qboolean	G_Garrison_IsAlertRaised( void );
void		G_Garrison_FillOutcome( missionGarrisonOutcome_t *out );

/* Shared helpers for mission objective controller */
int			G_Garrison_MapWeaponName( const char *name );
gentity_t	*G_Garrison_SpawnSpecialUnit( const char *unitTypeId, const vec3_t origin, const vec3_t angles );
int			G_Garrison_GetActiveCount( void );
int			G_Garrison_GetPoolCount( void );
int			G_Garrison_GetFallbackAnchorCount( void );
qboolean	G_Garrison_GetFallbackAnchor( int index, vec3_t outOrigin, vec3_t outAngles );

/* Dev/verification server commands */
void		Svcmd_GarrisonStatus_f( void );
void		Svcmd_GarrisonAlert_f( void );
void		Svcmd_GarrisonKillWave_f( void );

#ifdef __cplusplus
}
#endif
