# 游戏数据指南

[简体中文](GAME_DATA.md) | [English](GAME_DATA.en.md)

按需准备要玩的游戏数据即可。

## 先选哪一种放法

打开「设置 → 游戏数据」。每行列出路径、来源和快速识别结果。选择路径后点击「保存设置」，原始文件留在原处。启动游戏前仍会校验数据。

- **复用整套数据**。全局目录可选已有 EVAC 根目录或其中的 `game-data`。启动器按游戏 ID 查找子目录。游戏程序、存档和设置仍使用当前安装目录。
- **单独指定**。每个游戏、DLC 和允许外部路径的项目可以分别选择。原有的自定义路径优先于全局目录，旧配置中的默认路径会跟随全局目录。点击「重置」恢复自动查找，不删除文件。
- **第三方项目**。要求数据与程序放在一起的项目显示固定目录。支持独立路径的项目可以复用另一套 EVAC 中对应的 `external` 数据。
- **集中放入合集**：把游戏文件放到对应的 `game-data/<游戏 ID>/`，然后在启动器点“刷新”。若此前设置过外部目录，再用“选择数据目录…”切换到这里。
- **由启动器复制**：“游戏数据”→“更多操作”→“复制到合集…”会检查并复制游戏数据，原目录保留。PS2 只复制识别出的游戏镜像；360／PS4 保留完整游戏目录。目标须为空或仅含 `README.txt`，并有足够磁盘空间。

下面示例中的游戏目录，就是选择文件夹时应选的那一层。示例只列出辨认层级的文件，省略号代表仍须保留的其他原始资源。

## 按目录放置：先看这四步

1. **准备数据。** PS2 使用 ISO 或 CHD；Xbox 360 ISO／PS4 PKG 提取成游戏文件。ZIP／RAR 先解压。
2. **找到游戏根目录。** Xbox 360 作品以直接包含 `default.xex` 的那层为准，PS4 作品以直接包含 `eboot.bin` 的那层为准。
3. **复制里面的全部内容。** 放到对应的 `game-data/<游戏 ID>/`，保留全部资源的文件名和相对层级，不要只复制入口程序。需要更新的作品按下面各自的版本要求处理。
4. **在启动器点“刷新”。** 选择游戏并启动。若此前选择过外部目录，先通过“游戏数据…”→“选择数据目录…”改选新位置。

以虫姬二为例：

```text
正确：game-data/futari/default.xex
      game-data/futari/media/...

多套一层：game-data/futari/解压目录/default.xex
```

已经多套一层时，可以直接在启动器选择那个实际包含入口文件的目录，无须重新解压。下载的压缩包名称、通过启动器选择的外层目录名称不影响识别；默认 `game-data/<游戏 ID>/` 路径及游戏内部文件名则按本文保留。程序会检查实际内容和版本，不是仅按名字识别。

## ISO 和 PKG 解包

已经有 `default.xex`／`eboot.bin` 和完整资源目录时，无须再次解包。ZIP／RAR 用常规解压软件完整展开；若得到 ISO／PKG，再按下面处理。

PS4 的已支持地区和版本可使用不同工具导出的完整游戏目录。程序可为 ELF 或明文 SELF，启动器按程序内容、游戏版本和运行资源识别。

如果已经合并了只调整固件或 SDK 版本标记的补丁，直接选择合并后的游戏目录即可。例如《绊地狱》的 01.00 本体叠加标为 01.01 的低固件补丁后，仍按 01.00 运行。

### Xbox 360：Extract Xbox 360

1. 双击程序包中的 `tools/Extract-Xbox360.exe`。
2. 点击 **Browse…** 选择 ISO，再点 **Extract**。需要更改新文件夹的位置时，点击 **Location…**。
3. 完成后点击 **Open game files**。在启动器选择这个目录，或按游戏将里面的内容复制到 `game-data/futari/`、`game-data/espgaluda2/`、`game-data/sdoj/`。

### PS4：Extract PS4

