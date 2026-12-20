# 第三方运行版本注册（格式 1）

[English](PROVIDERS.en.md) · [社区 SDK](COMMUNITY_SDK.md)

## 使用已有版本

EVAC 将六个项目的[注册清单](../launcher/providers.json)编进启动器，可离线读取。清单不含第三方二进制、ROM、ISO 或存档。只运行可信的程序，使用自己持有的游戏数据。

| 游戏 ID | 项目 | 安装目录（相对合集） | 选择方式 |
| --- | --- | --- | --- |
| donpachi | [DonPachi](https://github.com/CapsLock4284/DonPachi-Recomp) | `external/DonPachi-Recomp/` | 原街机条目 |
| dodonpachi | [DoDonPachi](https://github.com/CapsLock4284/DoDonPachi-Recomp) | `external/DoDonPachi-Recomp/` | 原街机条目 |
| esprade-arcade | [ESP Ra.De.](https://github.com/CapsLock4284/ESPRaDe-Recomp) | `external/ESPRaDe-Recomp/` | 原街机条目 |
| sdoj | [SDOJ](https://github.com/eandis/SDOJ-Recomp) | `external/SDOJ-Recomp/` | EVAC / eandis |
| futari | [futari-linux](https://github.com/cerroverb/futari-linux/releases/latest) | `external/futari-linux/` | 游戏详情（仅 Linux 可选） |
| espgaluda2 | [espgaluda2-recomp](https://github.com/cerroverb/espgaluda2-recomp/releases/latest) | `external/espgaluda2-recomp/` | 游戏详情（仅 Linux 可选） |

点击游戏卡片右下角的「详情」，查看全部已注册的运行版本。彩色标签表示支持该系统，灰色线框表示不支持。当前系统或处理器架构不受支持时，仍可点击项目名访问主页，但无法安装、更新或选用该版本。启动器会逐个游戏保存选择，直接启动、大屏模式和命令行都会沿用。各版本旁的按钮可以一键安装或更新对应项目，安装不会替你切换版本。安装只下载第三方程序和运行库，游戏数据仍需自行提供。点击卡片外链图标可直达项目主页。详情页的攻略按游戏版本和模式分为两层标签，切换标签不会改动运行版本。

红点表示当前选择的第三方版本有更新，绿点表示同一游戏的其他已安装版本有更新。两种提示可以同时出现。内置 EVAC 沿用启动器的更新入口。默认每次启动时，启动器都会在后台检查已安装的第三方版本。详情页的「上次检查」显示最近一次成功检查的日期，「最后更新」显示最新兼容版本的发布日期。检查失败时保留上次成功的结果，失败原因会在项目下方短暂显示。设置 `[collection] check_for_updates = false` 可关闭自动检查。未安装时可点击「安装」，安装完成后按钮变为不可点击的「已安装」。发现新版本后点击「更新」即可升级。手动安装的版本如果缺少可识别的版本号，启动器会提示无法比较版本。

安装器只使用注册仓库的 GitHub 最新正式发行包，匹配当前平台，校验大小与 SHA-256 后再替换程序。Windows 使用 win64 或 win-amd64 ZIP（eandis 默认标准版），Linux 使用对应架构的 tar.gz。注册项目请使用数字版本标签（例如 `v1.2.3` 或 `v1.2.3-linux`），保证同一平台只有一个匹配包。自定义项目须遵循支持的程序和运行库布局，特殊依赖可手动安装。

手动安装时可将 Linux x64 发布包完整解压到表中目录，保留运行库和执行权限。可执行文件可直接放在该目录，也可放在唯一一层子目录。若有多个子目录包含同名程序，请明确保留要启动的版本。是否支持 ARM64 由各项目声明，当前 EVAC Linux 启动器仍只构建 x86-64。

Linux 也可以右键点击游戏卡片，选择「游戏详情」。选择 EVAC 即可恢复默认。也可以编辑 `user-data/config.ini` 对应的已有节，避免重复添加节或键。

```ini
[game.futari]
linux_provider=cerroverb.futari

[game.espgaluda2]
linux_provider=cerroverb.espgaluda2
```

- **数据选择**　命令行的 `--data-dir` 仅对本次生效。否则保留程序旁的已解包数据（Futari 的 `game_root` 或 ESPGaluda II 的 `game_data`）及上游的 ISO 首次解包流程。没有独立数据时，通过 `--game_data_root` 传入 EVAC 的数据目录。空目录不会遮住 EVAC 数据。启动器只检查入口文件，完整性由上游验证。DLC 按上游说明单独配置。
- **存档**　不复制或转换存档。Futari 默认使用 `~/.local/share/futari`，ESPGaluda II 使用程序旁的 `user_data`。启动器可备份这些默认目录。自定义目录需要单独保留。可在画面设置中逐个开启 cerroverb 窗口与垂直同步选项。其他设置仍由项目管理，非默认 `--profile` 会报错。没有接入 EVAC 的在线分数或录像服务。
- **最大往生**　默认独立存档，可选择[共享存档副本](SETTINGS.md#最大往生共享存档副本实验)。仅限 EVAC 和 eandis，未确认进度与录像的跨版本兼容性。
- **旧配置**　街机的游戏 ID、地区 ROM、INI 和 EEPROM 路径不变。最大往生继续使用 `[game.sdoj]` 中的 `eandis` 和原输入配置。Windows 忽略 Linux 选择键。

## 在线项目目录

向 [registry/providers.json](../registry/providers.json) 提交与下文相同格式的增量条目。默认地址指向上游 main 分支的该文件。合并后，已支持目录的启动器可以获取新项目，无须为每个项目发布新版启动器。六个内置项目的更新在 bundled 中维护，离线时可用本地缓存或内置版本。

自动同步遵循 `[collection] check_for_updates`，缓存六小时。打开「设置 → 社区与项目 → 刷新项目目录」可立即同步。重启启动器载入已验证的目录。同步只更新清单，不会自动下载、安装或运行第三方程序。

可在 `[collection]` 下设置 `provider_catalogue` 指向自托管 HTTPS JSON 地址，留空禁用。不同来源不复用缓存。缓存位于 `user-data/providers-online.cache`。网络故障、格式错误或项目 ID、安装目录冲突时保留本地清单，失败的下载不会替换旧缓存。合并后的条目总数上限 128，单份清单上限 256 KiB。

## 在 Windows 和 Linux 本地注册

在合集下新建 `user-data/providers.json`，使用 UTF-8，最多 256 KiB。重启启动器读取。以下是示例项目，请替换为实际仓库和文件名。

```json
{
  "format": 1,
  "editions": [
    {
      "id": "demo-arcade",
      "title": "demo",
      "name": "Demo Arcade",
      "platform": "arcade",
      "marker": "demo.zip",
      "cover": "demo.png"
    }
  ],
  "providers": [
    {
      "id": "example.demo",
      "title": "demo",
      "edition": "demo-arcade",
      "adapter": "native",
      "repository": "example/demo",
      "directory": "demo",
      "builds": {"windows-x64": "demo.exe", "linux-x64": "demo"},
      "data": "roms"
    }
  ]
}
```

此例会新增游戏卡片。Windows 将程序放到 `external/demo/demo.exe`，Linux 放到 `external/demo/demo`，数据放到 `external/demo/roms/demo.zip`。可用 `& ".\EVAC PC LABEL.exe" --game demo-arcade`（PowerShell）或 `"./EVAC PC LABEL" --game demo-arcade`（Linux）启动。

1. **作品与版本**　`title` 标识作品，`edition` 对应游戏 ID。新增平台时沿用作品 ID，声明新的版本 ID、名称、平台和入口文件。不同平台保留独立卡片和数据目录。版本 ID 限 1 到 64 个小写 ASCII 字母、数字、连字符或下划线。
2. **封面**　新版可提供 `user-data/covers/` 下的 PNG 或 JPEG，宽高各不超过 4096 像素。省略 `cover` 时优先复用与作品 ID 对应的内置封面。没有可用图片时显示平台与名称。已有版本的其他实现沿用原卡片和封面。
3. **运行实现**　同一版本可登记多个不同的 `id` 和安装目录。已有 Xbox 360 游戏（保留原 eandis 配置的最大往生除外）只需在 `providers` 中添加条目，省略 `editions`，将 `title` 和 `edition` 都写成原游戏 ID，例如 `futari`。内置游戏默认使用 EVAC，新增版本默认选择第一个匹配架构的实现。
4. **构建**　同一项目有多个 CPU 架构时，在 `builds` 中分别列出 `windows-x64`（.exe）、`linux-x64` 和 `linux-arm64` 的程序文件名。工作目录为可执行文件所在目录。清单不能指定 Shell 命令或任意参数。
5. **数据**　默认 `dataMode` 为 `adjacent`，程序自行读取旁边的 `data` 子目录。支持 ReXGlue 数据参数的项目可以声明 `"dataMode": "game_data_root"`，缺少独立数据时使用已配置的目录或 `game-data/<edition>/`。内置 Xbox 360 游戏以 `default.xex` 为入口。

6. **社区**　需要使用玩家社区配置时可以声明 `"community": true`，详见[社区 SDK](COMMUNITY_SDK.md)。只有服务端已支持的游戏可以访问对应榜单。

注册文件无效时整份本地清单会被忽略，Windows 在启动器日志记录原因，Linux 向标准错误输出原因。已经指定但不可用的实现会报错，避免误用其他存档。可删除对应的 `windows_provider` 或 `linux_provider` 键恢复默认。第三方程序具有当前用户的系统权限，注册清单不会对程序进行隔离。

## 自主提交系统说明与兼容性声明

```json
{
  "format": 1,
  "editions": [{
    "id": "demo-arcade", "title": "demo", "name": "Demo",
    "platform": "arcade", "marker": "demo.zip",
    "tips": [{
      "edition": "Arcade", "mode": "Original",
      "text": {"en": "Scoring\nCollect stars.", "zh": "得分\n拾取星星。", "ja": "得点\n星を集めます。"}
    }]
  }],
  "providers": [{
    "id": "author.demo", "title": "demo", "edition": "demo-arcade",
    "repository": "example/demo", "directory": "demo", "adapter": "native", "data": "roms",
    "builds": {"windows-x64": "demo.exe", "linux-x64": "demo"},
    "saveFormat": "demo-save-v1", "replayFormat": "demo-replay-v1",
    "community": true, "leaderboard": "demo", "protocol": "native-v1"
  }]
}
```

新游戏在 editions 对应条目的 tips 中提交纯文本。edition 和 mode 决定两层页签，只有一个模式时隐藏第二层。mode 可省略，每组版本与模式只能出现一次。单个游戏最多 64 条，整个清单不超过 256 KiB。必须提供 en，缺少 zh、ja 或译文为空时回退英语。不要嵌入网页或脚本。请区分不同版本的规则，在正文末附可核实的资料来源。

saveFormat 和 replayFormat 分别标识存档和录像的二进制兼容组。格式变化时更换标识。未声明代表未知，悬停项目名可查看。相同声明不自动启用共享、覆盖或转换。未确认兼容的游戏应使用独立 leaderboard。它默认等于 title。protocol 与 replayFormat 搭配使用，详见 [SDK](COMMUNITY_SDK.md)。新游戏也可以只提供本地功能，去掉 community、leaderboard 和 protocol。

先在 user-data/providers.json 验证，提交时仅向 registry/providers.json 追加项目。在在线清单合入后移除重复的本地测试条目，手动刷新目录并重启。

## 维护已有项目

在线目录中，新增项目放在 `providers`，后续修改原条目即可。更新内置项目时，在 `bundled` 数组中按原 ID 填写一条记录。保留其他项目的条目。旧启动器可忽略这个数组。示例为单个更新条目。

```json
{"id":"cerroverb.futari","repository":"cerroverb/futari-linux","builds":{"linux-x64":"futari"}}
```

builds 按平台合并，未列出的平台沿用内置值。仓库允许在原账号下改名。目录、适配器、游戏身份及存档文件名不可改。内置 native 还可以更新 dataMode、社区协议、榜单、兼容格式、managedSaves 和 playback。不要把本地项目 ID 或目录重复写入远端清单。无效更新会保留上次有效缓存。更新可执行文件名不会改名本地文件，需安装匹配的 Release。

## 托管存档

仅在程序支持 [SDK 存档接口](COMMUNITY_SDK.md) 时声明 `"managedSaves":true` 及 `saveFormat`。默认目录是 `user-data/provider-saves/<title>/<saveFormat>/<项目 ID>/`。在「设置 → 备份与恢复 → 第三方存档目录」可为同一 title 和 saveFormat 的项目选择相同目录。选择的是该项目名下的固定目录，不跟随它自己的选择。切回独立目录即可继续使用旧档，不自动合并、转换或删除。若目录所属项目下架或格式改变，请重新选择。共享后两个版本均能修改同一份数据，请先备份。

直接播放录像需另行声明 `"playback":true`、community 和 replayFormat，并接入播放回调。格式不符时不展示直接播放按钮。
