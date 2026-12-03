<!-- FableAi: Rewritten as one description of the project as it is now. The earlier
     README mixed current facts with per-version history; that history is in git. -->
# Uberhar

<img src="docs/assets/uberhar-logo.svg" alt="Uberhar Emulator" width="640">

Uberhar is a Nintendo 3DS emulator for **64-bit ARM Android devices**, rendering
with **Vulkan**. It began as a fork of [Azahar](https://github.com/azahar-emu/azahar)
and is developed as a single Android codebase: the desktop, libretro, Windows and
macOS parts of Azahar are not part of this project.

Its focus is smoother first playthroughs of demanding games: fewer shader
compilation hitches without a prebuilt cache, complete graphics (no skipped draws),
and CPU work spread usefully across cores.

[Download releases](https://github.com/RegiRex/uberhar/releases) ·
[Report an issue](https://github.com/RegiRex/uberhar/issues)

## Rendering modes

The guest CPU always runs on the host CPU. The modes differ in where guest graphics
work runs. Choose one in **Settings > Graphics** and restart the game afterwards.

| Mode | Where graphics work runs |
| --- | --- |
| **Native** | Guest vertex shaders run on the CPU (with worker threads where the work is independent); Vulkan rasterizes and shades fragments. |
| **Combo** | As Native, but eligible draws may run their vertex shader on the GPU when that pipeline is already compiled. |
| **Custom** | The inherited graphics settings, without preset behavior. This is the default. |

"Native" names the mode, not 1x resolution. First-use shader compilation can still
pause in every mode.

## Install

1. Download the ARM64 APK from the releases page and install it on a device running
   Android 10 or newer with a working Vulkan driver.
2. Select a data folder: an empty one for a fresh start, or an existing Azahar or
   Uberhar folder to keep its saves and installed titles (the app asks once before
   sharing a folder that already has data). The app ID is `org.uberhar.uberhar_emu`,
   so it installs next to Azahar; do not run both on the same folder at once.

Hardware targets: the Retroid Pocket Duo class (eight cores, 8 GB) is the planning
baseline and the AYN Thor is the main test device. These are development targets,
not a performance guarantee.

## Build

```sh
git clone --recurse-submodules https://github.com/RegiRex/uberhar.git
cd uberhar/src/android
./gradlew -PuberharArm64Only=true assembleUberharRelease
```

This needs JDK 17, Android SDK platform 35, NDK 27.3.13750724 and CMake 3.30.
The same code also configures as a plain Linux CMake project
(`-DENABLE_TESTS=ON`), which exists only to compile and run the
C++ tests; there is no desktop frontend.

| Workflow | What it does |
| --- | --- |
| [uberhar-alpha.yml](.github/workflows/uberhar-alpha.yml) | Release build of `uberhar/hybrid-shaders`: signed with the release key, validated and published. |
| [uberhar-shaders.yml](.github/workflows/uberhar-shaders.yml) | Host checks of shader generation and renderer logic, required by the release build. |
| [uberhar-branch.yml](.github/workflows/uberhar-branch.yml) | Builds a working branch as a separate app (`org.uberhar.uberhar_emu.<name>`) with its own signing key, so it installs next to the main app. Never publishes. |

More detail: [technical overview](UBERHAR.md), [diagnostic log format](docs/UBERHAR_DIAGNOSTICS.md),
[per-game settings](docs/UBERHAR_PER_GAME_SETTINGS.md), [release signing](docs/UBERHAR_OFFLINE_SIGNING.md).

## License

GPL-2.0-or-later for code inherited from Citra and Azahar (see `license.txt`);
files state their own terms. Uberhar is not affiliated with Nintendo or with the
Azahar project, and does not include or condone obtaining games you do not own.
