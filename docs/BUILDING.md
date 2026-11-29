# Building EVAC PC LABEL

Clone the repository with its submodules and run the commands below from the repository root.

```sh
git clone --recurse-submodules https://github.com/zxl0714/EVAC-PC-LABEL.git
cd EVAC-PC-LABEL
```

A full build generates native code from the following game data. Put each game's files under `game-data/<id>/`. The PS4 runtime builds from source and reads game data at launch. See the [game data guide](GAME_DATA.en.md) for supported versions.

| Platform | Game directory IDs | Build input |
| --- | --- | --- |
| Xbox 360 | `futari`, `espgaluda2`, `sdoj`, `guwange` | Extracted game files with `default.xex` at the top level. For `sdoj`, include the disc TU 1.01 file or its three extracted patches. |
| PS2 | `espgaluda`, `ibara`, `daioujou-ps2`, `rtype-final` | Original disc ISO. Use the US disc for R-Type Final and Japanese discs for the other three. |

## Windows x64

Install Git for Windows, Python 3.12, CMake 3.25 or later, and Visual Studio 2022 Build Tools with **Desktop development with C++** and the Windows SDK.

Run the following in PowerShell. Bootstrap installs the pinned toolchain on the first build. The Windows public package requires a clean Git working tree.

```powershell
cmake -P cmake/Bootstrap.cmake
$env:PATH = (Resolve-Path tools/apps/cmake/bin).Path + ';' + $env:PATH
cmake --workflow --preset windows-public
```

The ZIP is written to a new directory under `releases/`. Extract it and run `EVAC PC LABEL.exe`.

To build just the launcher, run `cmake --preset windows` followed by `cmake --build --preset windows`. This target works without game data.

For game files outside the checkout, set each path once before running the workflow, for example `cmake --preset windows "-DEVAC_DATA_futari=D:/Games/Futari"`.

## Linux x86-64 (including WSL 2)

The Linux build requires CMake 3.25+, Python 3.12+ and Clang 18+ with a C++23 standard library. On Ubuntu 24.04, install the following packages.

```sh
sudo apt update
sudo apt install build-essential git cmake ninja-build pkg-config python3 clang-20 lld-20 \
  libgtk-3-dev libx11-xcb-dev libxss-dev libvulkan-dev mesa-vulkan-drivers libasound2-dev libpulse-dev \
  libpipewire-0.3-dev libcurl4-openssl-dev libexpat1-dev zlib1g-dev \
  libavformat-dev libavcodec-dev libavutil-dev libswscale-dev libswresample-dev
```

If your game data is outside the checkout, run `export EVAC_GAME_DATA_ROOT="/path/to/game-data"` before the first build. This directory should contain the game ID folders.

```sh
cmake --workflow --preset linux-public
```

The workflow runs the tests and writes `EVAC-PC-LABEL-v<version>-linux-x64.tar.gz` to `out/linux-collection/collection/`. Extract it and run `./evac-pc-label`. See the [Linux guide](LINUX.md) for runtime requirements.

To build just the launcher and PS4 DaiOuJou, select the game before running the workflow. This build uses the FFmpeg development libraries found by `pkg-config`. The game data is needed only when you play.

```sh
cmake --preset linux-collection -DEVAC_LINUX_GAMES=daioujou
cmake --workflow --preset linux-public
```
