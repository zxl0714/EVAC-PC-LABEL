<p align="center">
  <img src="launcher/branding/evac-logo.png" width="220" alt="EVAC PC LABEL">
</p>

<p align="center">
  <a href="README.md">English</a> · <a href="README.zh-CN.md">简体中文</a>
</p>

EVAC PC LABEL is an open-source project that brings classic shoot ’em ups to PC. Play 16 releases from Xbox 360, PS4, PS2 and the arcade through one launcher. **Game data is not included.** You only need files for the games you want to play.

<p align="center">
  <strong>Download v0.12.1</strong> ·
  <a href="https://github.com/zxl0714/EVAC-PC-LABEL/releases/download/v0.12.1/EVAC-PC-LABEL-v0.12.1-win-x64.zip">Windows x64 (ZIP)</a> ·
  <a href="https://github.com/zxl0714/EVAC-PC-LABEL/releases/download/v0.12.1/EVAC-PC-LABEL-v0.12.1-linux-x64.tar.gz">Linux x64 (experimental, tar.gz)</a> ·
  <a href="docs/RELEASE_NOTES_v0.12.1.md#english">Release notes</a>
</p>

<p align="center">
  <a href="#getting-started">Quick start</a> ·
  <a href="#supported-games">Games &amp; data files</a> ·
  <a href="#updating">Updating</a> ·
  <a href="#troubleshooting">Troubleshooting</a> ·
  <a href="#launcher">Launcher</a> ·
  <a href="#latency-and-performance">Latency tests</a>
</p>

## Getting started