1. 双击程序包中的 `tools/Extract-PS4.exe`。
2. 点击“Browse…”选中本体 PKG。工具会填好一个新输出目录，可用“Location…”更改输出位置，再点击“Extract”。
3. 完成后点击“Open game files”，将打开目录**里面的全部文件和文件夹**复制到对应的 `game-data/<游戏>/`。
4. 有更新 PKG 时，用同一工具另行解包，再将更新提取的全部内容覆盖到本体目录，替换同名文件、保留本体独有文件。
5. 在启动器点“刷新”并启动。以 ESP Ra.De. 为例，最终直接看到 `game-data/esprade/eboot.bin` 和 `game-data/esprade/sce_sys/param.sfo`。

本体和更新分别使用新输出目录。实际游戏文件在输出目录的 `uroot/` 中；“Open game files”会直接打开这一层。所需组件在 `tools/pkgtool/`，保留整个 `tools/` 文件夹。

从 PS4 导出的已解密数据可以直接放入对应的 `game-data/<游戏>/`，或在启动器选择包含 `eboot.bin` 和 `sce_sys/param.sfo` 的目录。持有原始光盘 ISO 时，请先从主机导出已解密的游戏文件。

PKG passcode 通常保留默认的 32 个零；只有 PKG 使用其他 passcode 时才修改，它与 ZIP／RAR 的解压密码不同。解包失败时，窗口显示原因，详细输出在新目录的 `extract.log`。原始 PKG 保持不变。

#### 高级用法：脚本

在程序包根目录打开 PowerShell，替换以下输入和输出路径。脚本会自动找到随包的 PkgTool：

```powershell
.\tools\Extract-Ps4Pkg.ps1 -InputPkg "D:\Games\base.pkg" -OutputDir "D:\GameExtract\base"
.\tools\Extract-Ps4Pkg.ps1 -InputPkg "D:\Games\update.pkg" -OutputDir "D:\GameExtract\update"
```

源码仓库中的脚本位于 `tools/Extract-Ps4Pkg.ps1`；开发环境依赖准备见 `tools/README.md`。可用 `-PkgTool` 指定外部工具、`-Passcode` 指定 PKG passcode。

### Xbox 360 XBLA：狱门山

先解压 ZIP／RAR。若里面是一个长文件名、没有扩展名的大文件，用随包的 `tools/Extract-XBLA.exe` 提取：

1. 双击工具，点击 **Select package...**，选择这个内容包。
2. 选择输出位置，工具会创建新的 `xbla-extracted` 文件夹。
3. 完成后点击 **Open game files**，把里面的全部内容复制到 `game-data/guwange/`。该目录应直接包含 `default.xex`、`module/`、`game_res/` 和 `res/`。
4. 在启动器点击“刷新”，选择狱门山并启动。

使用本体 0.0.0.4，不叠加 Title Update。自动化提取仍可使用仓库中的 `tools/Extract-Xbla.ps1` 或随包的同名脚本。

完成后直接选择 `D:\GameExtract\guwange`，或把里面全部内容复制到 `game-data/guwange/`。不要把整个容器改名成 `default.xex`。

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

`496F...` 是 Black Label，`9893...` 是 Ver.1.01，两项可分别安装。首次启动会自动解包，之后直接使用准备好的内容。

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

选中虫姬二后点击启动器底部“详情”，可以看到实际 DLC 查找目录及 Black Label／Ver.1.01 的识别状态。显示缺文件或哈希不匹配时，补齐对应资源。

<a id="espgaluda2"></a>

### エスプガルーダII ブラックレーベル（espgaluda2）

```text
game-data/espgaluda2/
  default.xex
  dat00.xex
  dat11.xex
  ...
```

保留全部 `dat*.xex` 和原始资源目录，不要只提取 `default.xex`。`espgaluda2` 是完整游戏的数据位置，不是单独存放 Black Label DLC 的目录。

<a id="sdoj"></a>

### 怒首領蜂最大往生（sdoj）

Windows 下 eandis 版手柄无响应时，右键游戏卡片，选择「eandis 手柄输入 → XInput」。使用街机摇杆时可以尝试 SDL。选择「跟随 eandis 设置」即可恢复。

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

