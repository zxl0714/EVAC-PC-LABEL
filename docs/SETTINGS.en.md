# Settings and controls

[简体中文](SETTINGS.md) | [English](SETTINGS.en.md) · [Back to overview](../README.md)

## Launcher and controls

Open the gear at the top right. **Display** offers borderless fullscreen and 16:9 or 16:10 windows. Scroll down to set resolution, VSync and PS4 NEO mode per game. **Game settings** lists title-specific options such as frame delay. Choose **Save settings** to apply changes on the next launch. Edit your leaderboard nickname at the top right. Use the globe to switch between English, Simplified Chinese and Japanese. If a game cannot display characters in your nickname, saving shows the affected games and the names passed to them. In-game languages depend on the original game.

For DonPachi Recomp and DoDonPachi Recomp, the display selector offers **Windowed** and **Fullscreen**. Each game sets its own window size. After editing `config.ini`, press **F5** in the launcher to reload the settings and check the game data again.

The launcher checks the selected game first and updates each card as its background check finishes. Selecting an unchecked game moves it to the next slot. You can launch a ready game while other checks are pending. Switching between checked games does not rescan the library. Press **F5** after changing game files outside the launcher. Built-in runtimes still verify the selected game at launch and reuse cached SHA-256 results for unchanged files.

The launcher remembers its window size when closed and fits it within the available screen area when the display resolution or scaling changes.

To play PS4 DoDonPachi DaiOuJou in TATE mode, turn your monitor on its side and keep Windows display orientation set to **Landscape**. Launch the game fullscreen, open **SCREEN → 画面回転方向**, and choose the 90° direction that makes the text upright. You can also adjust the playfield size on this screen.

Drag game cards to reorder the library, or right-click to hide a game. Use the eye icon to show hidden games and restore them. Cover and banner layouts share the same order and hidden games.

Open the gear, select **Input**, and choose Keyboard or Controller / stick. Double-click a binding, press a key or move the stick, then select **Save settings**. Choose **All games** or **Current game** for the scope. Assigning an input that is already in use moves it to the new binding. **Reset to defaults** restores all shared keyboard and controller bindings. **Use shared bindings** removes all overrides for the selected game. Changes apply the next time you start a game.

For two players on one keyboard or arcade keyboard encoder in Xbox 360, PS4 and PS2 games, choose **Player 1** or **Player 2** on the Keyboard tab to bind directions, action buttons and Start. Player 2 starts unassigned. In games with local co-op, press the second player's Start to join. Direct launches with `--game` read the same bindings. In the eandis version of SaiDaiOuJou, Player 2 uses `2` to start.

With one controller or arcade stick connected, choose **Controller / stick → Current game → Swap 1P / 2P** and **Save**. The device switches sides the next time you start that built-in game. Whether you can start solo as 2P depends on the game and mode. In Ibara, for example, starting as 2P lets you play as Dyne.

With two controllers or arcade sticks, the device list shows which one controls 1P and 2P. You can swap them for **All games** or just the **Current game**. This also works with a dual-gamepad arcade encoder.

**Config file** opens `user-data/config.ini` for audio, deadzone and online settings. See the [default configuration template](../config/default.ini) for available options.

In `[display]`, `vsync = false` enables low-latency presentation while preserving the original game timing; tearing is possible. Set it to `true` for vertical synchronization. Updates preserve your configuration, so an existing `true` value can be changed here.

| Default keyboard input | Function |
| --- | --- |
| Arrow keys | Directional input |
| Z / X / C / V | A / ×, B / ○, X / □, Y / △ |
| Enter / Backspace | Start / Select (Touchpad for PS4) |
| A / S, Q / W | L1 / R1, L2 / R2 |
| F11 or Alt+Enter | Toggle fullscreen |
| Alt+F4 | Close the game |
| F8 | Add a timestamp marker to the log for troubleshooting |

Close leaderboard player cards with `CLOSE`, Enter or Esc.

Actions such as shooting, bombing, and switching characters depend on each game's own control settings. Controllers and arcade sticks are handled through SDL, including the XInput and PlayStation devices it supports.


Battle Garegga defaults: `V` for Credit, `Enter` for Start, `C / S` for Shot, `Z / A` for Weapon, `X` for Formation, and `Backspace` for the pause menu. Quick-save slots are separate for each game mode.

