<p align="center">
  <img src="launcher/branding/evac-logo.png" width="220" alt="EVAC PC LABEL">
</p>

<p align="center">
  <a href="README.md">English</a> · <a href="README.zh-CN.md">简体中文</a>
</p>

EVAC PC LABEL 是一个开源的经典 STG 移植项目。用同一个 PC 启动器就能玩《虫姬二》《大往生》《铸蔷薇》等游戏，涵盖 Xbox 360、PS4、PS2 和街机版。**游戏数据需自备。**

<p align="center">
  <strong>下载 v0.11.3</strong> ·
  <a href="https://github.com/zxl0714/EVAC-PC-LABEL/releases/download/v0.11.3/EVAC-PC-LABEL-v0.11.3-win-x64.zip">Windows x64（ZIP）</a> ·
  <a href="https://github.com/zxl0714/EVAC-PC-LABEL/releases/download/v0.11.3/EVAC-PC-LABEL-v0.11.3-linux-x64.tar.gz">Linux x64（实验性支持，tar.gz）</a> ·
  <a href="docs/RELEASE_NOTES_v0.11.3.md#简体中文">更新说明</a>
</p>

<p align="center">
  <a href="#开始游玩">开始游玩</a> ·
  <a href="#支持游戏">游戏列表</a> ·
  <a href="#更新">更新</a> ·
  <a href="#遇到问题">遇到问题</a> ·
  <a href="#新版启动器预览">新版启动器</a> ·
  <a href="#延迟与性能">延迟测试</a>
</p>

## 开始游玩

