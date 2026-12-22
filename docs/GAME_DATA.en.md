# Game data guide

[简体中文](GAME_DATA.md) | [English](GAME_DATA.en.md)

Open **Settings → Game data** using the gear at the top right. You can keep your existing game folders when upgrading from v0.11.3.

## Choose a location

Choose a game folder and click **Save settings**. Your files stay where they are. The launcher checks each folder and verifies the game files at launch.

- **Reuse a collection.** Select an EVAC root or its `game-data` folder. The launcher looks for each game by ID. Programs, saves and settings stay in the current installation.
- **Use another folder for one game or DLC.** Click **Choose…** beside its name. This path takes priority over the library folder. Click **Reset** to follow the library folder again. Your files stay in place.
- **External projects.** The list shows versions available on your system. Some projects require data next to the program. Others can reuse files in another collection’s `external` folder.
- **Place files in the collection.** Copy the files into `game-data/<game ID>/` and press `F5` in the library. If the game still points to another folder, click **Reset** on its row and save.
- **Let the launcher copy the files.** Select the game, then open **Settings → Game data → More actions… → Copy into collection…**. The target folder must be empty or contain only `README.txt`. Keep enough space for a full copy. The originals stay in place.

The examples below show which folder to select. Keep the other files marked by `...` as well.

## Set up the game folder

1. Use an ISO or CHD for PS2. Extract Xbox 360 ISOs and PS4 PKGs first. If the disc image is inside a ZIP or RAR, unpack the archive. Keep arcade ROMs zipped.
2. **Find the game root.** For Xbox 360 games, this is the folder directly containing `default.xex`. For PS4 games, it directly contains `eboot.bin`.
3. **Copy all contents** into `game-data/<game ID>/`, preserving filenames and internal folders. Apply updates as specified for each game below.
4. **Press `F5` in the library**, select the game and click **Launch game**.

For example, Futari's files should look like this:

```text
game-data/futari/default.xex
game-data/futari/media/...
```

If the files are inside `game-data/futari/extracted-folder/`, select that folder in the launcher instead. The launcher checks file contents and versions; the archive's name and a selected external folder's name do not affect detection. Keep the default `game-data/<game ID>/` paths and the game's internal filenames as shown.

## Extract ISO, PKG, and XBLA packages

If you already have `default.xex` or `eboot.bin` alongside the complete game resources, continue to the game's section below.

For supported PS4 regions and versions, use a complete game folder exported by your tool of choice. The launcher identifies the game from its program, version, and runtime assets, and accepts both ELF and plaintext SELF.

If you have already applied a backport that only changes firmware or SDK version markers, select the merged game folder directly. For example, Ketsui Deathtiny 01.00 with the firmware backport labeled 01.01 still runs as game version 01.00.

### Xbox 360: Extract Xbox 360

1. Open `tools/Extract-Xbox360.exe` from the program package.
2. Click **Browse…**, select the ISO, and click **Extract**. Use **Location…** to choose where the new output folder is created.
3. Click **Open game files** when complete. Select that folder in the launcher, or copy its contents into `game-data/futari/`, `game-data/espgaluda2/`, or `game-data/sdoj/` for the corresponding game.

### PS4 PKG: Extract PS4

1. Double-click `tools/Extract-PS4.exe` in the program package.
2. Click **Browse…** and select the base PKG. A new output folder is suggested automatically; use **Location…** to choose another location, then click **Extract**.
3. When finished, click **Open game files**. Copy **all files and folders inside** the opened directory into `game-data/<game>/`.
4. If you have an update PKG, extract it separately with the same tool, then overlay all its game files onto the base, replacing matching files and keeping base-only resources.
5. Press `F5` in the launcher and start the game. For ESP Ra.De., the final folder should directly contain `game-data/esprade/eboot.bin` and `game-data/esprade/sce_sys/param.sfo`.

Use a new output folder for each extraction. Game files are inside its `uroot/`; **Open game files** opens that folder directly. Dependencies are included in `tools/pkgtool/`. Keep the entire `tools/` folder.

For a decrypted PS4 dump, place the files in `game-data/<game>/` or select the folder containing `eboot.bin` and `sce_sys/param.sfo` in the launcher. For a raw disc ISO, first export the decrypted game files from your console.

