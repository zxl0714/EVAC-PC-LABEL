# Native Linux build

The native x86-64 package includes the launcher, game covers and the runtimes chosen at build time. Xbox 360 and PS4 community rankings and replays use libcurl (7.66 or later).

## Run

Extract the archive into a writable folder and open `EVAC PC LABEL`. Your old `evac-pc-label` shortcut still works.

Full releases from v0.11.0 check for updates. When a newer release is available, a red dot appears near the language selector. Click it and choose **Restart and update** once the download is ready. To turn off update checks, set `check_for_updates=false` under `[collection]` in the config file.

To upgrade from either v0.10.8 Linux test package, close the launcher and games, then extract the new archive into the folder that contains your existing `evac-pc-label`, replacing program files. If your old archive had a versioned outer folder, extract inside it. You can also update later releases this way.

Each folder under `game-data/` contains placement instructions. To play from another folder, open **Settings → Game data**, click **Choose…** beside the game and save your settings. To copy an unpacked game into its collection folder, select the game, open **Settings → Game data → More actions… → Copy into collection…** and select the source folder. The launcher verifies the copy and preserves any existing placement guides or X Arrange music. If two copies of a track differ, it reports the conflict and keeps the original files. Use **Launch game** to start. From a terminal, `"./EVAC PC LABEL" --game guwange` uses the same settings and saves. Use `--data-dir` or `--profile` to select a different location or save profile for one launch.

For an Xbox 360 disc ISO, select its game card and choose **Settings → Game data → More actions… → Import Xbox 360 disc image…**. For Guwange, unpack the ZIP or RAR first, then select **Import XBLA package…** and choose the content file inside. The launcher extracts and verifies the game in its collection folder. Right-click a game card and choose **Game data details** to see the data path, any missing files and, for Futari, the status of both add-ons.

For Futari, put optional Black Label and Ver 1.01 content under `game-data/futari/dlc/`. The game checks and mounts each add-on separately. For SaiDaiOuJou, place the supported disc TU 1.01 or its three extracted patches next to `default.xex`. The launcher prepares any missing patches and selects the matching runtime.

For DonPachi and DoDonPachi, install the program under **Details → Run with** or extract the author's Linux x64 release into `external/DonPachi-Recomp/` or `external/DoDonPachi-Recomp/`, keeping the folder from the archive or placing the executable next to `EVAC-Setup.txt`. Install the system SDL2 runtime. Select the folder holding your ROM ZIP in the launcher. [DonPachi releases](https://github.com/CapsLock4284/DonPachi-Recomp/releases) · [DoDonPachi releases](https://github.com/CapsLock4284/DoDonPachi-Recomp/releases).