1. 把压缩包解压到有写入权限的文件夹。Windows 双击 `EVAC PC LABEL.exe`，Linux 运行 `EVAC PC LABEL`。点右上角的 **CN** 切换中文。
2. [查一下游戏支持的版本](#支持游戏)。在启动器里选中游戏，点「游戏数据…」，选择游戏目录、光盘镜像或 ROM 压缩包。街机版还需安装对应的 Recomp 程序。
3. 点「启动游戏」。第一次启动要校验文件，会慢一些。

<p align="center">
  <a href="docs/images/launcher.png"><img src="docs/images/launcher.png" width="720" alt="游戏库中的全部 16 张卡片，已选中《最大往生》，左下角可切换 EVAC 与 eandis 版"></a><br>
  <em><a href="#新版启动器预览">v0.11.4 启动器预览</a> · 16 款游戏及版本一览。v0.11.3 仍使用旧版界面。</em>
</p>

## 支持游戏

点游戏名可查看支持的地区、版本和目录示例。

| 平台 | 所需文件 | 游戏 |
| --- | --- | --- |
| Xbox 360 | 含 `default.xex` 的完整游戏目录 | [虫姬二](docs/GAME_DATA.md#futari) · [ESPGaluda II](docs/GAME_DATA.md#espgaluda2) · [最大往生](docs/GAME_DATA.md#sdoj)（另有 eandis 的 [SDOJ-Recomp](https://github.com/eandis/SDOJ-Recomp)） · [狱门山](docs/GAME_DATA.md#guwange) |
| PS4 | 含 `eboot.bin` 和 `sce_sys/` 的完整游戏目录 | [绊地狱](docs/GAME_DATA.md#ketsui) · [大往生](docs/GAME_DATA.md#daioujou) · [ESP Ra.De. Ψ](docs/GAME_DATA.md#esprade) · [弹铳](docs/GAME_DATA.md#feveron) · [空战之路](docs/GAME_DATA.md#garegga) |
| PS2 | ISO 或 CHD 光盘镜像 | [ESPGaluda](docs/GAME_DATA.md#espgaluda) · [铸蔷薇](docs/GAME_DATA.md#ibara) · [大往生 (PS2)](docs/GAME_DATA.md#daioujou-ps2) · [R-Type Final](docs/GAME_DATA.md#rtype-final) |
| 街机 | ROM 压缩包（ZIP）和对应的 Recomp 程序 | [首领蜂](docs/GAME_DATA.md#donpachi)（CapsLock4284 的 [DonPachi Recomp](https://github.com/CapsLock4284/DonPachi-Recomp)） · [怒首领蜂](docs/GAME_DATA.md#dodonpachi)（CapsLock4284 的 [DoDonPachi Recomp](https://github.com/CapsLock4284/DoDonPachi-Recomp)） · [ESP Ra.De.](docs/GAME_DATA.md#esprade-arcade)（CapsLock4284 的 [ESP Ra.De. Recomp](https://github.com/CapsLock4284/ESPRaDe-Recomp)） |

游戏文件也可以直接放进 `game-data/` 下的对应文件夹。例如《虫姬二》的 `default.xex` 和 `media/` 都放在 `game-data/futari/` 里。放好后回到启动器按 `F5` 刷新。

Windows 下用 `tools/Extract-Xbox360.exe` 解包 Xbox 360 ISO，`tools/Extract-XBLA.exe` 解包 XBLA，`tools/Extract-PS4.exe` 解包 PS4 PKG。Linux 可从「游戏数据…」导入。[v0.11.3 解包与 DLC 说明](https://github.com/zxl0714/EVAC-PC-LABEL/blob/v0.11.3/docs/GAME_DATA.md)

PS2 和 PS4 游戏需要 Vulkan 1.3。Xbox 360 游戏在 Windows 上使用 Direct3D 12 或 Vulkan，在 Linux 上使用 Vulkan。[Linux 系统要求（英文）](docs/LINUX.md#run)

## 配置与存档

- **改键**　方向键移动，`Z`、`X`、`C`、`V` 对应手柄的四个主按钮，`Enter` 是 Start。点「输入设置」可修改键盘、手柄和摇杆的按键。[按键与游戏设置](https://github.com/zxl0714/EVAC-PC-LABEL/blob/v0.11.3/docs/SETTINGS.md#配置与操作)
- **PS2 存档**　游戏中按 `F5` 打开即时存档菜单。要导入记忆卡存档，点「游戏数据… → 导入记忆卡存档…」，选择和游戏地区一致的 `.psu` 文件，再进游戏读档。
- **社区排行榜**　联网默认开启，无须注册。第一次玩之前，记得把右上角的 `Player` 改成自己的昵称并保存。[查看支持的榜单和录像功能](docs/SETTINGS.md#社区排行榜)

## 更新

点右上角的红点，等下载完成后选择「重启并更新」。

手动更新时，先退出游戏和启动器，备份 `user-data/`。把[新版压缩包](https://github.com/zxl0714/EVAC-PC-LABEL/releases/latest)解压到原启动器所在的文件夹，覆盖同名文件。原来的 `game-data/` 和 `user-data/` 都要保留。

## 遇到问题

游戏打不开，先[检查文件和版本](docs/GAME_DATA.md#无法识别时怎么检查)。Windows 提示 Vulkan 错误时，参见 [Vulkan 启动问题](docs/SETTINGS.md#windows-上排查-vulkan-启动失败)。

需要帮忙排查时，选中出问题的游戏，点「上传日志」。新版启动器的入口在「设置 → 反馈 / 提交 Bug」。请把上传后拿到的编号发到 [GitHub Issues](https://github.com/zxl0714/EVAC-PC-LABEL/issues)，写明游戏、模式和出问题前的操作。

## 新版启动器预览

以下是 `main` 分支上的改动，计划随 v0.11.4 发布。

| [卡片右下角的详情（Details）](docs/images/launcher-details.png) | [齿轮 → 游戏数据（Game data）](docs/images/launcher-data.png) |
| --- | --- |
| [![《最大往生》的 EVAC 与 eandis 版本、系统说明及排行榜入口](docs/images/launcher-details.png)](docs/images/launcher-details.png) | [![全局游戏数据目录、单款游戏和 DLC 的独立路径](docs/images/launcher-data.png)](docs/images/launcher-data.png) |

- **切换版本**　《最大往生》卡片左下角会显示当前版本。点 **EVAC** 或 **eandis**，在想用的版本旁点「选用」。没装过就先点「安装」。也可以从「详情 → 运行版本」切换。
- **查榜和看录像**　在「详情 → 社区排行榜」里下载录像。「本地录像」可以离线查看成绩、校验录像文件的 SHA-256。Windows 版能播放《最大往生》部分榜单的录像，播放前请先切回 **EVAC**。
- **沿用旧游戏库**　点右上角齿轮，打开「游戏数据」，选择原来的 `game-data` 文件夹，点「保存设置」。也可以只给某款游戏改目录。
- **备份和回退**　在[备份与恢复](docs/SETTINGS.md#存档设置与第三方程序备份)里备份存档、设置和录像。把第三方程序的压缩包拖进游戏库就能离线安装。想换回上一版，也在「备份与恢复」里操作。
- **Linux**　可以切换到 cerroverb 移植的[《虫姬二》](https://github.com/cerroverb/futari-linux)和 [ESPGaluda II](https://github.com/cerroverb/espgaluda2-recomp)。[画面设置](docs/SETTINGS.md#linux-第三方画面设置)

## 延迟与性能

[NEO 模式](docs/SETTINGS.md#neo-模式) · [最大往生 Frame Delay](docs/SETTINGS.md#最大往生-frame-delay) · [G2 Frame Delay](docs/SETTINGS.md#g2-frame-delay) · [AMD Anti-Lag 2](docs/SETTINGS.md#amd-radeon-anti-lag-2) · [测试方法](docs/PERFORMANCE.md)

<details>
<summary>查看与 Xenia、shadPS4 和 PCSX2 的输入延迟及 CPU 占用对比</summary>

测试机为 i7-13700KF 和 RTX 4080。延迟为从电脑收到输入到 Windows 显示事件之间的平均估算值，单位为毫秒，设备上报和显示器响应时间另计。CPU 占用按等效逻辑核数计算。测试使用默认设置 `vsync = false` 和 `reflex = auto`，支持的 NVIDIA 显卡自动启用 Reflex。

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

</details>

## 开发与致谢

Xbox 360 和 PS2 游戏采用静态重编译。PS4 游戏通过专用运行时执行原始 x86-64 代码，必要时转换不兼容的 CPU 指令。

[从源码构建 Windows 或 Linux 版（英文）](docs/BUILDING.md) · [在 Linux 上运行（英文）](docs/LINUX.md) · [命令行启动](docs/CLI.md)

[开发说明](FOR_AGENT.md) · [贡献约定](AGENTS.md) · [实施计划](docs/IMPLEMENTATION_PLAN.md)

第三方项目接入　[项目注册与在线目录](docs/PROVIDERS.md) · [社区 SDK](docs/COMMUNITY_SDK.md) · [接入 EVAC-PC-LABEL 社区 HTTP API（英文）](docs/COMMUNITY_INTEGRATION.md)。

项目基于 [ReXGlue](https://github.com/rexglue/rexglue-sdk) 和 [Xenia](https://github.com/xenia-project/xenia) 的相关组件、源自 [shadPS4](https://github.com/shadps4-emu/shadPS4) 的图形组件，以及 [PS2Recomp](https://github.com/ran-j/PS2Recomp)、[paraLLEl-GS](https://github.com/Arntzen-software/parallel-gs)、[SDL](https://github.com/libsdl-org/SDL) 等开源项目。[源码来源](docs/SOURCE_ORIGINS.json) · [ReXGlue 许可](third_party/rexglue/LICENSE) · [PS4 组件声明](third_party/ps4/THIRD_PARTY_NOTICES.txt) · [PS2 组件声明](third_party/ps2/THIRD_PARTY_NOTICES.txt) · [素材来源](launcher/artwork.json)

各组件保留各自许可证。发行包的 `licenses/` 包含许可证，`SOURCE.txt` 提供对应源码与构建说明。
