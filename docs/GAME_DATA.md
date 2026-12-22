# 游戏数据指南

[简体中文](GAME_DATA.md) | [English](GAME_DATA.en.md)

## 游戏文件放在哪

游戏文件可以留在原来的位置，也可以放进启动器旁边的 `game-data/` 文件夹。

[Xbox 360](#xbox-360-游戏) · [PS4](#ps4-游戏) · [PS2](#ps2-游戏) · [街机](#街机游戏)

### 直接用现有文件

点启动器右上角的齿轮，打开「游戏数据」。从 v0.11.3 升级后可以继续用原来的游戏目录。

- **选择游戏目录**　打开「游戏数据」，在游戏名旁点「选择…」。Xbox 360 选能直接看到 `default.xex` 的文件夹，PS4 选能直接看到 `eboot.bin` 的文件夹。PS2 可以直接选 ISO 或 CHD，街机版选 ROM ZIP。
- **沿用旧游戏库**　在「全局游戏数据目录」选原来的 `game-data` 文件夹或它的上一级目录。启动器仍从当前安装目录读取设置和存档。
- **个别游戏或 DLC 放在别处**　给它单独选目录。以后改全局目录时，这一项会保留。点「重置」就能恢复自动查找，文件不会被删除。

选好后点「保存设置」。文件会留在原处。

这里仅显示当前系统支持的第三方版本。有些版本要求数据和程序放在一起，允许自选目录的版本可以直接用旧游戏库里对应的 `external` 子目录。

### 手动放进 `game-data`

以《虫姬二》为例，把解包后的文件和子目录一起复制到 `game-data/futari/`，保留原来的文件名和目录结构。回到游戏库按 `F5` 刷新，再点「启动游戏」。

```text
game-data/futari/
  default.xex
  media/
  ...
```

如果路径是 `game-data/futari/解压目录/default.xex`，就多了一层。直接在启动器里选「解压目录」就行，不用重新解包。下文的 `...` 代表省略的游戏文件，复制时也要保留。

想让启动器代为复制，选中游戏后点「设置 → 游戏数据 → 更多操作… → 复制到合集…」。PS2 只复制游戏镜像，Xbox 360 和 PS4 会复制整个游戏目录。请留足磁盘空间，目标文件夹应为空或只含 `README.txt`。原文件会保留。

## ISO 和 PKG 解包

PS2 直接用 ISO 或 CHD。Xbox 360 ISO 和 PS4 PKG 需要先解包。镜像装在 ZIP 或 RAR 里时，先解压取出镜像。街机 ROM 保留 ZIP。

已经有解包好的游戏目录，里面有 `default.xex` 或 `eboot.bin` 和其他资源，就可以直接使用。PS4 支持不同工具导出的 ELF 和明文 SELF，游戏地区和版本要与下文一致。

如果补丁只改了固件或 SDK 版本标记，直接选打过补丁的目录。例如《绊地狱》01.00 打上标为 01.01 的低固件补丁后，仍按 01.00 运行。

### Xbox 360 光盘

1. 双击程序包中的 `tools/Extract-Xbox360.exe`。
2. 点击 **Browse…** 选择 ISO，再点 **Extract**。需要更改新文件夹的位置时，点击 **Location…**。
3. 点 **Open game files**，在启动器里选打开的文件夹。也可以把里面的文件和子目录复制到 `game-data/futari/`、`game-data/espgaluda2/` 或 `game-data/sdoj/`，按游戏选择。

### PS4 游戏包

1. 双击程序包中的 `tools/Extract-PS4.exe`。
2. 点 **Browse…** 选择本体 PKG，再点 **Extract**。要更改输出目录，点 **Location…**。
3. 点 **Open game files** 打开输出目录里的 `uroot/`。把里面的文件和子目录复制到 `game-data/<游戏 ID>/`。
4. 有更新 PKG 时，解包到另一个空目录。把更新的 `uroot/` 里的内容复制到本体目录，覆盖同名文件，保留其余文件。
5. 回到启动器按 `F5` 刷新。以《ESP Ra.De. Ψ》为例，检查 `game-data/esprade/eboot.bin` 和 `game-data/esprade/sce_sys/param.sfo` 是否都在。

从 PS4 导出的已解密游戏文件也可以直接用。选包含 `eboot.bin` 和 `sce_sys/param.sfo` 的文件夹。如果手上只有原始光盘 ISO，请先从主机导出已解密的游戏文件。

请保留整个 `tools/` 文件夹，解包要用到 `tools/pkgtool/`。PKG 的 passcode 通常用默认的 32 个零。只有 PKG 另设了 passcode 才需要改，ZIP 或 RAR 的解压密码不能用在这里。解包失败时，窗口会提示原因，详细记录在输出目录的 `extract.log`。原始 PKG 不会改动。

#### 用 PowerShell 解包

在程序包根目录打开 PowerShell，把示例路径换成自己的文件和输出目录。脚本会自动找到随包的 PkgTool。

```powershell
.\tools\Extract-Ps4Pkg.ps1 -InputPkg "D:\Games\base.pkg" -OutputDir "D:\GameExtract\base"
.\tools\Extract-Ps4Pkg.ps1 -InputPkg "D:\Games\update.pkg" -OutputDir "D:\GameExtract\update"
```

源码中的脚本在 `tools/Extract-Ps4Pkg.ps1`，依赖见 [tools/README.md](../tools/README.md)。用 `-PkgTool` 指定其他工具，用 `-Passcode` 指定 PKG passcode。

### Xbox 360 XBLA《狱门山》

解压 ZIP 或 RAR。如果里面是一个文件名很长、没有扩展名的大文件，用 `tools/Extract-XBLA.exe` 解包。

1. 双击工具，点击 **Select package...**，选择这个内容包。
2. 选择输出位置，工具会创建新的 `xbla-extracted` 文件夹。
3. 完成后点击 **Open game files**，把里面的全部内容复制到 `game-data/guwange/`。该目录应直接包含 `default.xex`、`module/`、`game_res/` 和 `res/`。
4. 在启动器按 `F5` 刷新，选择狱门山并启动。

请用 0.0.0.4 本体，不打 Title Update。也可以直接在启动器中选解包后的游戏目录。给 XBLA 包改名为 `default.xex` 无法替代解包。批量处理可用仓库或程序包中的 `tools/Extract-Xbla.ps1`。

## Xbox 360 游戏

<a id="futari"></a>

### 虫姫さまふたり Ver.1.5（futari）

```text
game-data/futari/
  default.xex
  media/
    Module/
    ...
  ...
```

使用完整的 Xbox 360 Ver.1.5 数据。Black Label 和 Ver.1.01 为可选 DLC，不是游玩本体的前提。没有 DLC 时，`dlc/` 可以留空或不存在，不必修改配置；Ver.1.5 本体仍可运行，Black Label 不可选、Ver.1.01 不显示。

DLC 默认查找本体目录下的 `dlc/`。把两个原始 DLC 文件放到以下位置，保留文件名，随后启动游戏：

```text
game-data/futari/dlc/
  0000000000000000/
    435A07D7/
      00000002/
        496F816DD4B53DAEFF931838B6C69831AAD7663043
        9893A78CA6062B935BD1F53EA43CFD546B7246DF43
```

`496F...` 是 Black Label，`9893...` 是 Ver.1.01，可以只装其中一个。游戏会在第一次启动时自动解包。

已有 v0.7.2 的解包目录保持原样即可，`dlc/00000002/<包目录>/` 也能识别。已解包的 Black Label 包目录包含 `spa.bin` 和 `Rom/cg_black.bin`、`Rom/cg_blackhi.bin`、`Rom/dropprm.bl`；Ver.1.01 包目录包含 `ver101_key.bin`。

默认配置会跟随启动器所选的本体目录：

```ini
[game.futari]
dlc_dir = auto
```

例如本体选为 `D:/Games/Futari`，就查找 `D:/Games/Futari/dlc`。旧配置中已经写明的路径会继续使用；要跟随本体，将其改为 `auto`。使用其他 DLC 位置时填写具体路径：

```ini
[game.futari]
dlc_dir = D:/Games/Futari/DLC
```

右键《虫姬二》卡片，点「游戏数据详情」，查看 DLC 目录和 Black Label、Ver.1.01 的识别结果。提示缺文件或校验失败时，按上面的清单核对。

<a id="espgaluda2"></a>

### エスプガルーダII ブラックレーベル（espgaluda2）

```text
game-data/espgaluda2/
  default.xex
  dat00.xex
  dat11.xex
  ...
```

`espgaluda2` 里要放游戏本体。请保留所有 `dat*.xex` 和资源目录，只放 `default.xex` 或 Black Label DLC 无法启动。

<a id="sdoj"></a>

### 怒首領蜂最大往生（sdoj）

点《最大往生》卡片左下角的 **EVAC** 或 **eandis**，在 **eandis/SDOJ-Recomp** 一行点「选用」。还没装的话，先点「安装」。

Windows 下 eandis 版手柄无响应时，右键游戏卡片，选择「eandis 手柄输入 → XInput」。使用街机摇杆时可以尝试 SDL。选择「自动」即可恢复自动识别。

```text
game-data/sdoj/
  default.xex
  CA022100.bin
  CA022110.bin
  ...
```

使用完整的 Xbox 360 光盘解包数据。要使用 **TU 1.01**，解压更新 ZIP，将 `TU_11LK1V7_000000G000000.0000000000084` 放在 `default.xex` 同一目录。

打开启动器后，它会把 `default.xexp`、`CA022100.binp` 和 `CA022110.binp` 解到同一目录。首次解包需要该目录可写。之后启动器和游戏直接使用这三个补丁。手动放齐这三个文件也可以。

本体内的金币、商店和游玩解锁内容按原作流程使用，不需要另找 DLC。

<a id="guwange"></a>

### ぐわんげ（guwange）

使用 Xbox 360 XBLA **Title ID 58410A78／本体 0.0.0.4**，不应用 Title Update。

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

保留全部 29 个文件和原来的目录结构。上面四个 DLL 都是 Xbox 360 游戏文件，不能换成 Windows 的同名 DLL。请勿混入 `default.xexp` 或 `module/*.dllp` 更新文件。如果已经打了补丁，把本体重新解到空目录。

## PS4 游戏

<a id="ketsui"></a>

### ケツイ Deathtiny ～絆地獄たち～（ketsui）

支持日版 **CUSA09062**（01.00 本体，或覆盖 01.02、01.03 更新）和美版 **CUSA17078**（01.00 本体）。在启动器里选择对应地区含 `eboot.bin` 的文件夹。

```text
game-data/ketsui/
  eboot.bin
  ketsui_01000.prx
  ...
```

把本体文件和子目录复制到 `game-data/ketsui/`，打开这个文件夹就能看到 `eboot.bin`。有更新时，把更新文件覆盖到同一目录。右键卡片，点「游戏数据详情」查看识别出的版本。

如果本体和更新分别在 `CUSA09062-app/` 和 `CUSA09062-patch/`，先将本体的内容复制到新目录，再覆盖更新的内容。想退回 01.00 时，重新提取完整本体到新目录。存档与录像在 `user-data/ketsui/`。

**X Arrange (Xbox 360) 曲集（可选）**

1. 用 `tools/Extract-Xbox360.exe` 解包 Xbox 360 版绊地狱 Extra 的 ISO。
2. 将 `Data/sd/MOD/` 下全部 13 个 `kkj_arr_*.xma` 复制到绊地狱的 `x-arrange/`。使用自选数据目录时，将 `x-arrange/` 放在 `eboot.bin` 旁边。
3. 启动游戏，在 **BGM SET** 选择 **X Arrange (Xbox 360)**。

已验证 PS4 01.00 和 01.02。01.03 会在启动时检查是否可以启用这套曲集。

<a id="daioujou"></a>

### 怒首領蜂 大往生 臨廻転生（daioujou）

《大往生》（**CUSA32997**）支持 **01.00** 和 **01.04**。两版都能查社区排行榜和下载录像，但 01.00 无法播放较新版录制的录像。用 01.00 可以直接选本体目录。要用 01.04，先把补丁覆盖到本体目录，合并后应能看到以下文件。

```text
game-data/daioujou/
  eboot.bin
  daioujou_01000.prx
  daioujou_01010.prx
  ...
```

在启动器里选直接包含 `eboot.bin` 的文件夹，保留本体的其他文件。只选补丁目录无法启动。

准备好 [PS2 版《大往生》的光盘镜像](#daioujou-ps2)，就能在 PS4 版的 **DIRECT MENU** 里选 **DEATH LABEL**。

**X Arrange(Xbox 360) 音乐（可选）**

用 `tools/Extract-Xbox360.exe` 解开 Xbox 360 版《DoDonPachi Dai-Ou-Jou Black Label Extra》的 ISO，将解包目录 `dat/sound/` 中的这两个文件复制到：

```text
game-data/daioujou/x-arrange/
  ddo_bgm_SoundBank.xsb
  ddo_bgm_WaveBank.xwb
```

启动时自动识别，在游戏内 **BGM SET** 选择 **X Arrange(Xbox 360)**。使用自定义数据目录时，`x-arrange/` 同样放在 `eboot.bin` 旁边。未放入文件时，游戏保留原有曲集。

<a id="esprade"></a>

### エスプレイドΨ（esprade）

支持 **CUSA15155 的 01.00 本体和 01.04 合并更新版**。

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

把本体的完整内容放进 `game-data/esprade/`，或在启动器选择本体目录。使用 01.04 时，将提取后的更新文件覆盖到同一目录，保留其余本体文件和内部层级。

Itemzflow 分开导出的 `CUSA15155/` 和 `CUSA15155-patch/` 也按这个方式放置。手里已经是合并好的 01.04 时，直接选包含 `eboot.bin` 的目录。

PS4 游戏首次启动时会在 `prepared/` 生成运行文件，无需手动复制，原始数据也不会改动。《ESP Ra.De. Ψ》的存档、下载的录像和设置在 `user-data/esprade/`。

<a id="feveron"></a>

### 弾銃フィーバロン（feveron）

支持 **美版 CUSA06735／01.00 本体**：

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

用 `tools/Extract-PS4.exe` 提取本体 PKG，点击“Open game files”，将打开目录中的全部内容复制到 `game-data/feveron/`。也可以在启动器直接选择该目录。存档、录像和设置位于 `user-data/feveron/`。

<a id="garegga"></a>

### バトルガレッガ Rev.2016（garegga）

以下版本共用社区排行榜和录像。

| 地区 | 游戏编号 | 游戏数据 |
| --- | --- | --- |
| 美版 | CUSA06734 | 01.00 本体，可选 01.03 更新 |
| 日版 | CUSA05429 | 本体合并 01.07 更新 |
| 韩版 | CUSA10207 | 01.00 本体 |

日版使用日文菜单。韩版菜单默认显示英文。要切回韩文，在 `user-data/config.ini` 的 `[game.garegga]` 下设置 `english_translation = false`，然后重启游戏。

```text
game-data/garegga/
  eboot.bin
  *.prx
  ps4data_body.bin
  ps4data_info.psb.m
  sce_module/
  sce_sys/
```

用 `tools/Extract-PS4.exe` 提取 PKG，有更新时同时选择本体和对应地区的更新。若主机导出目录包含 `decrypted/`，先分别将它的内容覆盖到对应的本体或更新目录，再将更新覆盖到本体。把包含 `eboot.bin` 的目录选为游戏数据目录，或将该目录的内容复制到 `game-data/garegga/`。存档、录像和设置位于 `user-data/garegga/`。

## 街机游戏

新版启动器可以从卡片的「详情 → 运行版本」安装第三方程序。有适合当前系统的安装包时，点「安装」即可。ROM 需自备，保留 ZIP 格式。也可以按下面的步骤手动安装。

<a id="donpachi"></a>
### 首领蜂（donpachi）

1. 下载 CapsLock4284 提供的 Windows ZIP，解压到 `external/DonPachi-Recomp/`。解压后，`donpachi.exe` 和 `EVAC-Setup.txt` 在同一层。[DonPachi Recomp 官方发布页](https://github.com/CapsLock4284/DonPachi-Recomp/releases/latest)
2. 把美版 `donpachi.zip` 放入 `game-data/donpachi/`，或在「设置 → 游戏数据」里找到《首领蜂》，点「选择… → 选择 ROM…」。
3. 在启动器选择全屏或窗口模式后点击「启动游戏」。按键和窗口缩放可在游戏内调整，设置与 EEPROM 保存在 `user-data/donpachi/default/`。

<a id="dodonpachi"></a>

### 怒首领蜂（dodonpachi）

1. 下载 CapsLock4284 的 Windows 版，解压到 `external/DoDonPachi-Recomp/`，确认 `ddonpach.exe`、`SDL2.dll` 与 `EVAC-Setup.txt` 在同一层。[DoDonPachi Recomp 官方发布页](https://github.com/CapsLock4284/DoDonPachi-Recomp/releases/latest)
2. 在「游戏数据」中选择国际版、日版或合并版的 ZIP。也可以将压缩包放入 `game-data/dodonpachi/`。如果日版拆分包里只有两颗程序 ROM，请把国际版母包 `ddonpach.zip` 放在旁边。
3. 用合并包时，在游戏菜单的 **VERSION** 里切换国际版和日版。设置和 EEPROM 保存在 `user-data/dodonpachi/default/`。如果之前用 DoDonPachi Recomp 导入过 ROM，启动器也能识别程序目录里的数据。

<a id="esprade-arcade"></a>

### ESP Ra.De.（街机版）

1. 将 [CapsLock4284 的 ESP Ra.De. Recomp](https://github.com/CapsLock4284/ESPRaDe-Recomp/releases/latest) 解压到 `external/ESPRaDe-Recomp/`。Windows 下请将 `esprade.exe`、`SDL2.dll` 与 `EVAC-Setup.txt` 放在同一层。Linux 需要 SDL2。上游 v0.3.1 需要 glibc 2.43，较旧的发行版请自行编译上游程序。
2. 在「游戏数据」中选择 ZIP，或将国际版／合并包 `esprade.zip`、日版 `espradej.zip` 放入 `game-data/esprade-arcade/`。日版拆分包需要同目录下的国际版母包。PS4 版使用独立的数据目录。

## PS2 游戏

四款 PS2 游戏都能直接读取 ISO 和 CHD。打开「设置 → 游戏数据」，在游戏名旁点「选择… → 选择光盘镜像…」。如果拿到的是 ZIP 或 7z，先解压。也可以把镜像放进游戏目录，文件名不限。同一目录里有多个镜像时，请手动选一个。

要导入记忆卡存档，先选中游戏，再点「设置 → 游戏数据 → 更多操作… → 导入记忆卡存档…」。选择同一款游戏、同一地区的 `.psu` 文件。存档会写入当前玩家的 `mc0` 目录。如果已有同名存档，启动器会先备份并显示备份路径。进游戏后从记忆卡读档。导入不会影响即时存档。

<a id="espgaluda"></a>

### エスプガルーダ / ESPGaluda（espgaluda）

支持 **PS2 日版 SLPS-25352，ISO 或 CHD**：

```text
game-data/espgaluda/
  README.txt
  Espgaluda (Japan).iso
```

存档和设置位于 `user-data/espgaluda/`。

<a id="ibara"></a>

### 鋳薔薇 / Ibara（ibara）

将 PS2 日版（SLPM-66301）的 ISO 或 CHD 放进 `game-data/ibara/`，保留原文件名。在启动器选择《铸蔷薇》即可启动。

```text
game-data/ibara/
  README.txt
  Ibara (Japan).iso
```

<a id="daioujou-ps2"></a>

### 怒首領蜂 大往生 (PS2)（daioujou-ps2）

将 PS2 日版（SLPS-25233）的 ISO 或 CHD 放到下方目录，在启动器选择「怒首領蜂 大往生 (PS2)」。

```text
game-data/daioujou-ps2/
  DoDonPachi Dai-Ou-Jou (Japan).iso
```

<a id="rtype-final"></a>

### R-Type Final（rtype-final）

支持 PS2 美版（SLUS-20780）和欧版（SLES-51952）的 1.01 版 ISO 或 CHD。两个版本都在时，在「游戏数据」中选定一份镜像。

```text
game-data/rtype-final/
  R-Type Final (USA).iso
```

## 无法识别时怎么检查

**哪些文件可以直接选？**

PS2 选 ISO 或 CHD，街机版选 ROM ZIP。Xbox 360 ISO 和 PS4 PKG 需要先解包。镜像在 ZIP 或 RAR 里时，先解压。

**文件夹可以改名吗？**

放在 `game-data/` 下面时，要按游戏 ID 命名，例如 `futari`。在设置里指定的文件夹可以改名，支持中文和空格。请保留里面的文件名和目录结构。

**文件都在，为什么还提示缺少数据？**

先看「设置 → 游戏数据」里显示的路径。如果选的目录里还有一层文件夹，打开后才看到 `default.xex` 或 `eboot.bin`，就选里面那层。启动器找到可能的目录时会列出来，需要你确认。改完记得保存。

**提示版本不支持，改文件名有用吗？**

改名没用。启动器会检查文件和大小，启动时还会核对文件内容的 SHA-256。请核对游戏地区、版本和补丁。各版本的文件清单在源码的 `games/<游戏 ID>/data.json`。

**更新后要重新放游戏吗？**

覆盖更新可以继续用原来的游戏数据。换了安装位置，在新启动器里选原来的 `game-data` 文件夹，再把整个 `user-data/` 复制过去，保留设置、存档和录像。如果旧版根目录里还有 `config.ini`，也一起带上，启动器会自动迁移。
