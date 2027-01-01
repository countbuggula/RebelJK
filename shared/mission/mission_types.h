#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MISSION_SCHEMA_VERSION		1

#define MISSION_MAX_ID_LEN			64
#define MISSION_MAX_PATH_LEN		512
#define MISSION_MAX_LABEL_LEN		128
#define MISSION_MAX_REASON_LEN		128
#define MISSION_MAX_ERROR_LEN		256

#define MISSION_MAX_WEAPONS			16
#define MISSION_MAX_SECTORS			16
#define MISSION_MAX_TROOP_TYPES		16
#define MISSION_MAX_UNIT_DEFS		32
#define MISSION_MAX_MARKERS			256
#define MISSION_MAX_OBJECTIVES		16
#define MISSION_MAX_DEPENDS			8
#define MISSION_MAX_ESCORT_TARGETS	8
#define MISSION_NUM_FORCE_POWERS	18

#define MISSION_MANIFEST_BUF_SIZE	65536
#define MISSION_RESULT_BUF_SIZE		65536

typedef enum missionForceAlign_e {
	MISSION_ALIGN_NONE = 0,
	MISSION_ALIGN_LIGHT = 1,
	MISSION_ALIGN_DARK = 2
} missionForceAlign_t;

typedef enum missionStatus_e {
	MISSION_STATUS_VICTORY = 0,
	MISSION_STATUS_DEFEAT,
	MISSION_STATUS_ABORTED,
	MISSION_STATUS_ERROR
} missionStatus_t;

typedef enum missionType_e {
	MISSION_TYPE_UNKNOWN = 0,
	MISSION_TYPE_ESPIONAGE,
	MISSION_TYPE_CAPTURE,
	MISSION_TYPE_SABOTAGE
} missionType_t;

typedef enum missionObjType_e {
	MISSION_OBJ_UNKNOWN = 0,
	MISSION_OBJ_HACK_TERMINAL,
	MISSION_OBJ_CAPTURE_TARGET,
	MISSION_OBJ_DESTROY_TARGET,
	MISSION_OBJ_EXTRACT_ZONE
} missionObjType_t;

typedef enum missionObjStatus_e {
	MISSION_OBJ_PENDING = 0,
	MISSION_OBJ_ACTIVE,
	MISSION_OBJ_COMPLETED,
	MISSION_OBJ_FAILED
} missionObjStatus_t;

typedef struct missionTroopPoolEntry_s {
	char	unit_type_id[MISSION_MAX_ID_LEN];
	int		count;
	char	behavior[MISSION_MAX_ID_LEN];
} missionTroopPoolEntry_t;

typedef struct missionObjectiveDef_s {
	char				id[MISSION_MAX_ID_LEN];
	missionObjType_t	type;
	int					required;
	char				slot_tag[MISSION_MAX_ID_LEN];
	char				label[MISSION_MAX_LABEL_LEN];
	int					depends_on_count;
	char				depends_on[MISSION_MAX_DEPENDS][MISSION_MAX_ID_LEN];

	/* Generic typed objective parameters */
	double				hack_duration_sec;
	double				hold_duration_sec;
	int					trigger_alert_on_start;
	int					trigger_alert_on_complete;
	char				unit_type_id[MISSION_MAX_ID_LEN];
	int					allow_lethal;
	double				subdue_hp_pct;
	double				secure_duration_sec;
	int					require_escort;
	char				prop_archetype[MISSION_MAX_ID_LEN];
	int					health;
} missionObjectiveDef_t;

typedef struct missionMapDef_s {
	char	template_id[MISSION_MAX_ID_LEN];
	char	biome_theme[MISSION_MAX_ID_LEN];
	int		facility_tier;
	int		active_sector_count;
	char	active_sectors[MISSION_MAX_SECTORS][MISSION_MAX_ID_LEN];
	double	time_limit_sec;
} missionMapDef_t;

typedef struct missionPlayerAttrs_s {
	int						present;
	int						combat;
	int						espionage;
	int						force_rating;
	missionForceAlign_t		alignment;
} missionPlayerAttrs_t;

typedef struct missionPlayerDef_s {
	char					faction_id[MISSION_MAX_ID_LEN];
	char					archetype_id[MISSION_MAX_ID_LEN];
	char					model[MISSION_MAX_PATH_LEN];
	char					skin[MISSION_MAX_ID_LEN];
	int						health;
	int						armor;
	int						has_health;
	int						has_armor;
	char					spawn_tag[MISSION_MAX_ID_LEN];
	int						weapon_count;
	char					weapons[MISSION_MAX_WEAPONS][MISSION_MAX_ID_LEN];
	char					starting_weapon[MISSION_MAX_ID_LEN];
	missionPlayerAttrs_t	attributes;
} missionPlayerDef_t;

typedef struct missionResolvedLoadout_s {
	int		health;
	int		armor;
	int		weapon_count;
	char	weapons[MISSION_MAX_WEAPONS][MISSION_MAX_ID_LEN];
	char	starting_weapon[MISSION_MAX_ID_LEN];
	int		force_configured;
	int		force_rank;
	int		force_points_budget;
	int		force_points_spent;
	int		force_side;
	int		force_power_level[MISSION_NUM_FORCE_POWERS];
} missionResolvedLoadout_t;

