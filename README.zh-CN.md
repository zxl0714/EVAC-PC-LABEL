<p align="center">
  <img src="launcher/branding/evac-logo.png" width="260" alt="EVAC PC LABEL">
</p>

<p align="center">
  <a href="README.zh-CN.md">简体中文</a> · <a href="README.md">English</a>
</p>

EVAC PC LABEL 是将经典射击游戏移植到 PC 的开源项目，提供统一的启动器和游玩体验。Xbox 360 和 PS2 游戏采用静态重编译；PS4 游戏通过专用运行时执行原始 x86-64 代码，并在需要时转换不兼容的 CPU 指令。

<p align="center">
  <a href="https://github.com/zxl0714/EVAC-PC-LABEL/releases/latest"><strong>下载</strong></a> ·
  <a href="docs/GAME_DATA.md">游戏数据</a> ·
  <a href="docs/SETTINGS.md">设置与操作</a> ·
  <a href="docs/RELEASE_NOTES_v0.11.3.md#简体中文">v0.11.3 更新说明</a>
</p>

<p align="center">
  <a href="docs/images/launcher.png"><img src="docs/images/launcher.png" width="640" alt="EVAC PC LABEL 启动器的十五款游戏封面"></a>
</p>

## 延迟与性能

测试机为 i7-13700KF／RTX 4080。延迟为平均估算值（毫秒），CPU 为等效逻辑核数。三种平台都使用 `user-data/config.ini` 的 `[display]` 默认设置：`vsync = false`、`reflex = auto`。支持的 NVIDIA 显卡会自动启用 Reflex。

**Xbox 360**

