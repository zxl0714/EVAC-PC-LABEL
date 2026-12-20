<p align="center">
  <img src="launcher/branding/evac-logo.png" width="260" alt="EVAC PC LABEL">
</p>

<p align="center">
  <a href="README.zh-CN.md">简体中文</a> · <a href="README.md">English</a>
</p>

EVAC PC LABEL is an open-source project that ports classic shooters to PC with a unified launcher and play experience. Xbox 360 and PS2 titles use static recompilation. PS4 titles execute their original x86-64 code through a dedicated runtime, with CPU instruction translation where needed.

<p align="center">
  <a href="https://github.com/zxl0714/EVAC-PC-LABEL/releases/latest"><strong>Downloads</strong></a> ·
  <a href="docs/GAME_DATA.en.md">Game data</a> ·
  <a href="docs/SETTINGS.en.md">Settings & controls</a> ·
  <a href="docs/RELEASE_NOTES_v0.11.3.md#english">v0.11.3 release notes</a>
</p>

<p align="center">
  <a href="docs/images/launcher.png"><img src="docs/images/launcher.png" width="640" alt="EVAC PC LABEL launcher showing fifteen games in a cover grid"></a>
</p>

## Latency and performance

Test PC: i7-13700KF and RTX 4080. Latency is an estimated average in milliseconds. CPU usage is in equivalent logical cores. All three platforms use the defaults under `[display]` in `user-data/config.ini`: `vsync = false` and `reflex = auto`. Supported NVIDIA GPUs enable Reflex automatically.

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

Latency runs from input reaching the PC to the Windows display event. Device reporting and monitor response add time. [Test conditions and methods →](docs/PERFORMANCE.en.md)

## Supported games