#define MISSION_MAX_TRANSPORT_BOXES 64

typedef struct missionTransportBox_s {
	float	center[3];
	int		radius;
	int		half_height;
} missionTransportBox_t;

typedef struct missionTransportDef_s {
	char	model[MISSION_MAX_ID_LEN];
	float	radius;
	float	height;
	float	floor_offset;
	int		scale_percent;
	int		box_count;
	missionTransportBox_t boxes[MISSION_MAX_TRANSPORT_BOXES];
} missionTransportDef_t;

typedef struct missionGarrisonDef_s {
	char					faction_id[MISSION_MAX_ID_LEN];
	int						difficulty;
	char					initial_alert_state[MISSION_MAX_ID_LEN];
	int						max_concurrent_npcs;
	double					reinforcement_interval_sec;
	int						reinforcement_batch_size;
	int						troop_pool_count;
	missionTroopPoolEntry_t	troop_pool[MISSION_MAX_TROOP_TYPES];
} missionGarrisonDef_t;

typedef struct missionRuntimeDef_s {
	char	result_output_path[MISSION_MAX_PATH_LEN];
	int		auto_quit_on_end;
	double	end_screen_delay_sec;
	char	renderer_profile[MISSION_MAX_ID_LEN];
} missionRuntimeDef_t;

typedef struct missionManifest_s {
	int						schema_version;
	char					mission_id[MISSION_MAX_ID_LEN];
	int64_t					seed;
	missionType_t			mission_type;
	missionMapDef_t			map;
	missionPlayerDef_t		player;
	missionGarrisonDef_t	garrison;
	int						objective_count;
	missionObjectiveDef_t	objectives[MISSION_MAX_OBJECTIVES];
	missionRuntimeDef_t		runtime;
} missionManifest_t;

typedef struct missionPlayerOutcome_s {
	int	survived;
	int	extracted;
	int	health_remaining;
	int	armor_remaining;
} missionPlayerOutcome_t;

typedef struct missionObjOutcome_s {
	char				id[MISSION_MAX_ID_LEN];
	missionObjType_t	type;
	missionObjStatus_t	status;
	double				progress;
	int					has_completed_at;
	double				completed_at_sec;
	int					escorted_target_count;
	char				escorted_targets[MISSION_MAX_ESCORT_TARGETS][MISSION_MAX_ID_LEN];
} missionObjOutcome_t;

typedef struct missionUnitOutcome_s {
	char	unit_type_id[MISSION_MAX_ID_LEN];
	int		initial;
	int		killed;
	int		incapacitated;
	int		remaining;
} missionUnitOutcome_t;

typedef struct missionGarrisonOutcome_s {
	int						initial_total;
	int						spawned_total;
	int						killed_total;
	int						incapacitated_total;
	int						remaining_pool;
	int						remaining_active;
	int						unit_type_count;
	missionUnitOutcome_t	by_unit_type[MISSION_MAX_TROOP_TYPES];
} missionGarrisonOutcome_t;

typedef struct missionTelemetry_s {
	int		alert_raised;
	int		has_alert_raised_at;
	double	alert_raised_at_sec;
	char	error_message[MISSION_MAX_ERROR_LEN];
} missionTelemetry_t;

typedef struct missionUnitDef_s {
	int		schema_version;
	char	unit_type_id[MISSION_MAX_ID_LEN];
	char	npc_template[MISSION_MAX_ID_LEN];
	char	faction_role[MISSION_MAX_ID_LEN];
	char	model[MISSION_MAX_PATH_LEN];
	char	skin[MISSION_MAX_ID_LEN];
	int		health;
	int		armor;
	int		aim;
	int		reactions;
	int		visrange;
	int		earshot;
	int		aggression;
	int		weapon_count;
	char	weapons[MISSION_MAX_WEAPONS][MISSION_MAX_ID_LEN];
	char	default_behavior[MISSION_MAX_ID_LEN];
	int		reinforceable;
} missionUnitDef_t;

typedef struct missionMarker_s {
	char	role[MISSION_MAX_ID_LEN];
	char	tag[MISSION_MAX_ID_LEN];
	char	sector[MISSION_MAX_ID_LEN];
	char	patrol_group[MISSION_MAX_ID_LEN];
	int		patrol_order;
	float	origin[3];
	float	angles[3];
} missionMarker_t;

typedef struct missionResult_s {
	int						schema_version;
	char					mission_id[MISSION_MAX_ID_LEN];
	missionStatus_t			status;
	char					end_reason[MISSION_MAX_REASON_LEN];
	double					duration_sec;
	missionPlayerOutcome_t	player_outcome;
	int						objective_count;
	missionObjOutcome_t		objectives[MISSION_MAX_OBJECTIVES];
	missionGarrisonOutcome_t garrison_outcome;
	missionTelemetry_t		telemetry;
} missionResult_t;

#ifdef __cplusplus
}
#endif
