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
| PS2 | `espgaluda`, `ibara`, `daioujou-ps2`, `rtype-final` | Original disc ISO. Use the US or European disc for R-Type Final and Japanese discs for the other three. |

The public workflows list the included games at configure time and report each game skipped for missing build inputs. Reconfigure after adding data. A build with missing games produces a `-partial` archive. Its launcher shows which games were omitted, including when extracted over an older installation. Supplied inputs still go through the usual validation. Death Label in PS4 DaiOuJou also requires the PS2 DaiOuJou component.

## Windows x64

Install Git for Windows, Python 3.12, CMake 3.25 or later, and Visual Studio 2022 Build Tools with **Desktop development with C++** and the Windows SDK. Install Qt 6.4 or newer for MSVC x64 and set `CMAKE_PREFIX_PATH` to its kit directory, for example `$env:CMAKE_PREFIX_PATH = 'C:/Qt/6.8.3/msvc2022_64'`.

Run the following in PowerShell. Bootstrap installs the pinned toolchain on the first build. The Windows public package requires a clean Git working tree.

```powershell
cmake -P cmake/Bootstrap.cmake
$env:PATH = (Resolve-Path tools/apps/cmake/bin).Path + ';' + $env:PATH
cmake --workflow --preset windows-public
```

The ZIP is written to a new directory under `releases/`. Extract it and run `EVAC PC LABEL.exe`.

To build just the launcher, run `cmake --preset windows` followed by `cmake --build --preset windows`. This target works without game data.

For game files outside the checkout, set each path once before running the workflow, for example `cmake --preset windows "-DEVAC_DATA_futari=D:/Games/Futari"`.

To support both regions of R-Type Final in the same build, put one US ISO and one European ISO in the directory selected by `EVAC_DATA_rtype-final`. A single ISO builds only that region.

## Linux x86-64 (including WSL 2)

The Linux build requires CMake 3.25+, Python 3.12+ and Clang with C++23 `std::expected` support. On Ubuntu 24.04, use Clang 20 with the distribution's standard C++ library.

```sh
sudo apt update
sudo apt install build-essential git cmake ninja-build pkg-config python3 clang-20 lld-20 \
  qt6-base-dev qt6-wayland mono-devel fonts-noto-cjk libx11-xcb-dev libxss-dev xvfb xauth xdotool libvulkan-dev mesa-vulkan-drivers libasound2-dev libpulse-dev \
  libpipewire-0.3-dev libcurl4-openssl-dev libarchive-dev libgtk-3-dev libpng-dev libexpat1-dev zlib1g-dev nasm patchelf
```

If your game data is outside the checkout, run `export EVAC_GAME_DATA_ROOT="/path/to/game-data"` before the first build. This directory should contain the game ID folders.

```sh
cmake --workflow --preset linux-public
```

The workflow runs the tests and writes `EVAC-PC-LABEL-v<version>-linux-x64.tar.gz` to `out/linux-collection/collection/`. Extract it and run `"./EVAC PC LABEL"`. See the [Linux guide](LINUX.md) for runtime requirements.

To build just the launcher and PS4 DaiOuJou, select the game before running the workflow. Builds with PS4 games or R-Type Final download and build the pinned FFmpeg source on first use. PS4 game data is needed only when you play.

```sh
cmake --preset linux-collection -DEVAC_LINUX_GAMES=daioujou
cmake --workflow --preset linux-public
```

## Continuous integration

Pull requests and pushes to `main` compile the launcher and runtime code on Windows x64, Ubuntu 24.04 and Debian 13. Each platform runs launcher and runtime tests with synthetic inputs, including keyboard and stick bindings, virtual arcade-stick navigation and Xbox 360 DLC preparation and mounting. Windows and Ubuntu also build partial test packages with the five PS4 titles. Both extracted packages are checked for all 15 data folders, the installation guides and absence of player files. Windows opens its launcher from the ZIP contents. All three systems run the same offline user-service test inside the packaged PS4 executable. A separate Debian job extracts the Ubuntu archive, checks the game list, runs the packaged PS4 executable, opens Big Picture, and checks that launching an omitted title is refused. The workflows upload test artifacts. [Build workflow](../.github/workflows/build.yml)

To run the Linux CI runtime tests locally, install Weston in addition to the build dependencies above and run `cmake --build out/linux-collection --target runtime-checks`. The PS4 tests open real Vulkan windows on private X11 and Wayland displays.

Both packages record the Git commit and its source link in `release.json` when built from a checkout. Linux also records whether the checkout had local changes when packaged. Packaging verifies the bundled files against the manifest after extraction. Full release packages use the supported Xbox 360 and PS2 build inputs. Gameplay, DLC, audio, controllers and Steam Deck acceptance use real game data and devices. [Release test baseline](RELEASE_TEST_BASELINE.md)