保留全部 29 个文件及内部目录。这四个 DLL 是原始 Xbox 游戏模块，不是 Windows 程序，不要替换成运行程序目录里的同名组件。不要混入 `default.xexp` 或 `module/*.dllp` 更新文件；如果已有混合版本，从保留的本体重新提取到新目录。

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

把本体目录**内部的全部内容**放进 `game-data/ketsui/`，让 `eboot.bin` 直接位于其中。安装更新时，把更新目录**内部的全部内容**覆盖到同一目录。

在启动器选择含 `eboot.bin` 的目录。「详情」里可以查看识别到的版本。

如果本体和更新分别在 `CUSA09062-app/` 和 `CUSA09062-patch/`，先将本体的内容复制到新目录，再覆盖更新的内容。想退回 01.00 时，重新提取完整本体到新目录。存档与录像在 `user-data/ketsui/`。

**X Arrange (Xbox 360) 曲集（可选）**

1. 用 `tools/Extract-Xbox360.exe` 解包 Xbox 360 版绊地狱 Extra 的 ISO。
2. 将 `Data/sd/MOD/` 下全部 13 个 `kkj_arr_*.xma` 复制到绊地狱的 `x-arrange/`。使用自选数据目录时，将 `x-arrange/` 放在 `eboot.bin` 旁边。
3. 启动游戏，在 **BGM SET** 选择 **X Arrange (Xbox 360)**。

已验证 PS4 01.00 和 01.02。01.03 会在启动时检查是否可以启用这套曲集。

<a id="daioujou"></a>

### 怒首領蜂 大往生 臨廻転生（daioujou）

支持 **CUSA32997／01.00 本体或 01.04 完整合并数据**。两版均支持社区排行榜和录像；01.00 不能播放较新版游戏录制的录像。01.00 直接使用完整本体目录；使用 01.04 时将更新覆盖到同一目录。以下为更新后的结构：

```text
game-data/daioujou/
  eboot.bin
  daioujou_01000.prx
  daioujou_01010.prx
  ...
```

选择直接包含 `eboot.bin` 的目录，保留全部游戏模块和资源。单独的补丁目录不等于完整合并数据。