Open **Details** to install or switch to the cerroverb builds of Futari and ESPGaluda II. The **Display** page lets each build opt into EVAC window and VSync settings. [External project registration](PROVIDERS.en.md) · [Save locations](SETTINGS.en.md#external-projects)

For the eandis edition of SaiDaiOuJou, install it under **Details → Run with** or extract the Linux amd64 release into `external/SDOJ-Recomp/`. Keep the included libraries beside the executable. Place TU 1.01 alongside your disc data in `game-data/sdoj/` and select **eandis** in **Details**. If the game window closes while its process is still running, the launcher offers to end it the next time you start a game or quit. [SDOJ-Recomp releases](https://github.com/eandis/SDOJ-Recomp/releases).

For PS4 games, select the extracted directory containing `eboot.bin` and `sce_sys/`, or choose **Settings → Game data → More actions… → Import PS4 PKG…**. Select the base PKG and optionally its matching update. Leave each passcode blank for the default of 32 zeros. The launcher verifies the combined data before placing it in the collection. The runtime verifies the data and prepares a cache on first launch. PS4 uses Vulkan for graphics. PS4 movies and the R-Type Final opening use the FFmpeg libraries included in `runtime/media/lib/`. Ketsui X Arrange uses the packaged Xbox audio decoder. If your build includes PS2 DaiOuJou, set up its game disc in the launcher. Death Label will then appear in PS4 DaiOuJou’s Direct Menu. Choose Quit from the in-game pause menu to return.

Use **Settings → Input** to set keyboard, controller and arcade-stick bindings for either player. Choose **All games** or **Current game**. Big Picture uses the global navigation bindings.

**Exit game** starts unbound. Assign a key, a button or a two-input combination to leave a game started from the desktop, Big Picture or the command line. For DonPachi Recomp, DoDonPachi Recomp and the eandis version of SaiDaiOuJou, this shortcut works while the game's X11 or XWayland window has focus. The two arcade games use their own menus for gameplay bindings.

For the four PS2 games, select the ISO or CHD image, or its containing folder. Use the Japanese disc for Ibara, ESPGaluda and DoDonPachi DaiOuJou, or the US disc for R-Type Final.

The launcher runs on X11 or Wayland. The package includes Qt, its display and image plugins, CJK fonts, libcurl and the media decoders used by the games. You can keep your distribution's version of FFmpeg.

Use an x86-64 Linux desktop with a working graphics driver, Vulkan and PulseAudio-compatible audio. Keep XWayland available for games that open an X11 window. The Ubuntu 24.04 build requires glibc 2.38 or later and libstdc++ with `GLIBCXX_3.4.32`. WSL 2 can use WSLg. Game logs are under `logs/<game-id>/`.

On a minimal Debian or Ubuntu install, a game may report that `libwayland-client.so.0` or `libwayland-egl.so.1` is missing even in an X11 session. Install those desktop libraries with `sudo apt install libwayland-client0 libwayland-egl1`, then start the game again.

Open **Settings → Feedback / Bug** and describe the issue. The latest available log is selected by default. You can change or remove it, attach a file and copy the report ID after submission.

## External providers

Open **Details** on Futari or ESPGaluda II. To install manually, extract the upstream Linux x64 release into `external/futari-linux/` or `external/espgaluda2-recomp/`. Both use their own saves. Select EVAC to restore the built-in runtime. Big Picture and CLI launches follow the saved choice. See the [registration guide and local manifest example](PROVIDERS.en.md).

## Build in Linux or WSL

From the source checkout, run `cmake --workflow --preset linux-public`. The [build guide](https://github.com/zxl0714/EVAC-PC-LABEL/blob/main/docs/BUILDING.md) lists dependencies and game data for a full build.

For a smaller build, configure the game selection first. For example, `cmake --preset linux-collection -DEVAC_LINUX_GAMES=ibara` selects Ibara. Separate multiple IDs with semicolons and quote the list. The five PS4 IDs are `ketsui`, `daioujou`, `esprade`, `feveron` and `garegga`.

To keep WSL build files on the Linux filesystem, configure with `-DEVAC_LINUX_WORK_DIR="$HOME/evac-build"`. The archive then appears under `$HOME/evac-build/collection/`. Set `-DEVAC_JOBS=2` to limit parallel compilation. Run the same workflow after changing these options.

When sharing a Windows Git checkout with WSL, Windows may have checked out text files with CRLF endings. If dependency verification reports those files as modified, run the build with the Windows checkout’s text conversion setting. For a checkout created with Git for Windows' default conversion, prefix the build command with `GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.autocrlf GIT_CONFIG_VALUE_0=input`. Source changes still fail verification.

Open `sourceUrl` in the package’s `release.json` for the source. Git builds record the commit and whether the checkout had local changes. Third-party licenses are included under `licenses/`.

## Xbox 360 power regression checks

[Renderer comparison and proposed experiments for issue #69 (Chinese)](LINUX_RENDERING.zh-CN.md)

Run these tests in a Linux checkout with CMake and Python 3.12 or newer. They exercise the guest timing math and probe a real, initially unloaded shared library. They do not need game data.

```sh
cmake -S . -B .local/linux-wait-tests -DBUILD_TESTING=ON -DCAVE_BUILD_LAUNCHER=OFF
cmake --build .local/linux-wait-tests -j2 --target evac_guest_video_timing evac_resident_library
ctest --test-dir .local/linux-wait-tests -R 'linux_(guest_video_timing|resident_library)' --output-on-failure
```

For gameplay comparisons rebuild the Linux ReXGlue SDK and the Xbox 360 runtimes from each revision. Changing only the launcher leaves the old GPU worker and timer in place. Select **EVAC** for both runs. Verify `precise_wait=1` in the new VIDEO_CLOCK log. Test with RenderDoc installed but detached, check that `/proc/<game-pid>/maps` lacks `librenderdoc.so`, then launch through RenderDoc separately to check capture.

Match the [issue #69](https://github.com/zxl0714/EVAC-PC-LABEL/issues/69) scenarios on battery at 1280×720 fullscreen with VSync off. Use identical data, controller route, display refresh, brightness, power limit and warmed shader caches. Alternate builds for at least two runs each. Measure ESPGaluda II Black Label stage 1 for 50 seconds and Futari Ver 1.5 Arcade stage 1 for 16 seconds. Record game-process CPU, GPU Commands and GPU VSync thread wakeups, system battery watts and frame-time percentiles. Check that game speed, original slowdown, audio, input response and shutdown remain intact. A VM can check launch behavior but cannot validate handheld battery draw.
