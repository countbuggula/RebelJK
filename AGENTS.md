# AGENTS.md

Operational notes, build/test commands, and engine gotchas for LLMs and contributors working on RebelJK. For locked architecture, JSON schemas, and the Phase 1–4 roadmap, see [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

---

## 1. Hard Constraints & Repository Rules

- **Strictly IP-Free:** Keep all C/C++ code, structs, JSON schemas, entity classnames, commands, HUD labels, tests, and committed docs generic and franchise-agnostic (e.g., `faction_defender`, `trooper_standard`, `officer_commander`, `facility_outpost_01`). Never commit franchise names, character names, or proprietary asset paths/files into this repository.
- **Multiplayer Tree Only:** All engine, renderer, client, and game-module work lives in `codemp/` and `shared/`. There is no legacy single-player `code/` directory in DevoJK.
- **Language Split:** `codemp/game/*.c` compiles as C. JSON parsing/serialization lives in C++11 files (`codemp/qcommon/mission_io.cpp` and `codemp/game/g_mission_json.cpp`) using the vendored header `lib/nlohmann/json.hpp`.
- **External Companion Data & Repos:** Keep runtime game packs, unit JSON overrides (`data/units/*.json`), and external strategy-game repositories outside this repo. Mount read-only base game packs at runtime (see Section 3). When modifying the external strategy-game repo (`rebellion2`), push only to non-master branches and open PRs.

---

## 2. Build, Install & Unit Tests

### Linux x86-64 (Ubuntu 24.04)
Vulkan headers and compiled SPIR-V shaders are vendored in `codemp/rd-vulkan/`. `p7zip-full` (`7za`) is required to package `japro-assets.pk3`.

```bash
# Configure (one-time)
cmake -S . -B build-linux -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DBuildPortableVersion=ON \
  -DBuildMPRdVulkan=ON \
  -DBuildMPRdVanilla=OFF \
  -DBuildMPDed=OFF \
  -DBuildDiscordRichPresence=OFF \
  -DCMAKE_INSTALL_PREFIX=/tmp/rebeljk-dist

# Incremental rebuild & install
cmake --build build-linux -j "$(nproc)" && cmake --install build-linux
```

- Installed layout: `/tmp/rebeljk-dist/JediAcademy/` (`eternaljk.x86_64`, `rd-vulkan_x86_64.so`, and `EternalJK/{jampgamex86_64.so,cgamex86_64.so,uix86_64.so,japro-assets.pk3}`).
- GCC 13 portability fixes already in tree: `#include <cstdint>` moved out of `namespace gsl` in `lib/gsl-lite/include/gsl/gsl-lite.h`, and `#include <climits>` added in `codemp/rd-vulkan/devogi_core.cpp`.
- **Always run `cmake --install build-linux`** after rebuilding engine or `ui`/`cgame`/`game` modules so `uiExport_t` and module ABIs stay in sync.

### Windows x64
Windows binaries are built via GitHub Actions (`.github/workflows/build.yml`, `windows-2022` MSVC). Do not add a local MinGW-w64 cross-compile setup.

### Standalone Unit Tests
The phase tests are standalone C++11 programs (not registered with CTest):

```bash
mkdir -p /tmp/rebeljk_tests
for t in mission_phase1_test mission_phase2_test mission_phase3_test; do
  g++ -std=c++11 -Ishared -Icodemp -Ilib "tests/${t}.cpp" codemp/game/g_mission_json.cpp -o "/tmp/rebeljk_tests/${t}"
  "/tmp/rebeljk_tests/${t}"
done
gcc -std=gnu11 -DARCH_STRING='"x86_64"' -D_GAME -ffunction-sections -fdata-sections \
  -Ishared -Icodemp -Ilib tests/mission_placement_test.c -Wl,--gc-sections -lm \
  -o /tmp/rebeljk_tests/mission_placement_test
/tmp/rebeljk_tests/mission_placement_test
g++ -std=c++11 -DARCH_STRING='"x86_64"' -ffunction-sections -fdata-sections \
  -Ishared -Icodemp -Ilib -Ilib/gsl-lite/include $(pkg-config --cflags sdl2) \
  tests/sdl_mouse_lock_test.cpp -Wl,--gc-sections $(pkg-config --libs sdl2) \
  -o /tmp/rebeljk_tests/sdl_mouse_lock_test
# Requires an X11 display; an isolated virtual display also works.
/tmp/rebeljk_tests/sdl_mouse_lock_test
rm -rf /tmp/rebeljk_tests
```

---

## 3. Local Playtest & Runtime Launch Notes

- **Use `fs_cdpath` (not `fs_basepath`) for external base packs:** Overriding `fs_basepath` to an external GameData directory breaks loading freshly installed modules and `japro-assets.pk3` from `/tmp/rebeljk-dist/JediAcademy/`. Keep `fs_basepath` at the install root and pass external base packs via `fs_cdpath`:
  ```bash
  /tmp/rebeljk-dist/JediAcademy/eternaljk.x86_64 \
    +set fs_cdpath "<path-to-external-GameData>" \
    +set mission_manifest /tmp/mission_manifest.json
  ```
- **Unit Catalog Path:** At runtime, `G_Garrison_LoadUnitCatalog()` reads `data/units/*.json` from the VFS (e.g., `/tmp/rebeljk-dist/JediAcademy/EternalJK/data/units/`). Keep game-specific unit definitions outside git.
- **Template ID Safety:** `IsSafeTemplateId()` in `codemp/qcommon/mission_io.cpp` permits single interior `/` (e.g., `mp/ffa3`, `mp/duel1`) while rejecting leading/trailing `/`, `//`, `..`, whitespace, and shell metacharacters.
- **Unbaked Dev Maps:** Launch with `r_devoGI_prebake 0` (enforced by `mission_io.cpp` for dev profiles) to prevent a 5–8+ minute automatic DevoGI bake during map load.
- **Built-in Mission & Garrison Console Commands:**
  - `mission_status`, `mission_advance`, `mission_complete`, `mission_fail`, `mission_abort`
  - `garrison_status`, `garrison_alert`, `garrison_killwave`

---

## 4. DevoJK / jaPRO / EternalJK Gotchas (Do Not Regress)

### Auto-Spectator & Force-Setup Popup Traps
Multiple jaPRO/MP code paths force joining clients into spectator mode or open the character/force setup menu:
- `codemp/game/w_force.c`: Skips forcing `TEAM_SPECTATOR`, `spc`, and `nfr <rank> 1 <team>` when `G_Mission_IsActive()` (sends `nfr ... 0` instead).
- `codemp/game/g_session.c`: `G_InitSessionData()` in jaPRO puts every non-bot `GT_FFA` client into `TEAM_SPECTATOR` whenever `g_maxGameClients == 0` (default). Both `G_InitSessionData()` and `G_ReadSessionData()` force `TEAM_FREE` when `G_Mission_IsActive()`.
- `codemp/game/g_active.c`: `G_CheckClientTimeouts()` returns early when `G_Mission_IsActive()` so idle players are not auto-kicked to spectator after `g_timeouttospec` (70s).

### Logical Entities & `MAX_GENTITIES` Budget
- `NPC->tempGoal` is allocated with `G_SpawnLogical()` (`codemp/game/NPC_spawn.c`) to halve networked `MAX_GENTITIES` consumption per NPC (with cleanup on spawn failure paths).
- **Never call `trap->LinkEntity()` on logical entities:** `SV_SvEntityForGentity()` indexes `sv.svEntities[s.number]`, which is out of bounds for logical entities (`>= MAX_GENTITIES`). Guarded in `codemp/game/g_nav.c` (`NPC_SetMoveGoal`).
- EternalJK places stock `info_player_*` spawns in the logical entity range (`MAX_GENTITIES .. MAX_GENTITIES + level.num_logicalents`). `G_Garrison_CollectAnchors()` scans both networked and logical ranges for stock-map fallbacks.
- `G_Alloc` pool size in `codemp/game/g_mem.c` is raised to 16 MB; jaPRO `map_restart 0` overflow hacks in `g_utils.c` and `g_mem.c` are bypassed during active missions.

### `codemp` NPC AI & Garrison Awareness
- Server-side NPCs have no client rendering their bones, so `renderInfo.eyePoint` stays at spawn origin (waist height) and `renderInfo.eyeAngles` stays `{0,0,0}`. `NPC_Think()` in `codemp/game/NPC.c` updates both every tick from `r.currentOrigin + viewheight` and `ps.viewangles`.
- `G_Garrison_ApplyBehavior()` and `G_Garrison_UpdateAI()` (`codemp/game/g_garrison.c`) assign patrol routes via `NPC_SetMoveGoal()`, run proactive LOS/FOV/proximity/movement detection every 400 ms, propagate squad alerts, drive alerted pursuit, and cycle stuck/idle patrol nodes.
- `G_Garrison_OnNPCDamaged()` (wired in `codemp/game/g_combat.c`) immediately aggros damaged defenders and raises the facility alert.
- On small stock maps (like `mp/ffa3`), fallback spawn anchors can place defenders in immediate line of sight of the player spawn, causing very early alerts. Dedicated modular facility maps in Phase 4 should space `player_spawn`, `garrison_spawn`, and `patrol_node` markers properly.

### Player Model Selection
- `SelectPlayerModelCvar()` in `codemp/qcommon/mission_io.cpp` honors an explicit valid `player.model` from the manifest (must have `models/players/<model>/model.glm` in VFS) and otherwise picks randomly from available VFS `models/players/` entries. This random fallback is temporary until officer mapping from the external strategy game is wired up.

### Linux X11 + Software KVM (Input Leap / Barrier / Synergy) & UI Cursor
- When controlled over Input Leap / XTest on X11, SDL2 raw relative mode (`SDL_MOUSE_RELATIVE_MODE_WARP=0`) reads absolute root-window coordinates from XInput2 `XI_RawMotion`, producing huge positive `(dx, dy)` spikes that pin pitch straight down, spin yaw rapidly, and clamp the UI cursor off-screen.
- `shared/sdl/sdl_input.cpp` implements `in_mouse` modes: `0` disabled, `1` auto (`RAW` → `WARP` → `NOWARP` fallback on XTest/KVM anomalies), `2` forced `WARP`, `3` forced `NOWARP` (window-position deltas). For unlimited 360° turning over Input Leap, enable "Use relative mouse moves" on the server or use a local mouse.
- While focused in gameplay, `in_nograb 0` (default) confines the mouse to the window, including in `NOWARP` mode; it recenters near edges. Set `in_nograb 1` to leave it unconfined in windowed mode. Menus, the windowed console, and focus loss release the grab. With absolute-position KVM input, enable the KVM's relative-move option if turning still stops or jumps.
- `SE_MOUSE_ABS` (`shared/sys/sys_public.h`, `shared/sys/sys_event.cpp`, `UIVM_MouseAbsEvent` / `UI_MouseAbsEvent`) drives 1:1 absolute cursor positioning whenever `KEYCATCH_UI` is active, disabling relative mouse mode without warping.
- `codemp/ui/ui_main.c` falls back to the generic `"cursor"` shader after `UI_LoadMenus()` (and draws a white L-shaped `UI_FillRect` fallback if no cursor shader exists), clamping coordinates to `[0, SCREEN_WIDTH - 2]` × `[0, SCREEN_HEIGHT - 2]`.
- Keep `evNames[SE_MAX]` in `shared/sys/sys_event.cpp` aligned 1:1 with `sysEventType_t` in `shared/sys/sys_public.h`.

---

## 5. Project Status & Next Steps

- **Phase 0 & Phase 1 (committed & pushed):** `docs/ARCHITECTURE.md`, `mission_io.cpp`, `g_mission_json.cpp`, engine↔game syscalls, atomic result writer, `mission_phase1_test`.
- **Phase 2 (committed & pushed):** `g_garrison.c` reinforcement director, `SP_mission_marker`, logical `tempGoal`, 16 MB `G_Alloc`, `mission_phase2_test`, live 100-troop stress test.
- **Phase 3 + Playtest Fixes (committed & pushed):** Full objective state machine (`hack_terminal`, `capture_target` subdue/secure/escort, `destroy_target`, `extract_zone`), `CS_MISSION_STATE` HUD + 3D waypoint beacon, character-select bypass, `TEAM_FREE` session override, NPC eye-sync/AI awareness/patrol loop, `SE_MOUSE_ABS` + KVM-safe mouse fallback, `mission_phase3_test`.
- **Phase 4 (next):** Author 2–3 sealed Option B modular `.bsp` facility templates with `mission_marker` layouts, sealed sector bulkheads, PBR `.mtr` + pre-baked DevoGI caches, and integrate mission launch/result handling with `rebellion2` (on a non-master branch) and external assets.