1. Extract the archive to a writable folder. Open `EVAC PC LABEL.exe` on Windows or `EVAC PC LABEL` on Linux.
2. [Check your game’s edition and files](#supported-games). Click the gear at the top right and open **Game data**. Choose your game folder, disc image or ROM ZIP, then click **Save settings**. For arcade games, install the matching Recomp under **Details → Run with**.
3. Click **Launch game**. The first launch takes longer while EVAC verifies and prepares your files.

<p align="center">
  <a href="docs/images/launcher.png"><img src="docs/images/launcher.png" width="720" alt="All 16 games in the library, with the EVAC version selector on DoDonPachi SaiDaiOuJou"></a><br>
  <em><a href="#launcher">All 16 games in the launcher</a> · Click the version name at the bottom left of a card to switch builds.</em>
</p>

## Supported games

Select a title to check the supported editions, filenames and folder layout.

| Platform | Files you need | Games |
| --- | --- | --- |
| Xbox 360 | Extracted folder containing `default.xex` | [Mushihimesama Futari](docs/GAME_DATA.en.md#futari) · [ESPGaluda II](docs/GAME_DATA.en.md#espgaluda2) · [DoDonPachi SaiDaiOuJou](docs/GAME_DATA.en.md#sdoj) ([SDOJ-Recomp by eandis](https://github.com/eandis/SDOJ-Recomp)) · [Guwange](docs/GAME_DATA.en.md#guwange) ([play in Japanese](docs/SETTINGS.en.md#guwange-language)) |
| PS4 | Extracted folder containing `eboot.bin` and `sce_sys/` | [Ketsui Deathtiny](docs/GAME_DATA.en.md#ketsui) · [DaiOuJou Re:Incarnation](docs/GAME_DATA.en.md#daioujou) · [ESP Ra.De. Ψ](docs/GAME_DATA.en.md#esprade) · [Dangun Feveron](docs/GAME_DATA.en.md#feveron) · [Battle Garegga Rev.2016](docs/GAME_DATA.en.md#garegga) |
| PS2 | ISO or CHD disc image | [ESPGaluda](docs/GAME_DATA.en.md#espgaluda) · [Ibara](docs/GAME_DATA.en.md#ibara) · [DaiOuJou (PS2)](docs/GAME_DATA.en.md#daioujou-ps2) · [R-Type Final](docs/GAME_DATA.en.md#rtype-final) |
| Arcade | ROM ZIP and matching Recomp program | [DonPachi](docs/GAME_DATA.en.md#donpachi) ([DonPachi Recomp by CapsLock4284](https://github.com/CapsLock4284/DonPachi-Recomp)) · [DoDonPachi](docs/GAME_DATA.en.md#dodonpachi) ([DoDonPachi Recomp by CapsLock4284](https://github.com/CapsLock4284/DoDonPachi-Recomp)) · [ESP Ra.De.](docs/GAME_DATA.en.md#esprade-arcade) ([ESP Ra.De. Recomp by CapsLock4284](https://github.com/CapsLock4284/ESPRaDe-Recomp)) |

You can also put the files in `game-data/<game ID>/` and press `F5` in the launcher. For example, place Futari’s `default.xex` and `media/` directly in `game-data/futari/`.

On Windows, use `tools/Extract-Xbox360.exe` for Xbox 360 ISOs, `tools/Extract-XBLA.exe` for XBLA packages and `tools/Extract-PS4.exe` for PS4 PKGs. On Linux, select the game and open **Settings → Game data → More actions…**. [Extraction and DLC guide](docs/GAME_DATA.en.md)

PS2 and PS4 games require Vulkan 1.3. Xbox 360 games use Direct3D 12 or Vulkan on Windows and Vulkan on Linux. [Linux requirements](docs/LINUX.md#run)

## Settings and saves

- **Controls** · Use the arrow keys to move, `Z` / `X` / `C` / `V` for the face buttons and `Enter` for Start. Open **Settings → Input** to remap your keyboard, controller or arcade stick. [Controls and game-specific options](docs/SETTINGS.en.md#launcher-and-controls)
- **PS2 saves** · Press `F5` in a game to open the save state menu. To import a memory card save, select the game, then open **Settings → Game data → More actions… → Import memory card save…**. Choose a `.psu` for the same game and region, then load it from the game’s own menu.
- **Community scores** · Change `Player` to a distinctive nickname and save it before playing. Supported games use the in-game leaderboard and replay menus. Online features are on by default and require no account. [How scores and replays are shared](docs/SETTINGS.en.md#community-leaderboards)

### Controller options

- **Solo · Auto 1P** keeps one logical player. Map each controller or arcade stick to the same in-game actions in Input, then press a button or move a stick to take over 1P. The first two devices are monitored. Devices with the same SDL GUID share a mapping. Restore default ports for local multiplayer.
- In **Input**, choose your controller and bind **Hold to use the left stick as the right stick** to a spare button. Hold it while moving the D-pad or left stick. Clear the binding to turn it off. The launcher keeps your regular controller mapping.
- In built-in Xbox 360 games, **Xbox Guide** on the 1P keyboard (F10 by default) or a mapped controller button sends the console system UI open/close notification. Press the same key again to close it. Each game decides whether to pause. If Windows captures Guide, use the keyboard binding.

Solo mode and the stick modifier default to off. Keyboard Guide uses `xbox_guide` in `[shortcuts]`. Set its value to `none` to disable it. External runtimes manage their own input.

## Updating

When a red dot appears at the top right, click it and choose **Restart and update** once the download finishes.

To update manually, close the launcher and all games. Back up `user-data/`, then extract the [latest release](https://github.com/zxl0714/EVAC-PC-LABEL/releases/latest) into the folder containing your current launcher. Replace matching files and keep the existing `game-data/` and `user-data/` folders.

## Troubleshooting

If a game won’t launch, [check the expected files and version](docs/GAME_DATA.en.md#troubleshooting) or [diagnose Vulkan startup on Windows](docs/SETTINGS.en.md#diagnose-vulkan-startup-on-windows).

Select the affected game and open **Settings → Feedback / Bug**. Describe what happened and send the report. Include the report ID, game mode and steps to reproduce in a [GitHub issue](https://github.com/zxl0714/EVAC-PC-LABEL/issues).

## Launcher

| [Details on a game card](docs/images/launcher-details.png) | [Settings → Game data](docs/images/launcher-data.png) |
| --- | --- |
| [![SaiDaiOuJou showing EVAC, eandis, System Tips and Leaderboard](docs/images/launcher-details.png)](docs/images/launcher-details.png) | [![The game data root and separate paths for games and DLC](docs/images/launcher-data.png)](docs/images/launcher-data.png) |

- **Switch versions.** Click **EVAC** or **eandis** at the bottom left of the SaiDaiOuJou card to open **Run with**. Click **Install** if needed, then **Select** beside **eandis/SDOJ-Recomp**. You can also switch via **Details → Run with**. The launcher remembers your choice.
- **Leaderboard** lets you browse scores and download replays. Under **Saved replays**, you can verify a file’s SHA-256 offline. On Windows, select **EVAC** to play supported SaiDaiOuJou replays.
- Click the gear at the top right to open **Settings**. In **Game data**, choose an existing `game-data` folder or set a separate path for one game. Click **Save settings**. You’ll also find **Input** and **Display** here.
- Open [Backups](docs/SETTINGS.en.md#backups-and-local-releases) to save your profiles, settings and downloaded replays together. To install a third-party build offline, drag its release archive onto the library. You can roll back to the previous build in **Backups**.
- On Linux you can also select cerroverb’s [Futari](https://github.com/cerroverb/futari-linux) and [ESPGaluda II](https://github.com/cerroverb/espgaluda2-recomp) builds. [External project settings](docs/SETTINGS.en.md#external-projects)

## Latency and performance

[NEO mode](docs/SETTINGS.en.md#neo-mode) · [SDOJ Frame Delay](docs/SETTINGS.en.md#sdoj-frame-delay) · [G2 Frame Delay](docs/SETTINGS.en.md#g2-frame-delay) · [AMD Anti-Lag 2](docs/SETTINGS.en.md#amd-radeon-anti-lag-2) · [Test methodology](docs/PERFORMANCE.en.md)

<details>
<summary>Compare input latency and CPU use with Xenia, shadPS4 and PCSX2</summary>

We tested on an i7-13700KF and RTX 4080. Latency is the estimated average in milliseconds from input reaching the PC to the Windows display event. Device polling and monitor response add time. CPU use is in equivalent logical cores. We used the default `vsync = false` and `reflex = auto` settings. Reflex turns on automatically on supported NVIDIA GPUs.

**Xbox 360**

Select 0V in Futari’s in-game menu. ESPGaluda II, SaiDaiOuJou and Guwange default to 0V (`frame_delay = 0`). [Xenia](https://github.com/xenia-project/xenia) uses the original timing. [Futari’s 0V menu path](docs/SETTINGS.en.md#futari-guwange-and-nvidia-reflex)

| Game | Port latency | Xenia latency | Port CPU | Xenia CPU |
| --- | ---: | ---: | ---: | ---: |
| Mushihimesama Futari | 10 | 36 | 0.07 | 1.28 |
| ESPGaluda II | 12 | 51 | 0.35 | 1.43 |
| DoDonPachi SaiDaiOuJou | 13 | 69 | 0.37 | 3.48 |
| Guwange | 13 | 66 | 0.29 | 3.13 |

**PS4** · All five games use the default NEO mode (`neo = true`).

| Game | Port latency | [shadPS4](https://github.com/shadps4-emu/shadPS4) latency | Port CPU | shadPS4 CPU |
| --- | ---: | ---: | ---: | ---: |
| Ketsui | 16 | 55 | 0.32 | 0.62 |
| DaiOuJou | 15 | 55 | 0.30 | 0.34 |
| ESP Ra.De. | 20 | 46 | 0.43 | 0.62 |
| Dangun Feveron | 17 | 46 | 0.36 | 0.66 |
| Battle Garegga | 16 | 46 | 0.35 | 0.62 |

**PS2**

| Game | Port latency | [PCSX2](https://github.com/PCSX2/pcsx2) latency | Port CPU | PCSX2 CPU |
| --- | ---: | ---: | ---: | ---: |
| ESPGaluda | 18 | 43 | 0.28 | 0.25 |
| Ibara | 18 | 43 | 0.38 | 0.27 |
| DaiOuJou (PS2) | 17 | 26 | 0.26 | 0.54 |

</details>

## Development and credits

The Xbox 360 and PS2 ports use static recompilation. A dedicated PS4 runtime executes the original x86-64 code and translates CPU instructions where needed.

[Build on Windows or Linux](docs/BUILDING.md) · [Run on Linux](docs/LINUX.md) · [Launch from the command line](docs/CLI.en.md)

[Developer notes (Chinese)](FOR_AGENT.md) · [Contributor instructions](AGENTS.md) · [Implementation plan (Chinese)](docs/IMPLEMENTATION_PLAN.md)

Building a recomp? [Register a project](docs/PROVIDERS.en.md) · [Community SDK](docs/COMMUNITY_SDK.en.md) · [Connect it to EVAC-PC-LABEL through the community HTTP API](docs/COMMUNITY_INTEGRATION.md).

Built on [ReXGlue](https://github.com/rexglue/rexglue-sdk) and [Xenia](https://github.com/xenia-project/xenia) components, graphics code derived from [shadPS4](https://github.com/shadps4-emu/shadPS4), [PS2Recomp](https://github.com/ran-j/PS2Recomp), [paraLLEl-GS](https://github.com/Arntzen-software/parallel-gs), [SDL](https://github.com/libsdl-org/SDL) and other open-source work. [Source origins](docs/SOURCE_ORIGINS.json) · [ReXGlue license](third_party/rexglue/LICENSE) · [PS4 notices](third_party/ps4/THIRD_PARTY_NOTICES.txt) · [PS2 notices](third_party/ps2/THIRD_PARTY_NOTICES.txt) · [Artwork sources](launcher/artwork.json)

Components retain their respective licenses. Release packages include `licenses/` and `SOURCE.txt` with corresponding source and build information.