Guwange's **Arrange Xbox 360** mode fires automatically. Use the arrow keys / left stick to move your character, `I / K / J / L` (up / down / left / right) or the right stick to move the Shikigami, `W / RT` to summon it, and `X / B` to bomb. Customize the Shikigami keys with `right_stick_up/down/left/right` under `[game.guwange.keyboard]`; other games' bindings are unchanged.

Face-button reference:

| Position | Xbox 360 | PS4 | Keyboard |
| --- | --- | --- | --- |
| South | A | × | Z |
| East | B | ○ | X |
| West | X | □ | C |
| North | Y | △ | V |

Keep the whole `user-data/` folder when backing up or moving the collection. It contains configuration, saves, and replays. Wait for saving to finish before closing after changing in-game settings.

## PS2 save states

Press **F5** to pause and open the save state menu. The controller and arcade stick shortcut is unbound by default. To set a keyboard, controller, or arcade stick shortcut, open **Controls → All games → PS2 save state menu**. Press one input or hold two together.

Use the current game's direction, confirm and back controls. Up and down choose **QUICK SAVE** or **QUICK LOAD**, and left and right select a slot. The selected slot shows its save date and time, or **NO DATA** if empty. To overwrite a save, select **Replace** and confirm. Saving returns you to the game. Loading shows the saved frame and counts down **3, 2, 1** before play resumes.

Each game profile remembers the last menu action and the Save and Load slot numbers separately. Its 99 slots take up disk space as you fill them. Death Label launched from the PS4 version of DaiOuJou has a separate set of slots.

## DaiOuJou X Arrange music

Place the two music banks from the extracted Xbox 360 Black Label Extra game in `x-arrange/` inside your DaiOuJou data folder. They are detected on launch; select **X Arrange(Xbox 360)** in the game's BGM SET menu. See [file placement](GAME_DATA.en.md#daioujou).

## NEO mode

PS4 games enable NEO (PS4 Pro) mode by default, using 1080p composition. It brings Dangun Feveron's first response forward by about one frame. Matched-scene latency is essentially unchanged in Ketsui, DaiOuJou and ESP Ra.De., with slightly higher GPU cost.

To disable NEO, find the title under **Display**, turn off NEO mode and save. Alternatively, set `neo=false` in the game's existing section in `user-data/config.ini`, then restart the game. For Ketsui:

```ini
[game.ketsui]
neo = false
```

Use `[game.daioujou]`, `[game.esprade]`, `[game.feveron]` or `[game.garegga]` for DaiOuJou, ESP Ra.De., Dangun Feveron or Battle Garegga. Set `neo=true` to enable it again.

## SDOJ Frame Delay

Set the following under `[game.sdoj]` in `user-data/config.ini`:

```ini
[game.sdoj]
data_dir = game-data/sdoj
frame_delay = 0
```

| Value | Timing policy |
| --- | --- |
| 0 | Present before waiting for the next VBlank (default) |
| 1 | Low latency |
| 2 | Balanced |
| 3 | Original path |

These select the game's internal frame scheduling policy. Total input-to-display latency also depends on the controller and display chain. Explicit settings are preserved; restart the game after changing the value.

## G2 Frame Delay

Set the following in `user-data/config.ini`:

```ini
[game.espgaluda2]
frame_delay = 0
```

The default, `0`, presents before waiting for the next VBlank. Choose `1` for the low-latency path or `2` for original timing. Existing explicit settings are preserved. Restart the game after changing it.

## AMD Radeon Anti-Lag 2

For Xbox 360, PS4 and PS2 games, set `amd_anti_lag = true` under `[display]` in `user-data/config.ini` and restart the game. Set it to `false` to turn it off. The standard package defaults to off and the `-amd-anti-lag2` test package defaults to on. An explicit setting takes precedence.

The runtime checks the active GPU and driver. Look for `AMD_ANTI_LAG` in the run log for the detection result. NVIDIA GPUs use the separate `reflex` setting.

## Futari, Guwange and NVIDIA Reflex