The PKG passcode defaults to 32 zeros. Change it only if your PKG uses another passcode; this is separate from a ZIP/RAR password. Errors appear in the window, with detailed output in `extract.log` in the new output folder. Input PKGs remain unchanged.

#### Advanced: script usage

Open PowerShell in the program package's root folder and substitute the input and output paths. The helper finds the bundled PkgTool automatically:

```powershell
.\tools\Extract-Ps4Pkg.ps1 -InputPkg "D:\Games\base.pkg" -OutputDir "D:\GameExtract\base"
.\tools\Extract-Ps4Pkg.ps1 -InputPkg "D:\Games\update.pkg" -OutputDir "D:\GameExtract\update"
```

In a source checkout, use `tools/Extract-Ps4Pkg.ps1`; see `tools/README.md` for dependency preparation. Use `-PkgTool` to select an external tool or `-Passcode` to supply another PKG passcode.

### Xbox 360 XBLA: Guwange

Unpack the ZIP/RAR first. If it contains a large file with a long name and no extension, extract that content package with the included `tools/Extract-XBLA.exe`:

1. Double-click the tool, click **Select package...**, and select the content package.
2. Choose an output location. The tool creates a new `xbla-extracted` folder.
3. Click **Open game files** when finished and copy all contents into `game-data/guwange/`. This folder should directly contain `default.xex`, `module/`, `game_res/`, and `res/`.
4. Press `F5` in the launcher, select Guwange, and start it.

Use base version 0.0.0.4 without a Title Update. For scripted extraction, `tools/Extract-Xbla.ps1` is also available in the repository and included under `tools/` in the player package.

Select `D:\GameExtract\guwange` in the launcher, or copy all its contents into `game-data/guwange/`.

## Xbox 360 games

<a id="futari"></a>

### 虫姫さまふたり Ver.1.5 — Mushihimesama Futari (futari)

```text
game-data/futari/
  default.xex
  media/
    Module/
    ...
  ...
```

Use the complete Xbox 360 Ver.1.5 game data. Black Label and Ver.1.01 are optional DLC. For the base game alone, leave `dlc/` empty or absent.

The default DLC location is `dlc/` inside the selected base-game folder. Place the original DLC files here, keep their filenames, then start the game:

```text
game-data/futari/dlc/
  0000000000000000/
    435A07D7/
      00000002/
        496F816DD4B53DAEFF931838B6C69831AAD7663043
        9893A78CA6062B935BD1F53EA43CFD546B7246DF43
```

`496F...` is Black Label; `9893...` is Ver.1.01. Install either or both. The game extracts the files automatically on first use and reuses the prepared content on later launches.

Existing v0.7.2 extracted folders work in place, including the shorter `dlc/00000002/<package-folder>/` layout. An extracted Black Label folder contains `spa.bin`, `Rom/cg_black.bin`, `Rom/cg_blackhi.bin` and `Rom/dropprm.bl`; the Ver.1.01 folder contains `ver101_key.bin`.

The default setting follows the base-game folder selected in the launcher:

```ini
[game.futari]
dlc_dir = auto
```

For example, selecting `D:/Games/Futari` searches `D:/Games/Futari/dlc`. An explicit path in an older config remains in use; change it to `auto` to follow the base folder. To use a separate DLC location, set its path:

```ini
[game.futari]
dlc_dir = D:/Games/Futari/DLC
```

Right-click the Futari card and choose **Game data details** to see the DLC folder and the status of Black Label and Ver.1.01. Replace missing or mismatched files.

<a id="espgaluda2"></a>

### エスプガルーダII ブラックレーベル — Espgaluda II Black Label (espgaluda2)

```text
game-data/espgaluda2/
  default.xex
  dat00.xex
  dat11.xex
  ...
```

Keep all `dat*.xex` files and the original resource folders. `game-data/espgaluda2/` holds the complete game, including Black Label.

<a id="sdoj"></a>

### 怒首領蜂最大往生 — DoDonPachi SaiDaiOuJou (sdoj)

```text
game-data/sdoj/
  default.xex
  CA022100.bin
  CA022110.bin
  ...
```

Use the complete extracted Xbox 360 disc. For **TU 1.01**, unzip the update and place `TU_11LK1V7_000000G000000.0000000000084` next to `default.xex`.

