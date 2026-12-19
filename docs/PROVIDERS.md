# 第三方运行版本注册（格式 1）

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

红点表示当前选择的第三方版本有更新，绿点表示同一游戏的其他已安装版本有更新。两种提示可以同时出现。内置 EVAC 沿用启动器的更新入口。自动检查遵循 `[collection] check_for_updates`，成功结果缓存六小时。手动安装的旧版如果没有可识别的版本号，可以选择「安装最新版」，之后按安装记录检查更新。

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
- **存档**　不复制或转换存档。Futari 默认使用 `~/.local/share/futari`，ESPGaluda II 使用程序旁的 `user_data`。备份时请单独保留。两个项目使用自己的设置，非默认 `--profile` 会报错。没有接入 EVAC 的在线分数或录像服务。
- **旧配置**　街机的游戏 ID、地区 ROM、INI 和 EEPROM 路径不变。最大往生继续使用 `[game.sdoj]` 中的 `eandis` 和原输入配置。Windows 忽略 Linux 选择键。

## 在 Linux 本地注册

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
      "builds": {"linux-x64": "demo"},
      "data": "roms"
    }
  ]
}
```

此例会新增游戏卡片。将程序放到 `external/demo/demo`，数据放到 `external/demo/roms/demo.zip`。可用 `"./EVAC PC LABEL" --game demo-arcade` 启动。

1. **作品与版本**　`title` 标识作品，`edition` 对应游戏 ID。新增平台时沿用作品 ID，声明新的版本 ID、名称、平台和入口文件。不同平台保留独立卡片和数据目录。版本 ID 限 1 到 64 个小写 ASCII 字母、数字、连字符或下划线。
2. **封面**　新版可提供 `user-data/covers/` 下的 PNG 或 JPEG，宽高各不超过 4096 像素。省略 `cover` 时优先复用与作品 ID 对应的内置封面。没有可用图片时显示平台与名称。已有版本的其他实现沿用原卡片和封面。
3. **运行实现**　同一版本可登记多个不同的 `id` 和安装目录。已有 Xbox 360 游戏（保留原 eandis 配置的最大往生除外）只需在 `providers` 中添加条目，省略 `editions`，将 `title` 和 `edition` 都写成原游戏 ID，例如 `futari`。内置游戏默认使用 EVAC，新增版本默认选择第一个匹配架构的实现。
4. **构建**　同一项目有多个 CPU 架构时，在 `builds` 中分别列出 `linux-x64` 和 `linux-arm64` 的程序文件名。工作目录为可执行文件所在目录。清单不能指定 Shell 命令或任意参数。
5. **数据**　默认 `dataMode` 为 `adjacent`，程序自行读取旁边的 `data` 子目录。支持 ReXGlue 数据参数的项目可以声明 `"dataMode": "game_data_root"`，缺少独立数据时使用已配置的目录或 `game-data/<edition>/`。内置 Xbox 360 游戏以 `default.xex` 为入口。

注册文件无效时整份本地清单会被忽略，启动器向标准错误输出原因。已经指定但不可用的实现会报错，避免误用其他存档。可删除对应的 `linux_provider` 键恢复默认。第三方程序具有当前用户的系统权限，注册清单不会对程序进行隔离。
