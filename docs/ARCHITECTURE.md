# Tactical Ground-Mission Runner Architecture

> **Status:** Phase 0 Complete — Design Locked (Pre-Implementation)
> **Base Fork:** DevoJK v0.1.60 (`master` @ `ae2722ce`, built on JKSunny's Vulkan/PBR EternalJK → EternalJK → jaPRO → OpenJK)
> **Target Codebase:** Multiplayer tree (`codemp/` and `shared/`) running as a local single-player listen server

---

## 1. Project Overview & Locked Design Decisions

This repository implements an API-driven tactical ground-mission runner launched on demand by an external grand-strategy game. When a strategic event occurs (such as espionage, capture, or sabotage), the host game writes a `mission_manifest.json` file, invokes this engine directly into a local listen server on a modular facility map populated with the target planet's garrison, and reads back an atomically written `mission_result.json` report upon mission completion, failure, or abort.

```mermaid
flowchart LR
    SG["External Strategy Game"] -->|"1. Write mission_manifest.json\n2. Spawn process"| ENG["Engine (codemp/)\nmission_io.cpp"]
    ENG -->|"3. Load template .bsp + .nav\n+ DevoGI cache"| GAME["jampgame\ng_mission.c / g_garrison.c"]
    GAME -->|"4. CS_MISSION_STATE\n+ snapshots"| CG["cgame + rd-vulkan\nHUD / PBR / DevoGI"]
    GAME -->|"5. trap->Mission_WriteResult()"| ENG
    ENG -->|"6. Atomic rename\nmission_result.json"| SG
```

### Locked Phase 0 Decisions

| Area | Decision | Rationale |
|---|---|---|
| **Map Strategy** | **Option B first** (pre-compiled modular `.bsp` facility templates with runtime sector-door/prop/objective/NPC assembly and pre-baked DevoGI caches) for Phases 1–3. **Option A** (offline `.map` room-stitching + `DevoQ3Map2 -devogi` batch pool generator) is deferred to Phase 4. | Instant mission launch (<2s), zero runtime `q3map2` leak/compile failures, verified `CNavigator` waypoint graphs, and full DevoGI lighting fidelity. |
| **Build Targets** | **Native Linux x86-64** builds locally; **Windows x64** test binaries are built via the existing **GitHub Actions `windows-2022` MSVC workflow** (`.github/workflows/build.yml`). | Avoids adding maintenance complexity for a local MinGW-w64 cross-compile toolchain (SDL2 MSVC import libs, `CMakeForceCompiler` deprecation, `user32` pragma). |
| **External Asset Separation** | **Strictly data-driven & IP-free repository.** All engine code, C/C++ structs, JSON schemas, entity classnames, and test fixtures in this repo stay generic and franchise-agnostic (`faction_a`, `trooper_standard`, `officer_target`, `facility_outpost_01`). Runtime assets (base game packs, `rebellion_fotg`, `fotg_source`) live outside this repository and mount via `fs_basepath`, `fs_game`, and external data manifests. | Keeps the engine cleanly decoupled, redistributable under GPLv2, and adaptable to any faction/unit/asset catalog without recompiling. |
| **Completion & Capture Flow** | **Extraction is required for victory** across standard mission types, including **`capture`** (non-lethal incapacitate/subdue → `+use` secure → escort target back to the extraction zone, tunable via manifest parameters). | Provides consistent risk/reward extraction gameplay across espionage, capture, and sabotage operations. |

---

## 2. Codebase & Renderer Baseline

### Repository Layout
* **Multiplayer-Only Tree:** There is no legacy `code/` single-player directory. All engine, server, client, renderer, and game module code resides under `codemp/` and `shared/`.
* **Current CMake Branding:** Top-level `CMakeLists.txt` defines project `EternalJK` and outputs:
  * Engine executable: `eternaljk.<arch>` (`.exe` on Windows)
  * Renderers: `rd-vulkan_<arch>.so`/`.dll`, `rd-eternaljk_<arch>.so`/`.dll`
  * Game modules: `jampgame<arch>.so`/`.dll`, `cgame<arch>.so`/`.dll`, `ui<arch>.so`/`.dll`
* **Bundled JSON Libraries:** `codemp/rd-vulkan/` already vendors `json.hpp` (`nlohmann::json`, C++11) and `json.h` (lightweight C reader). In Phase 1, `json.hpp` should be relocated or exposed via `shared/` so `codemp/qcommon/mission_io.cpp` can reuse it cleanly.

### Renderer Backends

| Backend | Directory | Status | Notes |
|---|---|---|---|
| **Vulkan PBR + DevoGI** | `codemp/rd-vulkan/` | **Active / Primary** | Vendors Vulkan headers (`vulkan/`) and precompiled SPIR-V (`shaders/spirv/`, `devogi_trace_spv.h`). |
| **Legacy OpenGL** | `codemp/rd-vanilla/` | Present (`rd-eternaljk_*`) | Still hardcoded as `DEFAULT_RENDER_LIBRARY` in `codemp/client/cl_main.cpp:2652` — flip default to `"rd-vulkan"` in Phase 1. |
| **Dedicated Stub** | `codemp/rd-dedicated/` | Present | Headless Ghoul2/shader stub compiled into `eternaljkded`. |
| **`rd-rend2`** | *(Not present)* | **Absent** | Replaced by `rd-vulkan` in DevoJK (though `rd-vulkan` retains support for reading rend2 `*.hdr` lightmaps). |

### Verified `rd-vulkan` Capabilities
Verified in `codemp/rd-vulkan/tr_local.h`, `tr_init.cpp`, `tr_shader.cpp`, `vk_cubemap.cpp`, `vk_ssao.cpp`, `tr_devogi.cpp`, and `tr_devo_rt.cpp`:

* **PBR `.mtr` Materials (`USE_VK_PBR` — ON):** `tr_shader.cpp:3247-3260` automatically prefers `shaders/*.mtr` over `*.shader` and parses `normalMap`, `normalHeightMap`, `specMap`/`specularMap`, `roughness`, `parallaxDepth`/`parallaxBias`, and `specularScale`. Compute-generated normal map fallback (`VK_COMPUTE_NORMALMAP`, `r_genNormalMaps`) is enabled.
* **IBL / Cubemaps & Ray-Traced Reflections (`VK_CUBEMAP` — ON, `r_cubeMapping 1`, `r_devoRT 1`):** Split-sum PBR IBL pipeline in `vk_cubemap.cpp` (`brdflut.frag`, 64px `irradiancecube.frag`, 256px `prefilterenvmap.frag`) paired with BVH ray-traced reflections (`tr_devo_rt.cpp`, ~26 ms BVH build at map load).
* **SSAO & GTAO (`USE_VK_SSAO` — ON, `r_ssao` default `0`):** Both `1` (SSAO) and `2` (GTAO) are implemented in `vk_ssao.cpp` (`ssao.frag`, blur, blend). Disabled by default because DevoGI bakes contact AO, but available (`r_ssao 2`) for unbaked test maps.
* **Dynamic Lighting & DevoGI (`VK_DLIGHT_GPU`, `USE_PMLIGHT`):**
  * GPU dynamic lights: `r_dlightMethod 1`, `r_dlightMode 2` (`MAX_REAL_DLIGHTS = 64`).
  * `r_devoLights 1` live preview (`tr_devogi.cpp:2380-2420`): injects up to 48–64 nearest PVS-visible map lights as GPU dynamic lights (**shadowless**).
  * DevoGI high-spec hybrid (`r_devoGI 1`, `r_devoGI_live 1`): real-time cascaded sun shadows (`r_devoGI_sunShadow`), up to 4 near-light real-time shadow maps (`r_devoGI_lampShadows 4`), clustered light culling, `R16G16B16A16_SFLOAT` HDR buffer, bloom, and motion blur.

> [!WARNING]
> **DevoGI Bake Caveat for Unbaked/Dev Maps:**
> 1. With default `r_devoGI 1` and `r_devoGI_prebake 1`, loading a lightmapped `.bsp` without a matching `maps/<name>_HI_GI.DAT` triggers an **automatic 5–8+ minute bake** during map load (`codemp/rd-vulkan/tr_devogi.cpp:840`).
> 2. A `.bsp` compiled with zero lightmaps (`numLightmaps == 0`) exits `R_LoadLightmaps` early (`codemp/rd-vulkan/tr_bsp.cpp:309`) before `R_DevoGI_Process` runs, falling back to vertex light (plus `r_devoLights 1` / `r_ssao 2`).
> 3. **Option B** avoids both pitfalls by shipping pre-baked `_HI_GI.DAT` (and optional `_LO_GI.DAT`) caches alongside each template `.bsp`. Unbaked dev/test maps must launch with `+set r_devoGI_prebake 0`.

---

## 3. Build & CI Pipeline

### Linux x86-64 (Ubuntu 24.04)
Vulkan headers and compiled SPIR-V shaders are already vendored inside `codemp/rd-vulkan/`, so `libvulkan-dev` and `glslangValidator` are only needed if modifying GLSL shaders. `p7zip-full` (`7za`) is required by `cmake/Modules/InstallZIP.cmake` to build `japro-assets.pk3`.

```bash
# Install prerequisites
sudo apt-get update && sudo apt-get install -y \
  cmake ninja-build libsdl2-dev libgl-dev \
  libjpeg-dev libpng-dev zlib1g-dev p7zip-full

# Configure (client + rd-vulkan + jampgame/cgame/ui)
cmake -S . -B build-linux -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DBuildPortableVersion=ON \
  -DBuildMPRdVulkan=ON \
  -DBuildMPRdVanilla=OFF \
  -DBuildMPDed=OFF \
  -DBuildDiscordRichPresence=OFF \
  -DCMAKE_INSTALL_PREFIX=./dist-linux

# Build & install
cmake --build build-linux -j "$(nproc)"
cmake --install build-linux
```

*(Pass `-DUseInternalLibs=ON` to compile against bundled `lib/zlib`, `lib/libpng`, and `lib/jpeg-9c` instead of system packages.)*

### Windows x64 (GitHub Actions MSVC)
Windows test binaries are produced via `.github/workflows/build.yml` (`windows-2022` runner, MSVC x64, bundled `lib/SDL2/lib/x64/SDL2.x86_64.lib`). For local Windows builds:

```bat
cmake -S . -B build-win64 -A x64 -DBuildPortableVersion=ON -DBuildMPDed=OFF -DBuildDiscordRichPresence=OFF
cmake --build build-win64 --config Release
cmake --install build-win64 --config Release --prefix dist-win64
```

### Runtime Staging Layout (External Assets)
External assets remain outside the git repository and are layered at launch using standard engine search paths:

```text
<runtime-root>/
├── eternaljk.x86_64            # (or .exe on Windows)
├── rd-vulkan_x86_64.so         # (or .dll)
├── base/                       # External base game packs (mounted via fs_basepath)
└── mission_mod/                # External mod/template packs (mounted via fs_game)
    ├── jampgamex86_64.so
    ├── cgamex86_64.so
    ├── uix86_64.so
    ├── data/units/*.json       # Generic unit archetype catalog
    ├── ext_data/NPCs/*.npc     # Raven NPC parameter files
    ├── maps/
    │   ├── facility_outpost_01.bsp
    │   ├── facility_outpost_01.nav
    │   └── facility_outpost_01_HI_GI.DAT
    └── shaders/*.mtr           # PBR material definitions
```

External strategy-game launch example:

```bash
./eternaljk.x86_64 \
  +set fs_basepath "/path/to/external/gamedata" \
  +set fs_game "mission_mod" \
  +set mission_manifest "/tmp/op_2026_0042/manifest.json" \
  +set mission_result "/tmp/op_2026_0042/result.json"
```

---

## 4. Engine & Game Module Architecture (`codemp/`)

### A. Startup Handoff & Engine ↔ Game Bridge
Because `codemp/qcommon/files.cpp:4267` sandboxes `jampgame`'s `trap->FS_Open` to `fs_basepath`/`fs_homepath`, arbitrary OS IPC paths supplied by the external strategy game cannot be read or written safely from inside `jampgame`.

* **New engine module `codemp/qcommon/mission_io.cpp` (C++11, `nlohmann::json`):**
  * Reads the manifest from the OS path in `mission_manifest` (with path validation and size cap).
  * Validates `schema_version == 1` and required top-level fields (`mission_id`, `mission_type`, `map.template_id`, `player`, `garrison`, `objectives`).
  * Stores normalized manifest text and resolved result output path (CLI `mission_result` overrides `runtime.result_output_path`).
  * Writes `mission_result.json` atomically (`<path>.tmp` → flush → rename to `<path>`).
  * Optionally queues `quit` after `runtime.end_screen_delay_sec` when `runtime.auto_quit_on_end` is true.
* **Startup hook (`codemp/qcommon/common.cpp` — `Com_Init`, `Com_StartupVariable`, `Com_AddStartupCommands`):**
  * If `mission_manifest` is set: skip intro movies and main menu, enforce `cl_renderer rd-vulkan`, `g_allowNPC 1`, `sv_pure 0`, `r_devoGI_prebake 0` (when `renderer_profile` requests fast dev mode), and inject `map <template_id>` to enter the local listen server immediately.
* **New engine ↔ `jampgame` syscalls (`codemp/game/g_public.h`, `codemp/server/sv_gameapi.cpp`, `codemp/game/g_syscalls.c`):**
  * `trap->Mission_IsActive( void )`
  * `trap->Mission_GetManifestText( char *buf, int bufSize )`
  * `trap->Mission_WriteResult( const char *jsonText, qboolean triggerQuit )`
  * `trap->Mission_ReadDataFile( const char *relPath, char *buf, int bufSize )` *(optional helper for `data/units/*.json` if kept outside `.pk3`)*
* **Note on `jampgame` Language:** `codemp/game/CMakeLists.txt` compiles `*.c` as C (while linking C++ `SharedCommonSafeFiles`). All JSON parsing/serialization either lives in engine-side C++ (`mission_io.cpp`) or in a dedicated C++ helper file in `codemp/game/`, exposing flat C structs to `g_mission.c` / `g_garrison.c`.

### B. Garrison Director, Navigation & `MAX_GENTITIES` Budget
* **NPC Spawning & Data:**
  * `codemp/game/NPC_spawn.c` (`NPC_Spawn_Do`, `NPC_SpawnType`, `New_NPC_t`)
  * `codemp/game/NPC_stats.c` (`NPC_LoadParms`, `NPC_ParseParms`) — load generic `.npc` templates and apply runtime overrides (HP, accuracy, weapon, model/skin, faction team) from `data/units/*.json`.
* **Navigation & Patrol AI:**
  * `codemp/game/g_nav.c` (`SP_waypoint`, `SP_waypoint_small`, `SP_waypoint_navgoal`, `NAV_CalculatePaths`) — `SP_waypoint` registers nodes into `CNavigator` (`codemp/server/NPCNav/navigator.cpp`) and calls `G_FreeEntity(ent)` immediately, so **map waypoints do not consume permanent `MAX_GENTITIES` slots**.
  * `codemp/game/g_main.c:404-468` automatically loads `maps/<mapname>.nav` or computes/saves it if missing or checksum-mismatched.
  * `codemp/game/NPC.c`, `NPC_behavior.c`, and `NPC_AI_Utils.c` provide `BS_PATROL`, `BS_INVESTIGATE`, `BS_HUNT_AND_KILL`, and `AIGroupInfo_t` squad awareness without `botlib` or `.aas` compilation.
* **Entity Budget Hardening (No `GENTITYNUM_BITS` Bump for MVP):**
  * `codemp/qcommon/q_shared.h:906-930`: `GENTITYNUM_BITS = 10` (`MAX_GENTITIES = 1024` networked entities) plus `MAX_LOGICENTITIES = 3072` (`G_SpawnLogical()` in `codemp/game/g_utils.c:885`).
  * **Move `NPC->tempGoal` to `G_SpawnLogical()`:** `codemp/game/NPC_spawn.c:1402-1432` currently allocates *two* networked `G_Spawn(qtrue)` slots per NPC (`newent` + `SVF_NOCLIENT` `tempGoal`). Moving `tempGoal` to logical storage immediately halves networked entity usage per NPC.
  * **Remove Silent Restart Fallbacks:** Both `G_Spawn` (`codemp/game/g_utils.c:862-868`) and `G_Alloc` (`codemp/game/g_mem.c:55-65`, 4 MB linear pool) contain jaPRO fallbacks that execute `map_restart 0` on overflow. Replace with explicit budget checks and clean error logging/abort reporting.
  * **Wave / Reinforcement Director (`codemp/game/g_garrison.c`):** Caps simultaneous live NPCs (`max_concurrent_npcs`, default `24–32`), draws reinforcements from an unbounded `troop_pool` at out-of-LOS `garrison_spawn` anchors, performs timed corpse cleanup, and maintains exact per-`unit_type_id` counters (`initial`, `spawned`, `killed`, `incapacitated`, `remaining`).

### C. Mission Objectives, Capture/Escort & Client HUD
* **Lifecycle Hooks:** `codemp/game/g_main.c` (`G_InitGame`, `G_RunFrame`, `G_ShutdownGame`) and `codemp/game/g_client.c` (auto-spawn player into slot 0 at `player.spawn_tag`, bypassing the team-select menu).
* **Generic Mission State Machine (`codemp/game/g_mission.c`):**
  * Registers generic `mission_marker` entities in `codemp/game/g_spawn.c` (no IP-specific classnames).
  * **Espionage (`hack_terminal`):** Spawns interactive terminal at `slot_tag`; player holds `+use` (`TryUse` in `codemp/game/g_utils.c:1794`) or stays within proximity radius to fill `progress` over `hack_duration_sec`, optionally raising facility alert on start/completion.
  * **Capture (`capture_target`):** Spawns VIP NPC (`unit_type_id`, e.g., `officer_target`). Damage hook in `codemp/game/g_combat.c` intercepts the non-lethal incapacitation threshold (`subdue_hp_pct`); if `allow_lethal: false` and the VIP dies, fail the mission immediately. Player presses `+use` to secure the subdued VIP; when `require_escort: true`, the VIP switches to follow/escort behavior and must enter `extract_zone` alongside the player to complete the mission.
  * **Sabotage (`destroy_target`):** Spawns damageable prop/core at `slot_tag` with manifest `health`; its `die` callback completes the objective and optionally raises facility alert.
  * **Extraction (`extract_zone`):** Trigger volume (`codemp/game/g_trigger.c`) active once required `depends_on` objectives complete. Requires the player (and any escorted target) to remain inside the volume for extraction confirmation.
* **Client HUD Replication:**
  * Replicate compact serialized mission status via a dedicated `CS_MISSION_STATE` configstring (patterned after `g_saga.c` without franchise hardcoding).
  * Parse in `codemp/cgame/cg_servercmds.c` and draw in `codemp/cgame/cg_draw.c`: objective checklist, active `+use` progress bar, facility alert indicator, remaining garrison indicator (optional), extraction waypoint marker, and end-of-mission outcome banner.

---

## 5. Map Pipeline (Option B & Phase 4 Expansion)

### Standardized Generic `mission_marker` Roles
Template `.bsp` maps place lightweight point/brush entities using a single generic classname `mission_marker` with key `role` and optional `tag`, `sector`, `patrol_group`, `patrol_order`:

| Role | Purpose |
|---|---|
| `player_spawn` | Candidate mission insertion point (selected by `player.spawn_tag` or seed). |
| `garrison_spawn` | Initial placement and out-of-LOS reinforcement staging anchor. |
| `patrol_node` | Ordered patrol route node resolved over the template's `.nav` graph. |
| `terminal_slot` | Mount point for espionage hack/download terminals. |
| `target_slot` | Spawn anchor for `capture_target` VIP NPCs. |
| `sabotage_slot` | Mount point for destructible sabotage cores/props. |
| `extract_zone` | Extraction trigger bounds (often co-located with insertion or secondary dock). |
| `sector_door` | Bulkhead portal locked/sealed dynamically to restrict active wings per `active_sectors` / `facility_tier`. |
| `cover_slot` | Optional runtime cover prop anchor toggled by seed. |
| `turret_slot` | Optional defensive emplacement anchor toggled by `facility_tier`. |

The actual player spawn is the entrance. A matching `player_spawn` marker is
used when clear; otherwise the normal map spawn is retained. Extraction uses
its tagged or first `extract_zone` marker, or the entrance if none exists.
Other objectives use their tagged marker, a safe role marker, or the farthest
clear stock spawn anchor from the entrance. Objective anchors must be at least
256 units from both entrance and extraction; distances under 512 units from
either generate a warning. A blocked or too-close tagged objective, or
the absence of a safe fallback, ends the mission with an explicit error.
These are straight-line distances, not guarantees of navigable routes; map
authors must provide reachable, suitably separated locations.

An optional VFS file `data/mission_transports.json` selects a decorative MD3
transport by the manifest's `player.faction_id`. Each faction entry supplies
`model`, `radius`, `height`, `floor_offset`, and `scale_percent`: the radius is
a yaw-independent horizontal clearance bound, while height and floor offset
describe the already-scaled model in game units. At the entrance and any
separate extraction location, the game searches nearby for flat ground with
clearance for those bounds. Transports are solid and do not change the
extraction trigger. Optional `collision_boxes` approximate the model with
`[x, y, z, radius, half_height]` integer boxes in already-scaled model
coordinates. Their horizontal footprint is square; centers rotate with the
transport's yaw, and their axis-aligned footprint expands at other angles.
Radii must be 1–180 and half-heights 1–223; each box must fit inside the
catalog's clearance bounds at any yaw. Without boxes, collision conservatively
covers the entire clearance volume, which may block empty space. Missing or
invalid catalog entries, models, or clear sites
produce a warning rather than preventing a mission; maps without enough space
may therefore have no transport. Without a catalog, behavior is unchanged.
Radius and height must each be between 8 and 1024 units; the floor offset must
be between zero and height. Author landing areas to accommodate the intended
model dimensions rather than shrinking transports to fit existing maps.
On stock maps without mission markers, the first player spawn can be moved to
another clear stock spawn when necessary to find a suitable nearby site.

### Deterministic Runtime Assembly
Given `seed`, `facility_tier`, and `active_sectors`, `g_mission.c`:
1. Seals sector bulkhead doors belonging to inactive wings (updating door lock state and navigation passability).
2. Chooses insertion, objective, and extraction markers matching explicit manifest `slot_tag` values (or deterministic seeded selection if omitted).
3. Spawns dynamic props, cover, terminals, sabotage targets, VIP NPCs, and initial garrison patrols.
4. Begins the mission timer and transitions directly into active gameplay.

### Phase 4 Expansion (Optional Offline Option A)
To expand layout diversity beyond hand-authored templates without reintroducing launch-time compile stalls, Phase 4 may add an offline Python `.map` room-stitcher that assembles sealed modular room prefabs, runs `DevoQ3Map2 -devogi` in batch mode, generates `.nav` files, and adds the compiled `.bsp` + `_HI_GI.DAT` packages to the template pool.

---

## 6. Data Contracts (`schema_version: 1`)

All engine schemas, keys, and sample values are strictly generic and franchise-agnostic.

### Input: `mission_manifest.json`
```json
{
  "schema_version": 1,
  "mission_id": "op_2026_0042",
  "seed": 918273645,
  "mission_type": "espionage",
  "map": {
    "template_id": "facility_outpost_01",
    "biome_theme": "temperate_industrial",
    "facility_tier": 2,
    "active_sectors": ["sector_north", "sector_core", "sector_dock"],
    "time_limit_sec": 900
  },
  "player": {
    "faction_id": "faction_attacker",
    "archetype_id": "operative_recon",
    "model": "models/players/operative_a",
    "skin": "default",
    "spawn_tag": "entry_dock_west",
    "attributes": {
      "combat": 78,
      "espionage": 84,
      "force_rating": 65,
      "alignment": "light"
    },
    "health": 0,
    "armor": -1,
    "weapons": [],
    "starting_weapon": ""
  },
  "garrison": {
    "faction_id": "faction_defender",
    "difficulty": 1,
    "initial_alert_state": "patrol",
    "max_concurrent_npcs": 28,
    "reinforcement_interval_sec": 20,
    "reinforcement_batch_size": 4,
    "troop_pool": [
      { "unit_type_id": "trooper_standard", "count": 24, "behavior": "patrol" },
      { "unit_type_id": "trooper_heavy",    "count": 6,  "behavior": "guard_objective" },
      { "unit_type_id": "officer_commander","count": 2,  "behavior": "guard_objective" }
    ]
  },
  "objectives": [
    {
      "id": "obj_download_intel",
      "type": "hack_terminal",
      "required": true,
      "slot_tag": "terminal_core_01",
      "label": "Download Encrypted Sector Logs",
      "params": {
        "hack_duration_sec": 12.0,
        "trigger_alert_on_start": true
      }
    },
    {
      "id": "obj_extract",
      "type": "extract_zone",
      "required": true,
      "depends_on": ["obj_download_intel"],
      "slot_tag": "extract_dock_west",
      "label": "Return to Extraction Point",
      "params": {
        "hold_duration_sec": 2.0
      }
    }
  ],
  "runtime": {
    "result_output_path": "/path/to/mission_result.json",
    "auto_quit_on_end": true,
    "end_screen_delay_sec": 5.0,
    "renderer_profile": "vulkan_high"
  }
}
```

#### Optional `player.attributes` Derivation Rules
When `player.attributes` is supplied, the server resolves player health, shields, weapons, and Force powers automatically without menus (explicit `health > 0`, `armor >= 0`, or non-empty `weapons[]` still override the derived value):
- **Health & Shields (`combat`):** `combat <= 100` → `health = clamp(combat, 25, 100)`, `armor = 0`; `combat > 100` → `health = 100`, `armor = clamp(combat - 100, 0, 100)`.
- **Weapons:** Always includes `weapon_sidearm`. Combat breakpoints add `weapon_carbine` (`50+`), `weapon_shotgun` (`65+`), `weapon_repeater` (`80+`), `weapon_emp` (`95+`), `weapon_launcher` (`110+`). Espionage breakpoints add `weapon_detonator` (`50+`), `weapon_mine` (`65+`), `weapon_sniper` (`75+`), `weapon_satchel` (`90+`). `force_rating >= 80` adds `weapon_blade` and blade powers.
- **Force Mastery & Auto-Purchase (`force_rating`, `alignment`):** 8-tier mastery buckets (`0–9: 0/0`, `10–19: 1/5`, `20–39: 2/10`, `40–59: 3/20`, `60–79: 4/30`, `80–99: 5/50`, `100–119: 6/75`, `120+: 7/100`). Rank `0` zeroes all 18 powers (including Jump). Ranks `1–7` auto-purchase using `bgForcePowerCost`, excluding team powers (`FP_TEAM_HEAL`, `FP_TEAM_FORCE`) and restricting alignment powers to `"light"` or `"dark"` (weighting sight/speed/mind-control earlier on `espionage` missions).

#### Objective Parameter Variants (`capture` & `sabotage`)
All standard mission types follow with an `extract_zone` objective depending on the primary objective(s):

```json
{
  "id": "obj_capture_vip",
  "type": "capture_target",
  "required": true,
  "slot_tag": "target_command_01",
  "label": "Subdue and Extract Facility Officer",
  "params": {
    "unit_type_id": "officer_target",
    "allow_lethal": false,
    "subdue_hp_pct": 0.25,
    "secure_duration_sec": 3.0,
    "require_escort": true
  }
}
```

```json
{
  "id": "obj_destroy_core",
  "type": "destroy_target",
  "required": true,
  "slot_tag": "sabotage_reactor_01",
  "label": "Destroy Relay Power Core",
  "params": {
    "prop_archetype": "reactor_node",
    "health": 1500,
    "trigger_alert_on_complete": true
  }
}
```

### Output: `mission_result.json`
```json
{
  "schema_version": 1,
  "mission_id": "op_2026_0042",
  "status": "victory",
  "end_reason": "all_required_objectives_completed",
  "duration_sec": 342.6,
  "player_outcome": {
    "survived": true,
    "extracted": true,
    "health_remaining": 64,
    "armor_remaining": 15
  },
  "objectives": [
    {
      "id": "obj_download_intel",
      "type": "hack_terminal",
      "status": "completed",
      "progress": 1.0,
      "completed_at_sec": 218.4,
      "details": {}
    },
    {
      "id": "obj_extract",
      "type": "extract_zone",
      "status": "completed",
      "progress": 1.0,
      "completed_at_sec": 342.6,
      "details": {
        "escorted_targets": []
      }
    }
  ],
  "garrison_outcome": {
    "initial_total": 32,
    "spawned_total": 26,
    "killed_total": 19,
    "incapacitated_total": 1,
    "remaining_pool": 6,
    "remaining_active": 6,
    "by_unit_type": [
      { "unit_type_id": "trooper_standard", "initial": 24, "killed": 15, "incapacitated": 0, "remaining": 9 },
      { "unit_type_id": "trooper_heavy",    "initial": 6,  "killed": 3,  "incapacitated": 0, "remaining": 3 },
      { "unit_type_id": "officer_commander","initial": 2,  "killed": 1,  "incapacitated": 1, "remaining": 0 }
    ]
  },
  "telemetry": {
    "alert_raised": true,
    "alert_raised_at_sec": 141.2,
    "error_message": ""
  }
}
```

Valid `status` values: `"victory"`, `"defeat"`, `"aborted"`, `"error"`.

### External Unit Catalog: `data/units/<unit_type_id>.json`
```json
{
  "schema_version": 1,
  "unit_type_id": "trooper_standard",
  "npc_template": "base_ranged_trooper",
  "faction_role": "defender",
  "model": "models/players/trooper_a",
  "skin": "default",
  "stats": {
    "health": 60,
    "armor": 0,
    "aim": 3,
    "reactions": 3,
    "visrange": 1024,
    "earshot": 1024
  },
  "weapons": ["weapon_carbine"],
  "default_behavior": "patrol",
  "reinforceable": true
}
```

---

## 7. Phased Delivery Roadmap

### Phase 1: Build Pipeline, Fork Hygiene & CLI Manifest Handoff
* **Deliverables:**
  * Install Ubuntu 24.04 build prerequisites and verify clean native Linux `rd-vulkan` + `jampgame`/`cgame`/`ui` build.
  * Flip `DEFAULT_RENDER_LIBRARY` to `"rd-vulkan"` in `codemp/client/cl_main.cpp`, default `BuildDiscordRichPresence` to `OFF` for mission-runner builds, and verify `.github/workflows/build.yml` produces Windows x64 MSVC artifacts.
  * Expose `json.hpp` via `shared/` and implement `codemp/qcommon/mission_io.cpp` (manifest parser/validator + atomic result writer).
  * Hook `+set mission_manifest` / `+set mission_result` in `codemp/qcommon/common.cpp` to skip menus and boot straight into the local listen server (`map <template_id>`).
  * Add `trap->Mission_*` syscalls in `g_public.h`, `sv_gameapi.cpp`, and `g_syscalls.c`, and emit a stub `mission_result.json` on exit/disconnect.
* **Exit Gate:** Running `./eternaljk.x86_64 +set mission_manifest test_manifest.json` boots directly into a local test map on `rd-vulkan` (using external `fs_basepath`/`fs_game` assets), skips menus, and writes a schema-valid `mission_result.json` atomically on exit.

### Phase 2: Data-Driven Garrison Director, Waypoints & Entity Hardening
* **Deliverables:**
  * External unit catalog loader (`data/units/*.json` + generic `.npc` templates) overriding NPC stats, models, skins, weapons, and faction team.
  * `codemp/game/g_garrison.c` reinforcement director: initial garrison spawning, `CNavigator` patrol loop assignment, squad alert propagation, timed corpse cleanup, out-of-LOS wave replenishment from `troop_pool`, and per-`unit_type_id` casualty tracking.
  * Move `NPC->tempGoal` to `G_SpawnLogical()`, harden `G_Spawn` and `G_Alloc` overflow handling (removing silent `map_restart 0` calls).
* **Exit Gate:** A 100-troop manifest garrison runs stably at ≤28 active concurrent NPCs without hitting `MAX_GENTITIES`, patrols waypoints, reacts to combat alerts, and records accurate per-`unit_type_id` casualties in `mission_result.json`.

### Phase 3: Mission Objectives, Capture/Escort & Tactical HUD
* **Deliverables:**
  * `codemp/game/g_mission.c` state machine + generic `mission_marker` entity registration in `g_spawn.c`.
  * Complete objective implementations: `hack_terminal` (`+use` / hold timer), `capture_target` (non-lethal subdue threshold, `+use` secure, escort AI to extraction, fail-on-kill when `allow_lethal: false`), `destroy_target` (destructible sabotage prop/core), and `extract_zone` (victory trigger requiring player + escorted VIPs).
  * `CS_MISSION_STATE` configstring replication and minimal tactical HUD in `cgame` (`cg_servercmds.c`, `cg_draw.c`).
  * Full handling of `victory`, `defeat`, `aborted`, and `error` outcomes with auto-quit support.
* **Exit Gate:** End-to-end runs of `espionage`, `capture` (with escort & extraction), and `sabotage` manifests each display clear HUD feedback and produce complete, schema-valid `mission_result.json` outputs.

### Phase 4: Modular Facility Templates, PBR/GI Packs & Optional Offline Generator
* **Deliverables:**
  * 2–3 sealed modular facility `.bsp` templates (`facility_outpost_01`, `facility_bunker_01`, `facility_command_01`) with generic `mission_marker` layouts, dynamically lockable sector bulkhead doors, cover/turret slots, PBR `.mtr` materials, `.nav` files, and pre-baked DevoGI `_HI_GI.DAT` caches.
  * *(Optional)* Offline Python `.map` room-stitcher + `DevoQ3Map2 -devogi` batch pipeline to expand the pre-baked template pool with zero launch-time compile delay.
* **Exit Gate:** Same template produces distinct playable layouts across seeds, active sector configurations, and mission types with full DevoGI lighting and <2s mission load times.
