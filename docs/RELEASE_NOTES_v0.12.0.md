# EVAC PC LABEL v0.12.0

## English

- Redesigned the launcher. Open **Details** on a game card to browse community leaderboards, download replays and read mode guides in English, Chinese or Japanese. You can also open the page in a separate window.
- The DoDonPachi SaiDaiOuJou card now shows the current version in place of the eandis switch. Click **EVAC** or **eandis** at the bottom left, then **Select** next to the version you want. On Windows, choose EVAC to play supported leaderboard replays directly from the launcher.
- Install or update third-party builds under **Details → Run with**, or drag a downloaded archive onto the library to install it offline. You still need your own game data.
- On Linux, click the version name on the [Mushihimesama Futari](https://github.com/cerroverb/futari-linux) or [ESPGaluda II](https://github.com/cerroverb/espgaluda2-recomp) card to install or switch to cerroverb’s build. [#69](https://github.com/zxl0714/EVAC-PC-LABEL/issues/69)
- Use the gear in the top right to change display settings, configure controls and manage game data. **Feedback / Bug** replaces **Upload logs** and **Upload file**. You can also send feedback without attachments.
- You can now select an existing `game-data` folder for the whole library. The launcher checks the selected game first, so you can play while it scans the rest in the background.
- Use **Settings → Backups** to back up and restore saves in the default folders, settings and downloaded replays together. You can also roll back a third-party build without changing your saves.
- Added experimental speedups under **Settings → Game settings**, all off by default. EVAC’s Xbox 360 builds can load saves and replays faster and speed up the opening logos in Futari, ESPGaluda II and Guwange. On Windows, PS4 games can load resources faster at startup.
- Xbox 360 games on Linux no longer load RenderDoc automatically at startup.
- Recomp developers can now [register their projects with the launcher](https://github.com/zxl0714/EVAC-PC-LABEL/blob/main/docs/PROVIDERS.en.md). Restart the launcher after refreshing the catalog to see newly added games and builds.

Thanks to [CloverKanako](https://github.com/CloverKanako) for the launcher redesign. [#71](https://github.com/zxl0714/EVAC-PC-LABEL/pull/71)

## 简体中文

- 启动器改版，游戏卡片新增「详情」页。现在可以直接查社区排行榜、下载录像，还能按模式查看中文、英文或日文攻略。详情页支持单独开窗。
- 《最大往生》的 eandis 开关换成了卡片左下角的版本名。点 **EVAC** 或 **eandis**，在想用的版本旁点「选用」即可切换。Windows 上使用 EVAC 版时，还能在启动器里直接播放部分榜单的录像。
- 「详情 → 运行版本」支持安装和更新第三方程序。把下载好的程序压缩包拖进游戏库，也能离线安装。游戏数据仍需自备。
- Linux 下，点击[《虫姬二》](https://github.com/cerroverb/futari-linux)或 [ESPGaluda II](https://github.com/cerroverb/espgaluda2-recomp) 卡片左下角的版本名，即可安装或切换到 cerroverb 的移植版。 [#69](https://github.com/zxl0714/EVAC-PC-LABEL/issues/69)
- 画面设置、改键和游戏数据管理都移到了右上角的齿轮里。「上传日志」和「上传文件」合并为「反馈 / 提交 Bug」，也可以只发文字。
- 可以直接指定已有的 `game-data` 目录。启动器会优先检查选中的游戏，不用等整个游戏库扫完就能启动。
- 「设置 → 备份与恢复」支持一并备份和恢复默认目录下的存档、设置及下载的录像。第三方程序也能退回上一版，不影响存档。
- 「设置 → 游戏设置」新增实验性加速选项，默认关闭。EVAC 的 Xbox 360 版可加快存档和录像读取，《虫姬二》、ESPGaluda II 和《狱门山》还支持片头快进。Windows 上的 PS4 游戏可加快启动时的资源加载。
- Linux 下，Xbox 360 游戏启动时不再自动加载 RenderDoc。
- Recomp 作者现在可以[将项目接入启动器](https://github.com/zxl0714/EVAC-PC-LABEL/blob/main/docs/PROVIDERS.md)。玩家刷新项目目录并重启启动器，就能看到新收录的游戏或版本，无需更新启动器。

感谢 [CloverKanako](https://github.com/CloverKanako) 对这次启动器改版的贡献。 [#71](https://github.com/zxl0714/EVAC-PC-LABEL/pull/71)