安装 [PS2 版大往生镜像](#daioujou-ps2)后，可在 PS4 版的 **DIRECT MENU** 选择 **DEATH LABEL**。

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

PS4 作品首次启动时自动生成 `prepared/` 下的运行文件，原始游戏数据不变；这些生成物无须手工放进游戏数据目录。ESP Ra.De. 的存档、下载录像与设置位于 `user-data/esprade/`。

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

支持 **韩版 CUSA10207／01.00 本体**和**日版 CUSA05429／01.07 合并补丁**。两版共用社区排行榜，可以互相下载录像。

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

用 `tools/Extract-PS4.exe` 提取 PKG，日版同时选择本体和 01.07 补丁。已有主机导出数据时，使用解包后的目录。把包含 `eboot.bin` 的目录选为游戏数据目录，或将该目录的内容复制到 `game-data/garegga/`。存档、录像和设置位于 `user-data/garegga/`。

## 街机游戏

<a id="donpachi"></a>
### 首领蜂（donpachi）

1. 下载 CapsLock4284 提供的 Windows ZIP，解压到 `external/DonPachi-Recomp/`。解压后，`donpachi.exe` 和 `EVAC-Setup.txt` 在同一层。[DonPachi Recomp 官方发布页](https://github.com/CapsLock4284/DonPachi-Recomp/releases/latest)
2. 把美版 `donpachi.zip` 放入 `game-data/donpachi/`，或在《首领蜂》的「游戏数据」处选择这个 ZIP。
3. 在启动器选择全屏或窗口模式后点击「启动游戏」。按键和窗口缩放可在游戏内调整，设置与 EEPROM 保存在 `user-data/donpachi/default/`。

<a id="dodonpachi"></a>

### 怒首领蜂（dodonpachi）

1. 下载 CapsLock4284 的 Windows 版，解压到 `external/DoDonPachi-Recomp/`，确认 `ddonpach.exe`、`SDL2.dll` 与 `EVAC-Setup.txt` 在同一层。[DoDonPachi Recomp 官方发布页](https://github.com/CapsLock4284/DoDonPachi-Recomp/releases/latest)
2. 在「游戏数据」中选择国际版、日版或合并版的 ZIP。也可以将压缩包放入 `game-data/dodonpachi/`。如果日版拆分包里只有两颗程序 ROM，请把国际版母包 `ddonpach.zip` 放在旁边。
3. 使用合并包时，在游戏菜单的 **VERSION** 中切换国际版与日版。设置与 EEPROM 保存在 `user-data/dodonpachi/default/`。如果已经用上游程序导入过数据，启动器也能识别其程序目录中的数据文件。

<a id="esprade-arcade"></a>

### ESP Ra.De.（街机版）

1. 将 [CapsLock4284 的 ESP Ra.De. Recomp](https://github.com/CapsLock4284/ESPRaDe-Recomp/releases/latest) 解压到 `external/ESPRaDe-Recomp/`。Windows 下请将 `esprade.exe`、`SDL2.dll` 与 `EVAC-Setup.txt` 放在同一层。Linux 需要 SDL2。上游 v0.3.1 需要 glibc 2.43，较旧的发行版请自行编译上游程序。
2. 在「游戏数据」中选择 ZIP，或将国际版／合并包 `esprade.zip`、日版 `espradej.zip` 放入 `game-data/esprade-arcade/`。日版拆分包需要同目录下的国际版母包。PS4 版使用独立的数据目录。

## PS2 游戏

选中游戏，点击「游戏数据 → 导入记忆卡存档…」，选择同一游戏、同一地区的 `.psu` 文件。存档会写入当前玩家的 `mc0` 目录。如有同名存档，启动器会先备份并显示备份路径。请在游戏内读取记忆卡，即时存档不受影响。

在“游戏数据…”→“选择光盘镜像…”中选择 ISO 或由同一张盘制作的 CHD。四款 PS2 游戏都可直接读取 CHD。也可将镜像放入对应的数据目录，文件名不限。ZIP 或 7z 需要先解压。如果同一个目录里同时有两种格式，用文件选择器指定其中一份。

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

支持 PS2 美版（SLUS-20780，1.01）的 ISO 和 CHD。

```text
game-data/rtype-final/
  R-Type Final (USA).iso
```

## 无法识别时怎么检查

**只有 ISO、PKG 或 ZIP 文件，能直接选吗？**

PS2 将 ISO 或 CHD 放到对应游戏目录。Xbox 360 ISO／PS4 PKG 按上面的步骤提取；ZIP／RAR 先解压，再按各游戏的目录结构放置。

**文件夹一定要叫表里的名字吗？**

使用默认路径时按 `game-data/futari` 等固定位置放置。通过“选择数据目录…”指定外部位置时，最外层文件夹可自定义名称，支持中文和空格；里面的游戏文件名与相对层级须保留。

**文件都有了，为什么还提示缺少数据？**

先确认没有多套一层。例如实际入口在 `game-data/sdoj/解压目录/default.xex`，应选择这个“解压目录”，或将其中的完整内容放到 `game-data/sdoj/`。启动器可提示浅层候选位置，但不会自动改选；选择后仍须完成数据校验。也可检查启动器是否仍指向此前选过的外部路径。

**版本不支持，是改文件名就可以吗？**

不能。目录扫描检查所需文件及大小，启动前还会核对文件内容的 SHA-256。相同标题、相同文件名也可能对应不同版本；缺件应补齐对应版本，版本不符应使用支持的数据。开发者可在各 `games/<游戏 ID>/data.json` 中查看精确清单。

**更新程序时要重新放游戏吗？**

在原合集目录覆盖更新会继续使用原有游戏数据。若换了安装位置，可保留原数据目录并重新选择；配置、存档和录像整体转移 `user-data/`。旧版根目录的 `config.ini` 若尚未迁移，也需一并保留，启动器会自动迁入新位置。