When the launcher opens, it extracts `default.xexp`, `CA022100.binp`, and `CA022110.binp` into the same folder. The folder must be writable for the first extraction. The launcher and game then use those three files directly. You can also place the three extracted patches there yourself.

To use **eandis/SDOJ-Recomp**, click the version name on the SaiDaiOuJou card or open **Details → Run with**. Click **Install** if needed, then **Select**.

On Windows, if a controller does not respond in the eandis edition, right-click the card and try **eandis controller input → XInput** or **SDL** for arcade sticks. Choose **Automatic** to restore detection.

Coins, the shop, and unlockable content follow the original game's progression.

<a id="guwange"></a>

### ぐわんげ — Guwange (guwange)

Use Xbox 360 XBLA **Title ID 58410A78, base version 0.0.0.4**, without a Title Update.

```text
game-data/guwange/
  default.xex
  module/
    Guwange01_x360.dll
    Guwange01_coop_x360.dll
    Guwange_arrange_x360.dll
    Guwange_blue_x360.dll
  game_res/
  res/
  ...
```

Keep all 29 files and their internal folders. These four DLLs are original Xbox game modules; keep them separate from the Windows runtime's components. Exclude `default.xexp` and `module/*.dllp` update files. For a folder that already has updates mixed in, extract the original base package into a new folder.

## PS4 games

<a id="ketsui"></a>

### ケツイ Deathtiny ～絆地獄たち～ — Ketsui Deathtiny (ketsui)

Use the Japanese release **CUSA09062** (base 01.00 or update 01.02 or 01.03) or the US release **CUSA17078** (base 01.00). Select the folder containing that release’s `eboot.bin` in the launcher.

```text
game-data/ketsui/
  eboot.bin
  ketsui_01000.prx
  ...
```

Copy the contents of the base-game folder into `game-data/ketsui/`, with `eboot.bin` directly inside it. To apply an update, copy the contents of the update folder into the same game root and replace matching files.

Right-click the Ketsui card and choose **Game data details** to see which version the launcher found.

If your extraction has separate `CUSA09062-app/` and `CUSA09062-patch/` folders, copy everything inside `CUSA09062-app/` into a new folder, then overlay the contents of `CUSA09062-patch/` if desired. Select the merged folder. To return to 01.00, extract the complete base game into a new folder. Saves and replays remain in `user-data/ketsui/`.

**X Arrange (Xbox 360) music set (optional)**

1. Extract the Xbox 360 Ketsui Extra ISO with `tools/Extract-Xbox360.exe`.
2. Copy all 13 `kkj_arr_*.xma` files from `Data/sd/MOD/` into `game-data/ketsui/x-arrange/`. For a custom game folder, put `x-arrange/` next to `eboot.bin`.
3. Launch the game and choose **X Arrange (Xbox 360)** in **BGM SET**.

Verified on PS4 versions 01.00 and 01.02. With 01.03, the game checks whether it can enable the set at launch.

<a id="daioujou"></a>

### 怒首領蜂 大往生 臨廻転生 — DoDonPachi DaiOuJou Re:Incarnation (daioujou)

Supported: **CUSA32997, version 01.00 base or complete merged 01.04 data**. Both support community rankings and replays; 01.00 cannot play replays recorded by a newer game version. Use the complete base folder for 01.00, or overlay the 01.04 update into that folder. Updated layout:

```text
game-data/daioujou/
  eboot.bin
  daioujou_01000.prx
  daioujou_01010.prx
  ...
```

Select the folder containing `eboot.bin` and the complete game modules and resources. Apply the update over the base game's files before selecting the folder.

