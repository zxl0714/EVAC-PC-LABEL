# 命令行指南

[简体中文](CLI.md) · [English](CLI.en.md)

## 直接启动游戏

准备好游戏数据后，在合集目录用 PowerShell 运行。

```powershell
& '.\EVAC PC LABEL.exe' --game futari
```

Linux 下在合集目录运行以下命令。

```sh
'./EVAC PC LABEL' --game futari
```

换个游戏 ID 就能启动其他游戏，数据和存档与启动器共用。通过 `--game` 启动时也可以使用「输入设置」里绑定的「退出游戏」快捷键。退出后，调用脚本会继续执行。

命令提示符（CMD）的写法如下。

```bat
"EVAC PC LABEL.exe" --game futari
```

## 启动器大屏模式

点击启动器底部的 **大屏模式**，或在游戏库中按 `F11`。大屏里可选择 **桌面模式** 或再按 `F11` 返回。启动器会记住退出时的模式。

普通窗口和大屏都可用手柄十字键、左摇杆或街机摇杆选游戏，按确认键启动。大屏里按返回键打开退出菜单。

大屏在竖屏显示器上自动使用 2×2 封面网格。左右选择，移过边缘时翻页。上下或鼠标滚轮可换行。在 `user-data/config.ini` 的 `[collection]` 中将 `big_picture_layout` 设为 `vertical` 或 `horizontal` 可以固定布局，`auto` 恢复自动识别。

返回启动器游戏卡片的快捷键默认留空。在**输入设置 → 所有游戏**中双击**退出游戏**，按一个键或同时按住两个键，然后保存。键盘、手柄和摇杆都支持，双键不分先后。要移除绑定，点「清除」后保存。

机台可以用以下命令直接打开大屏。

```powershell
& '.\EVAC PC LABEL.exe' --big-picture
```

Linux 下使用 `'./EVAC PC LABEL' --big-picture`。

## 游戏 ID

| 平台 | 游戏 | ID |
| --- | --- | --- |
| Xbox 360 | 虫姬二 | `futari` |
| Xbox 360 | ESPGaluda II | `espgaluda2` |
| Xbox 360 | 怒首领蜂最大往生 | `sdoj` |
| Xbox 360 | 狱门山 | `guwange` |
| PS4 | 绊地狱 | `ketsui` |
| PS4 | 怒首领蜂大往生 | `daioujou` |
| PS4 | ESP Ra.De. Ψ | `esprade` |
| PS4 | 弹铳 | `feveron` |
| PS4 | 空战之路 | `garegga` |
| PS2 | ESPGaluda | `espgaluda` |
| PS2 | 铸蔷薇 | `ibara` |
| PS2 | 大往生 (PS2) | `daioujou-ps2` |
| PS2 | R-Type Final | `rtype-final` |
| 街机 | 首领蜂 | `donpachi` |
| 街机 | 怒首领蜂 | `dodonpachi` |

## 可选参数

| 参数 | 何时使用 |
| --- | --- |
| `--data-dir <路径>` | 临时指定数据目录，也可直接指定 PS2 的 ISO／CHD 或街机的 ZIP。相对路径以合集目录为起点。平时使用启动器选好的路径，或默认的 `game-data/<id>/`。 |
| `--profile <名称>` | 内置游戏和两款街机游戏可使用独立存档，路径为 `user-data/<id>/<名称>/`，默认名称为 `default`。名称可用英文字母、数字、下划线和连字符，最长 64 个字符。eandis 版《最大往生》自行管理存档。 |
| `--root <目录>` | 使用另一个合集安装目录。默认使用启动器程序所在目录。 |

带空格的路径请加引号。支持的镜像和文件名见[游戏数据放置说明](GAME_DATA.md)。

Windows 版 DonPachi Recomp 0.10.0 在中文目录下可能提示无法写入设置，或再次要求选择 ROM。遇到此情况时，将合集和 ROM 放在英文路径即可，路径可以带空格。

```powershell
& '.\EVAC PC LABEL.exe' --game ketsui --data-dir 'D:\Game Data\Ketsui' --profile practice
```

```sh
'./EVAC PC LABEL' --game daioujou-ps2 --data-dir 'Game Data/DaiOuJou.chd' --profile practice
```

启动器会等待游戏结束，并将游戏的退出码返回给调用脚本。启动器自身报错时返回 `2`，Windows 弹窗提示，Linux 将原因写到标准错误输出。