| Platform | Games |
| --- | --- |
| Xbox 360 | [Mushihimesama Futari](docs/GAME_DATA.en.md#futari) · [ESPGaluda II](docs/GAME_DATA.en.md#espgaluda2) · [DoDonPachi SaiDaiOuJou](docs/GAME_DATA.en.md#sdoj) (also available as [SDOJ-Recomp by eandis](https://github.com/eandis/SDOJ-Recomp)) · [Guwange](docs/GAME_DATA.en.md#guwange) |
| PS4 | [Ketsui Deathtiny](docs/GAME_DATA.en.md#ketsui) · [DaiOuJou Re:Incarnation](docs/GAME_DATA.en.md#daioujou) · [ESP Ra.De. Ψ](docs/GAME_DATA.en.md#esprade) · [Dangun Feveron](docs/GAME_DATA.en.md#feveron) · [Battle Garegga Rev.2016](docs/GAME_DATA.en.md#garegga) |
| PS2 | [ESPGaluda](docs/GAME_DATA.en.md#espgaluda) · [Ibara](docs/GAME_DATA.en.md#ibara) · [DaiOuJou (PS2)](docs/GAME_DATA.en.md#daioujou-ps2) · [R-Type Final](docs/GAME_DATA.en.md#rtype-final) |
| Arcade | [DonPachi](docs/GAME_DATA.en.md#donpachi) ([DonPachi Recomp by CapsLock4284](https://github.com/CapsLock4284/DonPachi-Recomp)) · [DoDonPachi](docs/GAME_DATA.en.md#dodonpachi) ([DoDonPachi Recomp by CapsLock4284](https://github.com/CapsLock4284/DoDonPachi-Recomp)) · [ESP Ra.De.](docs/GAME_DATA.en.md#esprade-arcade) ([ESP Ra.De. Recomp by CapsLock4284](https://github.com/CapsLock4284/ESPRaDe-Recomp)) |

Select a title for supported versions, extraction steps and folder examples. Prepare data only for the games you want to play.

## Getting started

On Windows x64, Xbox 360 games use Direct3D 12 or Vulkan. On Linux x86-64 they use Vulkan. PS4 and PS2 games require Vulkan 1.3. [Linux system requirements](docs/LINUX.md#run)

1. **Download and extract** the `-win-x64.zip` for Windows or the `-linux-x64.tar.gz` for Linux. The [release page](https://github.com/zxl0714/EVAC-PC-LABEL/releases/latest) lists SHA-256 checksums. Supply your own game data.
2. **Open the launcher** (`EVAC PC LABEL.exe` on Windows or `EVAC PC LABEL` on Linux). Open **Settings → Game data**, select an EVAC root or its `game-data` folder, then save. You can also choose separate paths for individual games and supported projects. Choose the extracted game folder for Xbox 360 or PS4. For PS2, choose **Choose disc image…** and select an ISO or CHD.
3. **Click Launch game.** The launcher verifies the data and prepares runtime files on first launch. Later launches and updates reuse verification results for unchanged files.

The Windows package also includes `Launch.bat`, `tools/Extract-Xbox360.exe` for Xbox 360 ISOs and `tools/Extract-PS4.exe` for PS4 PKGs. The Linux launcher imports these formats from **Settings → Game data → More actions**. [Folders, XBLA packages and DLC](docs/GAME_DATA.en.md)

### Builds and community

Open **Details** on a game card to install, update or select a build. A red dot marks an update for the selected build. Green marks an update for another installed build. **System Tips** tabs switch guides without changing the build. Open **Leaderboard** to browse scores and download recordings. **Saved replays** works offline and can verify downloaded files.

Register a Windows or Linux project in `user-data/providers.json`. To discover published projects, use **Settings → Community → Refresh catalogue**, then restart. Catalogue updates install no software. [Registration guide](docs/PROVIDERS.en.md)

### Command-line launch

To launch Mushihimesama Futari from the collection folder, use PowerShell on Windows:

```powershell
& '.\EVAC PC LABEL.exe' --game futari
```

On Linux, run `"./EVAC PC LABEL" --game futari`.

Change the game ID to launch another title. Games use the same data and saves as when launched from the app. [Game IDs and optional arguments](docs/CLI.en.md)

## Settings and saves

Open **Details** on a game card to install, update or select a build. The external link icon opens the project page. In the guide, choose an edition and then a mode to see scoring and extra life rules. Browsing the guide leaves your launch selection unchanged. The launcher remembers your choice for each game. A red dot marks an update for the selected build. A green dot marks an update for another installed build. Settings → Backups includes recognized external saves and can share folders across compatible SDK-enabled builds.

Use the globe to change language and the gear to open settings. **Display** includes fullscreen, resolution and per-game overrides. **Input** manages keyboard, gamepad and arcade stick bindings. Edit your nickname in the header.

- **Controls:** arrow keys for movement, `Z / X / C / V` for the four controller face buttons, and `Enter` for Start. [All controls and special modes →](docs/SETTINGS.en.md#launcher-and-controls)
- **Radeon users** can try Anti-Lag 2 by setting `amd_anti_lag = true` under `[display]`. The standard package defaults to off. [Settings](docs/SETTINGS.en.md#amd-radeon-anti-lag-2)
- **Low-latency settings:** [NEO](docs/SETTINGS.en.md#neo-mode) · [SDOJ Frame Delay](docs/SETTINGS.en.md#sdoj-frame-delay) · [G2 Frame Delay](docs/SETTINGS.en.md#g2-frame-delay)
- **Community leaderboards:** enabled by default, with no registration. Change `Player` to your own nickname before playing. [Rankings and replays →](docs/SETTINGS.en.md#community-leaderboards)
- To import a [PS2 memory card save](docs/GAME_DATA.en.md#ps2-games), select the game, choose **Settings → Game data → More actions → Import memory card save…**, then select a `.psu` file for the same game and region. Load the save from the in-game menu.
- **Updates and backups:** click the red dot in the launcher and choose **Restart and update**. To upgrade from a v0.10.8 Linux test build, close the launcher and games, then extract the new archive into the folder containing `evac-pc-label`. Back up the entire `user-data/` folder for settings, saves and replays. [Update options →](docs/SETTINGS.en.md#updating-and-backups)

## Troubleshooting

Open **Settings → Feedback / Bug** and describe the problem. The latest log is selected when available. You may remove it or attach a file. Include the resulting report ID in a [GitHub issue](https://github.com/zxl0714/EVAC-PC-LABEL/issues), with screenshots for visual problems.

Logs can also be uploaded when a game cannot start. **Details** shows missing data or runtime components and how to restore them. [Game data and version checks](docs/GAME_DATA.en.md#troubleshooting) · [Vulkan startup errors on Windows](docs/SETTINGS.en.md#diagnose-vulkan-startup-on-windows)

To share a file for troubleshooting, select the game and click **Upload file**. You can add a note and copy the report ID when the upload finishes.

## Development and credits

[Build from source on Windows or Linux](docs/BUILDING.md) · [Run on Linux](docs/LINUX.md)

[Developer notes (Chinese)](FOR_AGENT.md) · [Contributor instructions](AGENTS.md) · [Implementation plan (Chinese)](docs/IMPLEMENTATION_PLAN.md)

Building a recomp? [Register a project](docs/PROVIDERS.en.md) · [Community SDK](docs/COMMUNITY_SDK.en.md) · [Connect it to EVAC-PC-LABEL through the community HTTP API](docs/COMMUNITY_INTEGRATION.md).

Built on [ReXGlue](https://github.com/rexglue/rexglue-sdk) and [Xenia](https://github.com/xenia-project/xenia) components, graphics code derived from [shadPS4](https://github.com/shadps4-emu/shadPS4), [PS2Recomp](https://github.com/ran-j/PS2Recomp), [paraLLEl-GS](https://github.com/Arntzen-software/parallel-gs), [SDL](https://github.com/libsdl-org/SDL) and other open-source work. [Source origins](docs/SOURCE_ORIGINS.json) · [ReXGlue license](third_party/rexglue/LICENSE) · [PS4 notices](third_party/ps4/THIRD_PARTY_NOTICES.txt) · [PS2 notices](third_party/ps2/THIRD_PARTY_NOTICES.txt) · [Artwork sources](launcher/artwork.json)

Components retain their respective licenses. Release packages include `licenses/` and `SOURCE.txt` with corresponding source and build information.

### Local releases and backups

Drop a trusted third-party release archive on the library to install it offline. Settings → Backups can roll back external programs, or save and restore EVAC profiles, settings and downloaded replays together. See [Backups](docs/SETTINGS.en.md#backups-and-local-releases) and [Provider registration](docs/PROVIDERS.en.md) for compatible formats, System Tips and community integration.
