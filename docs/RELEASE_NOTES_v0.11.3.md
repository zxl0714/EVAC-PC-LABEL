# EVAC PC LABEL v0.11.3

## English

- Added support for CapsLock4284’s [ESP Ra.De. Recomp](https://github.com/CapsLock4284/ESPRaDe-Recomp). [#61](https://github.com/zxl0714/EVAC-PC-LABEL/issues/61)
- All four PS2 games now support memory card save imports. Select a game in the launcher, choose **Game data → Import memory card save…**, then select a `.psu` file for the same game and region. The launcher backs up existing saves before replacing them. [#62](https://github.com/zxl0714/EVAC-PC-LABEL/issues/62)
- You can now switch between 1P and 2P with a single controller or arcade stick. Go to **Controls → Controller / stick → Current game**, click **Swap 1P / 2P**, then **Save**. In Ibara, switching to 2P lets you play solo as Dyne.
- In Mushihimesama Futari Ver.1.5, set **Extra Setting → Ultra Score Cap** to **Extended** to raise the Ultra mode score limit from 3,999,999,999 to 9,999,999,999. Older replays show the recalculated score during playback and keep their original score in the replay list.
- Fixed the screen orientation when entering Death Label from the PS4 edition of DoDonPachi DaiOuJou.
- Improved controller and arcade stick compatibility in the eandis edition of DoDonPachi SaiDaiOuJou on Windows. [#58](https://github.com/zxl0714/EVAC-PC-LABEL/issues/58)
- Fixed a crash when checking your score on an empty leaderboard in DoDonPachi SaiDaiOuJou.
- Fixed a false “game already running” error on some Linux file systems.
- **Upload logs** now defaults to the selected game, even if it has never launched.

## 简体中文

- 接入 CapsLock4284 的 [ESP Ra.De. Recomp](https://github.com/CapsLock4284/ESPRaDe-Recomp)。 [#61](https://github.com/zxl0714/EVAC-PC-LABEL/issues/61)
- 四款 PS2 游戏均支持导入记忆卡存档。在启动器中选中游戏，点击「游戏数据 → 导入记忆卡存档…」，选择同一游戏、同一地区的 `.psu` 文件即可。覆盖前会自动备份原存档。 [#62](https://github.com/zxl0714/EVAC-PC-LABEL/issues/62)
- 只接一个手柄或摇杆也能切换 1P / 2P。在「输入设置 → 手柄 / 摇杆 → 当前游戏」中点击「交换 1P / 2P」并保存。比如在《铸蔷薇》中，切到 2P 就能用 Dyne 单人开局。
- 在《虫姬二》Ver.1.5 的 **Extra Setting** 中将 **Ultra Score Cap** 设为 **Extended**，即可将 Ultra 模式的分数上限从 3,999,999,999 提高到 9,999,999,999。回放旧录像时也能看到超过原上限的分数，录像列表保留原成绩。
- 修复从 PS4 版《怒首领蜂大往生》进入 Death Label 时画面方向错误的问题。
- 改进 Windows 下 eandis 版《最大往生》的手柄和街机摇杆兼容性。 [#58](https://github.com/zxl0714/EVAC-PC-LABEL/issues/58)
- 修复《最大往生》在排行榜为空时查看个人成绩会闪退的问题。
- 修复 Linux 下部分文件系统误报游戏已在运行的问题。
- 「上传日志」默认选中当前游戏，游戏未能启动时也能提交数据检查结果。
