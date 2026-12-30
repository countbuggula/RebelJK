# RebelJK

RebelJK is an experimental tactical mission runner built from the OpenJK
engine family. Its intended role is to let an external strategy game launch
a first-person mission, then use the outcome in the larger campaign. The
engine reads a mission manifest, starts a local listen server, and writes a
result when the mission ends.

This is a specialized fork, not a general-purpose replacement for OpenJK or
DevoJK. OpenJK focuses on maintaining and improving the original game engine;
DevoJK builds on that lineage as a multiplayer client with Vulkan rendering
and DevoGI lighting. RebelJK inherits that technology but focuses on
data-driven, locally played missions and integration with a strategy game.
It uses the multiplayer engine and game modules for these missions; it does
not contain the original single-player `code/` tree.

## Status

RebelJK is a work in progress, not a complete standalone game or an integrated
strategy-game release. The current prototype includes:

- JSON manifest loading and atomic mission-result output.
- Player loadouts, mission insertion and extraction, and objective markers.
- Espionage, capture and escort, and sabotage objectives with a tactical HUD.
- Data-driven garrisons, patrols, alerts, reinforcements, and casualty tracking.
- The inherited Vulkan renderer, PBR materials, and DevoGI lighting.

Playable map and asset packs, additional mission content, and the external
strategy-game integration remain in development. Test fixtures in this
repository exercise the code and schemas; they are not complete playable
mission packs. Existing upstream multiplayer behavior and tools are inherited,
but their continued compatibility is not the primary project goal.

## Assets and mission flow

The code repository keeps game-specific content separate. Running a mission
requires legally obtained original game data, a compatible map and its
navigation data, and any required companion models and unit definitions.
Those assets and faction-specific mappings are supplied separately and are not
part of this repository. Ensure you have the rights needed to use or
redistribute any companion content.

The intended integration flow is:

1. The host writes a mission manifest describing the map, player, garrison,
   objectives, and runtime settings.
2. RebelJK starts the selected map and runs the mission locally.
3. RebelJK writes a JSON result for the host to consume.

For schemas, markers, implementation details, and the roadmap, see
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md). That document includes both
implemented behavior and planned work. [AGENTS.md](AGENTS.md) contains
contributor notes, build commands, standalone tests, and runtime caveats.

## Build and run

RebelJK uses CMake. For a Linux x86-64 development build, configure and install
the engine and matching modules together:

```sh
cmake -S . -B build-linux -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DBuildPortableVersion=ON \
  -DBuildMPRdVulkan=ON \
  -DBuildMPRdVanilla=OFF \
  -DBuildMPDed=OFF \
  -DBuildDiscordRichPresence=OFF \
  -DCMAKE_INSTALL_PREFIX=/tmp/rebeljk-dist
cmake --build build-linux -j "$(nproc)"
cmake --install build-linux
```

The build requires the usual CMake, C/C++, SDL2, image and compression
dependencies, plus `7za` for the runtime asset archive. Windows builds are
supported by the repository's [build workflow](.github/workflows/build.yml).
See [AGENTS.md](AGENTS.md) for prerequisites, test commands, and installation
details. Reinstall after rebuilding the engine or game modules to keep their
interfaces in sync.

With compatible external data and a manifest prepared, launch from the
installed engine directory, for example:

```sh
./eternaljk.x86_64 \
  +set fs_cdpath "<external-base-game-directory>" \
  +set mission_manifest "<absolute-path-to-manifest.json>" \
  +set mission_result "<absolute-path-to-result.json>"
```

Keep the installed engine directory as `fs_basepath`; set `fs_cdpath` to the
external game-data directory containing `base/`. For unbaked development maps, use
`+set r_devoGI_prebake 0` to avoid a potentially lengthy automatic bake.

## Lineage and acknowledgments

RebelJK is based on [DevoJK](https://github.com/DevoAG/DevoJK) by **Devoted**,
at its 0.1.60 baseline. DevoJK builds on
[JKSunny's EternalJK](https://github.com/JKSunny/EternalJK), which builds on
[EternalJK](https://github.com/eternalcodes/EternalJK),
[jaPRO](https://github.com/videoP/jaPRO), and
[OpenJK](https://github.com/JACoders/OpenJK). We are grateful to all of their
authors and contributors.

In particular, we retain the upstream project's thanks to:

- **[JKSunny](https://github.com/JKSunny)**, for the Vulkan renderer, PBR, and
  graphics improvements.
- **[ec-](https://github.com/ec-) and the
  [Quake3e](https://github.com/ec-/Quake3e) contributors**, along with
  [kennyalive's Quake-III-Arena-Kenny-Edition](https://github.com/kennyalive/Quake-III-Arena-Kenny-Edition)
  and [suijingfeng's vkQuake3](https://github.com/suijingfeng/vkQuake3), for
  the Vulkan renderer work that informed and underlies that renderer.
- **[eternal](https://github.com/eternalcodes)** and
  **[bucky](https://github.com/Bucky21659)**, for EternalJK and its development.
- **[loda](https://github.com/videoP)**, for jaPRO and its client-side features.
- **The OpenJK team**, including ensiform, Razish, xycaleth, eezstreet,
  mrwonko, and the many other contributors.
- **anti2**, for the upstream recommended PBR texture work.
- **redsaurus and [JKEnhanced](https://github.com/JKEnhanced/OpenJK)**, for
  visual-effects work.
- **The [q3map2](https://github.com/isRyven/map-compiler) authors**, id
  Software, ydnar, the NetRadiant team, Aciz, and ryven, for the compiler
  lineage used by DevoQ3Map2.
- **Raven Software and Activision**, for the original game and source release.

For the upstream release history, renderer details, and complete context, see
the [DevoJK 0.1.60 README](https://github.com/DevoAG/DevoJK/blob/ae2722ce/README.md)
and the inherited [manual](MANUAL.md). Their instructions and release claims
describe upstream, not necessarily this fork.

## License

RebelJK follows the upstream GPLv2 license; see [LICENSE.txt](LICENSE.txt).
The original source release notes are in [rv-readme.txt](rv-readme.txt).
Separate game data and companion assets have their own rights and terms.
