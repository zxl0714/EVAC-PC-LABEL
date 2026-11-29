# Native Linux build

The native x86-64 package includes the GTK launcher and the game runtimes chosen at build time. The launcher lists the installed titles. Xbox 360 and PS4 community rankings and replays use the system libcurl (7.66 or later).

## Run

For a new installation, create a writable folder and extract the archive into it. To update, close the launcher and all running games, then extract the new archive into the folder containing `evac-pc-label`, replacing existing files. This preserves your settings, saves, game data and installed external games.

Run `./evac-pc-label`, choose **Game data…**, select the chosen game’s data directory and select **Launch game**. The launcher remembers the directory in `user-data/config.ini`. From a terminal, `./evac-pc-label --game guwange` starts the same game with the same settings and saves.

For Futari, put optional Black Label and Ver 1.01 content under `game-data/futari/dlc/`. The game checks and mounts each add-on separately. For SaiDaiOuJou, place the supported disc TU 1.01 or its three extracted patches next to `default.xex`. The launcher prepares any missing patches and selects the matching runtime.

For DonPachi and DoDonPachi, extract the author's Linux x64 release into `external/DonPachi-Recomp/` or `external/DoDonPachi-Recomp/`, with the executable next to `EVAC-Setup.txt`. Install the system SDL2 runtime. Select the folder holding your ROM ZIP in the launcher. [DonPachi releases](https://github.com/CapsLock4284/DonPachi-Recomp/releases) · [DoDonPachi releases](https://github.com/CapsLock4284/DoDonPachi-Recomp/releases).

For PS4 games, select the extracted game directory containing `eboot.bin` and `sce_sys/`. The runtime verifies the supported data and prepares a cache on first launch. PS4 uses Vulkan for graphics and the system FFmpeg libraries for movies. Ketsui X Arrange uses the packaged Xbox audio decoder. The PS4 DaiOuJou menu integration for the optional PS2 Death Label mode is currently available on Windows.

For the four PS2 games, select the folder containing the supported disc image. Use the Japanese disc for Ibara, ESPGaluda and DoDonPachi DaiOuJou, or the US disc for R-Type Final. R-Type Final also uses the system FFmpeg libraries for its movies (libavcodec, libavutil and libswscale).

Use a working X11 or XWayland display, Vulkan driver, GTK 3 and a PulseAudio-compatible output. Xbox 360 and PS4 games require libcurl. WSL 2 can use WSLg. Rendering speed depends on the Vulkan device available to the Linux distribution. Game logs are under `logs/<game-id>/`.

The v0.10.8 x86-64 test package built on Ubuntu 24.04 requires glibc 2.38 or later and a libstdc++ that provides `GLIBCXX_3.4.32`. All five PS4 titles load the FFmpeg 6 shared libraries at startup. If the loader reports a missing `libavformat.so.60`, check `ldd runtime/ps4/evac-ps4` from the extracted folder. On Ubuntu 24.04 the runtime packages are `libavformat60 libavcodec60 libavutil58 libswscale7 libswresample4`. R-Type Final uses the codec, utility and scaling libraries from the same set.

## Build in Linux or WSL

From the source checkout, run `cmake --workflow --preset linux-public`. The [build guide](https://github.com/zxl0714/EVAC-PC-LABEL/blob/main/docs/BUILDING.md) lists dependencies and game data for a full build.

For a smaller build, configure the game selection first. For example, `cmake --preset linux-collection -DEVAC_LINUX_GAMES=ibara` selects Ibara. Separate multiple IDs with semicolons and quote the list. The five PS4 IDs are `ketsui`, `daioujou`, `esprade`, `feveron` and `garegga`.

To keep WSL build files on the Linux filesystem, configure with `-DEVAC_LINUX_WORK_DIR="$HOME/evac-build"`. The archive then appears under `$HOME/evac-build/collection/`. Set `-DEVAC_JOBS=2` to limit parallel compilation. Run the same workflow after changing these options.

When sharing a Windows Git checkout with WSL, Windows may have checked out text files with CRLF endings. If dependency verification reports those files as modified, run the build with the Windows checkout’s text conversion setting. For a checkout created with Git for Windows' default conversion, prefix the build command with `GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.autocrlf GIT_CONFIG_VALUE_0=input`. Source changes still fail verification.

Source and credits are available in the [EVAC-PC-LABEL repository](https://github.com/zxl0714/EVAC-PC-LABEL). Third-party licenses are included under `licenses/`.