虫姬二在游戏内选 0V，ESPGaluda II、最大往生和狱门山默认使用 0V（`frame_delay = 0`）。[Xenia](https://github.com/xenia-project/xenia) 使用原作档位。[虫姬二的 0V 菜单路径](docs/SETTINGS.md#虫姬二狱门山与-nvidia-reflex)

| 游戏 | 移植版延迟 | Xenia 延迟 | 移植版 CPU | Xenia CPU |
| --- | ---: | ---: | ---: | ---: |
| 虫姬二 | 10 | 36 | 0.07 | 1.28 |
| ESPGaluda II | 12 | 51 | 0.35 | 1.43 |
| 最大往生 | 13 | 69 | 0.37 | 3.48 |
| 狱门山 | 13 | 66 | 0.29 | 3.13 |

**PS4** · 五款游戏均使用默认 NEO 模式（`neo = true`）。

| 游戏 | 移植版延迟 | [shadPS4](https://github.com/shadps4-emu/shadPS4) 延迟 | 移植版 CPU | shadPS4 CPU |
| --- | ---: | ---: | ---: | ---: |
| 绊地狱 | 16 | 55 | 0.32 | 0.62 |
| 大往生 | 15 | 55 | 0.30 | 0.34 |
| ESP Ra.De. | 20 | 46 | 0.43 | 0.62 |
| 弹铳 | 17 | 46 | 0.36 | 0.66 |
| 空战之路 | 16 | 46 | 0.35 | 0.62 |

**PS2**

| 游戏 | 移植版延迟 | [PCSX2](https://github.com/PCSX2/pcsx2) 延迟 | 移植版 CPU | PCSX2 CPU |
| --- | ---: | ---: | ---: | ---: |
| ESPGaluda | 18 | 43 | 0.28 | 0.25 |
| 铸蔷薇 | 18 | 43 | 0.38 | 0.27 |
| 大往生 (PS2) | 17 | 26 | 0.26 | 0.54 |

延迟从输入到达电脑算到 Windows 显示事件。设备上报和显示器响应另计。[测试条件与计算方法 →](docs/PERFORMANCE.md)

## 支持游戏

| 平台 | 游戏 |
| --- | --- |
| Xbox 360 | [虫姬二](docs/GAME_DATA.md#futari) · [ESPGaluda II](docs/GAME_DATA.md#espgaluda2) · [最大往生](docs/GAME_DATA.md#sdoj)（可选用 eandis 的 [SDOJ-Recomp](https://github.com/eandis/SDOJ-Recomp)） · [狱门山](docs/GAME_DATA.md#guwange) |
| PS4 | [绊地狱](docs/GAME_DATA.md#ketsui) · [大往生](docs/GAME_DATA.md#daioujou) · [ESP Ra.De. Ψ](docs/GAME_DATA.md#esprade) · [弹铳](docs/GAME_DATA.md#feveron) · [空战之路](docs/GAME_DATA.md#garegga) |
| PS2 | [ESPGaluda](docs/GAME_DATA.md#espgaluda) · [铸蔷薇](docs/GAME_DATA.md#ibara) · [大往生 (PS2)](docs/GAME_DATA.md#daioujou-ps2) · [R-Type Final](docs/GAME_DATA.md#rtype-final) |
| 街机 | [首领蜂](docs/GAME_DATA.md#donpachi)（CapsLock4284 的 [DonPachi Recomp](https://github.com/CapsLock4284/DonPachi-Recomp)）· [怒首领蜂](docs/GAME_DATA.md#dodonpachi)（CapsLock4284 的 [DoDonPachi Recomp](https://github.com/CapsLock4284/DoDonPachi-Recomp)） · [ESP Ra.De.](docs/GAME_DATA.md#esprade-arcade)（CapsLock4284 的 [ESP Ra.De. Recomp](https://github.com/CapsLock4284/ESPRaDe-Recomp)） |

点击游戏名查看支持的版本、解包方法和目录示例。只需准备想玩的游戏数据。

## 开始游玩

Xbox 360 游戏在 Windows x64 上使用 Direct3D 12 或 Vulkan，在 Linux x86-64 上使用 Vulkan。PS4 和 PS2 游戏需要 Vulkan 1.3。[Linux 系统要求（英文）](docs/LINUX.md#run)

1. **下载并解压程序包**。在[发布页](https://github.com/zxl0714/EVAC-PC-LABEL/releases/latest)选择以 `-win-x64.zip`（Windows）或 `-linux-x64.tar.gz`（Linux）结尾的文件。发布页提供 SHA-256 校验文件，游戏数据自行准备。
2. **打开启动器**。Windows 上打开 `EVAC PC LABEL.exe`，Linux 上打开 `EVAC PC LABEL`。进入「设置 → 游戏数据」，选择已有 EVAC 根目录或 `game-data` 文件夹，也可以逐项指定路径并保存。Xbox 360 和 PS4 选择已解包的游戏目录。PS2 可点「选择光盘镜像…」选择 ISO 或 CHD。
3. **点击“启动游戏”**。首次启动会校验数据并自动准备运行文件；后续启动和更新会复用未变化文件的校验结果。

Windows 包还提供备用启动入口 `Launch.bat`、Xbox 360 ISO 提取工具 `tools/Extract-Xbox360.exe` 和 PS4 PKG 提取工具 `tools/Extract-PS4.exe`。Linux 可在启动器的「设置 → 游戏数据 → 更多操作」中导入这两种格式。[目录示例、XBLA 和 DLC 说明](docs/GAME_DATA.md)

点击卡片右下角的「详情」，可安装、更新或切换运行版本。卡片上的外链图标可直达第三方项目。查看攻略时，先选游戏版本，再选模式，即可查看对应的得分和奖命规则。切换攻略标签不会改变运行版本。启动器会记住每款游戏的选择。红点表示当前版本有更新，绿点表示其他已安装版本有更新。Linux 下的虫姬二和 ESPGaluda II 还可选择 cerroverb 的原生版本。「设置 → 备份与恢复」可备份已识别的第三方存档，支持托管存档的兼容版本还可以选择共用目录。[安装目录和第三方项目注册](docs/PROVIDERS.md)

在 `user-data/providers.json` 中可注册 Windows 和 Linux 项目。通过「设置 → 社区与项目 → 刷新项目目录」获取新增项目及已有项目的更新，重启后生效。刷新目录不会自动安装程序。

### 命令行启动

在 Windows 的合集目录打开 PowerShell，可用以下命令直接启动虫姬二。

```powershell
& '.\EVAC PC LABEL.exe' --game futari
```

在 Linux 的合集目录中运行 `"./EVAC PC LABEL" --game futari`。

换个游戏 ID 就能启动其他游戏，数据和存档与启动器共用。[游戏 ID 和可选参数](docs/CLI.md)

## 配置与存档

点击右上角的地球图标切换语言。点击齿轮进入设置，在「画面」中选择分辨率或全屏，在「输入设置」中修改键盘、手柄和摇杆绑定。游戏详情页的「社区排行榜」支持查看成绩、下载录像和校验本地录像。

- **操作**：方向键移动，`Z / X / C / V` 对应手柄四个主按钮，`Enter` 为 Start。[完整按键与特殊模式 →](docs/SETTINGS.md#配置与操作)
- **Radeon 玩家**可在 `[display]` 下设 `amd_anti_lag = true` 试用 Anti-Lag 2，标准包默认关闭。[设置说明](docs/SETTINGS.md#amd-radeon-anti-lag-2)
- **低延迟设置**：[NEO](docs/SETTINGS.md#neo-模式) · [最大往生 Frame Delay](docs/SETTINGS.md#最大往生-frame-delay) · [G2 Frame Delay](docs/SETTINGS.md#g2-frame-delay)
- **社区排行榜**：默认联网，无须注册。先把默认昵称 `Player` 改为自己的名字。[排行榜与录像 →](docs/SETTINGS.md#社区排行榜)
- 导入 [PS2 记忆卡存档](docs/GAME_DATA.md#ps2-游戏)时，选中游戏，点击「设置 → 游戏数据 → 更多操作 → 导入记忆卡存档…」，选择同一游戏、同一地区的 `.psu` 文件，再从游戏内菜单读档。
- **更新与备份**：下载好更新后，点击启动器右上角的红点，选择「重启并更新」。从 v0.10.8 Linux 测试版升级时，先关闭启动器和游戏，再把新包解压到原来放 `evac-pc-label` 的目录，覆盖同名文件。备份时保留整个 `user-data/`，其中包含配置、存档和录像。[更新说明 →](docs/SETTINGS.md#更新与备份)

## 遇到问题

打开「设置 → 反馈 / 提交 Bug」，填写问题描述。可移除默认选中的日志，也可附加文件。上传成功后，向 [Issues](https://github.com/zxl0714/EVAC-PC-LABEL/issues) 提供报告编号；如有画面异常，可附截图。

无法启动时也能上传日志。“详情”会显示缺少的数据或运行组件及处理方法。[数据识别与版本检查](docs/GAME_DATA.md#无法识别时怎么检查) · [Windows 上的 Vulkan 启动错误](docs/SETTINGS.md#windows-上排查-vulkan-启动失败)

需要补交文件时，选中对应游戏，点击“上传文件”。上传时可附留言，完成后可复制报告编号。

## 开发与致谢

[从源码构建 Windows 或 Linux 版（英文）](docs/BUILDING.md) · [在 Linux 上运行（英文）](docs/LINUX.md)

[开发说明](FOR_AGENT.md) · [贡献约定](AGENTS.md) · [实施计划](docs/IMPLEMENTATION_PLAN.md)

在做游戏重编译移植？[项目注册与在线目录](docs/PROVIDERS.md) · [社区 SDK](docs/COMMUNITY_SDK.md) · [接入 EVAC-PC-LABEL 社区 HTTP API（英文）](docs/COMMUNITY_INTEGRATION.md)。

项目基于 [ReXGlue](https://github.com/rexglue/rexglue-sdk) 和 [Xenia](https://github.com/xenia-project/xenia) 的相关组件、源自 [shadPS4](https://github.com/shadps4-emu/shadPS4) 的图形组件，以及 [PS2Recomp](https://github.com/ran-j/PS2Recomp)、[paraLLEl-GS](https://github.com/Arntzen-software/parallel-gs)、[SDL](https://github.com/libsdl-org/SDL) 等开源项目。[源码来源](docs/SOURCE_ORIGINS.json) · [ReXGlue 许可](third_party/rexglue/LICENSE) · [PS4 组件声明](third_party/ps4/THIRD_PARTY_NOTICES.txt) · [PS2 组件声明](third_party/ps2/THIRD_PARTY_NOTICES.txt) · [素材来源](launcher/artwork.json)

各组件保留各自许可证。发行包的 `licenses/` 包含许可证，`SOURCE.txt` 提供对应源码与构建说明。

### 第三方版本与备份

将可信的第三方 Release 压缩包拖入游戏库即可离线安装。进入「设置 → 备份与恢复」可回退第三方程序，或一起备份和恢复 EVAC 管理的存档、设置及下载的录像。详见[使用说明](docs/SETTINGS.md#存档设置与第三方程序备份)。新项目可在[注册清单](docs/PROVIDERS.md)提交系统说明、存档和录像格式及社区协议。