Install the [PS2 DaiOuJou disc image](#daioujou-ps2) to enable **DEATH LABEL** in the PS4 edition’s **DIRECT MENU**.

### DaiOuJou: X Arrange music

Extract the Xbox 360 Black Label Extra ISO with `tools/Extract-Xbox360.exe`. Copy the two files from `dat/sound/` into:

```text
game-data/daioujou/
├── eboot.bin
├── …
└── x-arrange/
    ├── ddo_bgm_SoundBank.xsb
    └── ddo_bgm_WaveBank.xwb
```

Launch DaiOuJou and choose **X Arrange(Xbox 360)** in **BGM SET**. The music is detected automatically. For an external game folder, place `x-arrange` beside `eboot.bin`.


<a id="esprade"></a>

### エスプレイドΨ — ESP Ra.De. Psi (esprade)

**CUSA15155** supports both the 01.00 base game and the merged 01.04 update.

```text
game-data/esprade/
  eboot.bin
  emu_integration_01500.prx
  esprade_01000.prx
  ps4data_body.bin
  ps4data_info.psb.m
  sce_module/
  ...
```

Place the complete base game in `game-data/esprade/` or select its folder in the launcher. For version 01.04, copy all extracted update files into the same folder, replacing matching files and keeping the remaining base files and folders.

Use the same layout for separate Itemzflow exports from `CUSA15155/` and `CUSA15155-patch/`. For an already merged 01.04 export, select the folder containing `eboot.bin`.

Saves, downloaded replays, and settings are stored in `user-data/esprade/`.

<a id="feveron"></a>

### 弾銃フィーバロン — Dangun Feveron (feveron)

Supported: **US CUSA06735, version 01.00 base game**.

```text
game-data/feveron/
  eboot.bin
  emu_integration_01200.prx
  dfeveron_01000.prx
  dfeveron_01010.prx
  ps4data_body.bin
  ps4data_info.psb.m
  sce_module/
  sce_sys/
  ...
```

Extract the base PKG with `tools/Extract-PS4.exe`, click **Open game files**, then copy all contents into `game-data/feveron/`. Alternatively, select that extracted folder directly in the launcher. Saves, replays, and settings are stored in `user-data/feveron/`.

<a id="garegga"></a>

### バトルガレッガ Rev.2016 — Battle Garegga Rev.2016 (garegga)

The following editions share community leaderboards and replays.

| Region | Title ID | Game data |
| --- | --- | --- |
| USA | CUSA06734 | 01.00 base, with or without the 01.03 update |
| Japan | CUSA05429 | Base with the 01.07 update |
| Korea | CUSA10207 | 01.00 base |

The Japanese release uses Japanese menus. The Korean release defaults to English menus. To switch back to Korean, set `english_translation = false` under `[game.garegga]` in `user-data/config.ini` and restart the game.

```text
game-data/garegga/
  eboot.bin
  *.prx
  ps4data_body.bin
  ps4data_info.psb.m
  sce_module/
  sce_sys/
```

Extract your PKG with `tools/Extract-PS4.exe` or use your unpacked console export. If your export has a `decrypted/` folder, copy its contents over the matching files in that export. Do this for the base and update separately, then copy the update over the base. Select the extracted folder containing `eboot.bin` in the launcher, or copy its contents into `game-data/garegga/`. Saves, replays, and settings are stored in `user-data/garegga/`.

## Arcade games

In the new launcher, open **Details → Run with** on the game card and click **Install** if a compatible release is available. This installs the program only. Keep the ROM in its ZIP. For a manual installation, follow the steps below.

<a id="donpachi"></a>
### DonPachi (donpachi)

1. Download the Windows ZIP and extract it to `external/DonPachi-Recomp/` so `donpachi.exe` is next to `EVAC-Setup.txt`. [CapsLock4284's DonPachi Recomp releases](https://github.com/CapsLock4284/DonPachi-Recomp/releases/latest)
2. Place the US `donpachi.zip` in `game-data/donpachi/` or select the ZIP in **Settings → Game data** on the DonPachi row.
3. Choose fullscreen or windowed mode in the launcher, then select **Launch game**. Controls and window scale are available in the game. Settings and EEPROM are saved in `user-data/donpachi/default/`.

<a id="dodonpachi"></a>

### DoDonPachi (dodonpachi)

1. Extract CapsLock4284’s Windows release to `external/DoDonPachi-Recomp/`. Place `ddonpach.exe` and `SDL2.dll` next to `EVAC-Setup.txt`. [DoDonPachi Recomp releases](https://github.com/CapsLock4284/DoDonPachi-Recomp/releases/latest)
2. In **Game data**, select your World, Japan or merged ZIP. You can also place the archive in `game-data/dodonpachi/`. If your Japanese set contains just the two Japanese program chips, place the parent `ddonpach.zip` beside it.
3. With a merged set, choose **VERSION** in the game menu to switch between World and Japan. Settings and EEPROM use `user-data/dodonpachi/default/`. The launcher also recognizes data already imported by the upstream game beside its executable.

<a id="esprade-arcade"></a>

### ESP Ra.De. (Arcade)

1. Extract [CapsLock4284’s ESP Ra.De. Recomp](https://github.com/CapsLock4284/ESPRaDe-Recomp/releases/latest) to `external/ESPRaDe-Recomp/`. On Windows, place `esprade.exe` and `SDL2.dll` beside `EVAC-Setup.txt`. Linux needs SDL2. The upstream Linux v0.3.1 executable requires glibc 2.43. Build it from source on older distributions.
2. Select the ZIP in **Game data**, or put `esprade.zip` (World or merged) or `espradej.zip` (Japan) in `game-data/esprade-arcade/`. A split Japanese set needs the parent ZIP beside it. The PS4 version uses a separate folder.

## PS2 games

To import a memory card save, select the game and choose **Settings → Game data → More actions… → Import memory card save…**. Choose a `.psu` for the same game and region. The launcher writes to the current profile’s `mc0` folder and shows the backup location if a save was replaced. Load it from the game’s own menu. This does not change quick saves.

Under **Settings → Game data**, click **Choose… → Select disc image…** beside the game and select your ISO or CHD. All four games read CHD directly. You can also keep one matching image in the game's data folder. Extract ZIP or 7z archives first. If you keep both formats together, use the file picker to choose one.

<a id="espgaluda"></a>

### エスプガルーダ — ESPGaluda (espgaluda)

Supported: **PS2 Japanese SLPS-25352, ISO or CHD**.

```text
game-data/espgaluda/
  README.txt
  Espgaluda (Japan).iso
```

Keep your existing filename. Saves and settings are stored in `user-data/espgaluda/`.

<a id="ibara"></a>

### 鋳薔薇 — Ibara (ibara)

Place the Japanese PS2 ISO or CHD (SLPM-66301) in `game-data/ibara/`. Keep its original filename. Select **Ibara** in the launcher to play.

```text
game-data/ibara/
  README.txt
  Ibara (Japan).iso
```

<a id="daioujou-ps2"></a>

### DoDonPachi DaiOuJou (PS2) (daioujou-ps2)

Place the Japanese PS2 ISO or CHD (SLPS-25233) in the folder below and select **DoDonPachi DaiOuJou (PS2)** in the launcher.

```text
game-data/daioujou-ps2/
  DoDonPachi Dai-Ou-Jou (Japan).iso
```

<a id="rtype-final"></a>

### R-Type Final (rtype-final)

Use a US (SLUS-20780) or European (SLES-51952) disc, version 1.01, in ISO or CHD format. If you have both, select the image you want in **Game data**.

```text
game-data/rtype-final/
  R-Type Final (USA).iso
```

## Troubleshooting

### I only have an ISO, PKG, or ZIP

Use the ISO or CHD for PS2. Extract Xbox 360 ISOs and PS4 PKGs first. If the image is inside a ZIP or RAR, unpack the archive. For arcade games, select the ROM ZIP as is.

### Does the folder name matter?

For default locations, use the paths shown above, such as `game-data/futari/`. When choosing a custom folder, the outer folder can have any name, including spaces and non-Latin characters. Preserve the game's internal filenames and relative paths.

### The files are present, but the launcher reports missing data

Check the selected folder level. If the entry is at `game-data/sdoj/extracted-folder/default.xex`, select `extracted-folder`, or move its complete contents into `game-data/sdoj/`. The launcher can suggest nearby candidate folders; select the correct one and let validation finish. Also check whether it still points to an external folder you selected previously.

### The launcher reports an unsupported version

Use one of the supported versions listed above. The scan checks required files and sizes, and launch validation checks their SHA-256 hashes. Replace missing or mismatched files with resources from the correct version. Exact file manifests are available in `games/<game ID>/data.json` in the source repository.

### Do I need to set up game data again after updating?

Extracting a program update over the existing collection keeps its game data. If you move the collection, either move `game-data/` too or select the existing external folders again. Keep the entire `user-data/` folder for settings, saves, and replays. If an older installation still has `config.ini` at the root, keep it as well; the launcher moves it into `user-data/` automatically.