In Futari, go to **Option → Screen Setting → “Maniac” Menu Mode → Extra Setting → FrameDelay → 0V(Tearing)**, then choose **EXIT** to save. If the screen already says **Screen Setting (Maniac)**, go straight to **Extra Setting**. Guwange defaults to `frame_delay = 0` under `[game.guwange]`, removing two buffered response frames in Arcade, Blue and Arrange single-player modes. Set it to `2` to restore the original timing.

In Futari Ver.1.5, Arcade and Xbox 360 share **Extra Setting → Ultra Score Cap**. **Original** (default) keeps the 3,999,999,999 limit. **Extended** raises it to 9,999,999,999 per player in Ultra mode. Replays use the current setting during playback. The replay list keeps the score recorded when you saved the run.

Xbox 360, PS4 and PS2 titles automatically enable Reflex on supported NVIDIA hardware. To turn it off, set `reflex = off` under `[display]` and restart the game. Set it back to `auto` to enable detection.

## Community leaderboards

Online features are enabled by default, with no registration required. Set your nickname in the launcher, then use the community service through the game's leaderboard and replay screens. Each title has separate leaderboards, with score eligibility following the game's rules.

Within a game, the same nickname represents the same community identity. Change the default `Player` to your own distinctive nickname before playing, and keep using it. The service checks submission formats and replay integrity, but does not authenticate nickname ownership. SDOJ team scores and DaiOuJou CUSTOM score submissions are not integrated. Guwange supports Arcade / Blue / Arrange leaderboards and replays; online co-op is not integrated, and local two-player play has not been validated.

Other players can view nicknames, scores, and replays submitted to the community. Local replays you have not shared are not automatically made public.

```ini
[community]
enabled = true
endpoint = https://xiaolu.life/cave/api/v1
nickname = Player
```

Set `enabled` to `false` to play offline.

## Desktop theme

Click the moon in the upper right of the desktop library to switch to the dark theme. Click the sun to return to the light theme. The launcher remembers your choice.

## Checking for updates

When the launcher finds a new release on GitHub, a red dot appears in the upper-right corner. Click it to open the release page while the program downloads. Once the download is verified, close any running game and choose **Restart and update**. If you close the launcher during the download, it resumes next time.

The launcher continues checking while open and caches successful checks for six hours. To disable automatic checks, set this in `user-data/config.ini`:

```ini
[collection]
check_for_updates = false
```

This setting is separate from community networking.

## Updating and backups

To update, close the games and launcher, then extract over the existing folder and replace matching files. The program package does not include `user-data/`; existing settings, saves, and replays are preserved.

- `user-data/`: configuration, per-game saves, replays, and other player data. Keep the whole folder when backing up or moving an installation.
- `game-data/`: the game files you provide. When moving the installation, either move them too or select their existing location again.
- `logs/`: run logs. Keep the logs from any session in which you encounter a problem.

Verification results are cached in `user-data/cache/`. Keep this folder to reduce startup waits after updates. Changed files are checked again automatically.

An older root-level `config.ini` is automatically migrated to `user-data/config.ini`; an existing configuration at the new location takes precedence. Relative data paths are resolved from the collection's root folder.

## Logs and startup problems

Open the gear and select **Feedback / Bug**. Enter a description. The latest log for the current game is selected when available. You may switch or remove the log, attach a file, or submit just the description. Check for private information before sending. Logs and attachments get separate receipts.

Logs can also be uploaded when a game cannot start. If the runtime is unavailable, click **Details** for the affected files and how to restore them. For missing data or unsupported versions, see the [data guide](GAME_DATA.en.md#troubleshooting).

If a PS4 game reports an unsupported Vulkan version, update your graphics driver and restart Windows. AMD users can select their model on the [official driver support page](https://www.amd.com/en/support/download/drivers.html).

### Diagnose Vulkan startup on Windows

If a PS2 or PS4 game exits before the first frame and the log says `Failed to create Vulkan instance` or `ErrorIncompatibleDriver`, you can record which graphics driver Vulkan tried to load. Close the launcher, open a new PowerShell window in the folder containing `EVAC PC LABEL.exe`, and run both lines.

```powershell
$env:VK_LOADER_DEBUG = 'error,warn,driver'
& '.\EVAC PC LABEL.exe'
```

Start the affected game once. In **Feedback / Bug**, select that session and include the report ID in your issue. The temporary setting ends when you close this launcher and PowerShell window.
