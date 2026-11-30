# Command-line guide

[简体中文](CLI.md) · [English](CLI.en.md)

## Launch a game directly

Once your game data is ready, run the following in PowerShell from the collection folder.

```powershell
& '.\EVAC PC LABEL.exe' --game futari
```

On Linux, run this from the collection folder.

```sh
'./EVAC PC LABEL' --game futari
```

Change the game ID to launch another title. Games use the same data and saves as when launched from the app. The **Exit game** shortcut set in Controls also works with `--game`. Closing the game returns control to the calling script.

In Command Prompt (CMD), use this form.

```bat
"EVAC PC LABEL.exe" --game futari
```

## Big Picture mode

Select **Big Picture** at the bottom of the launcher or press `F11` in the game library. In Big Picture, select **Desktop mode** or press `F11` again to return. The launcher reopens in the mode you last used.

In either mode, use the left stick, D-pad, or arcade stick to select a game and press Confirm to launch it. In Big Picture, press Back to open the exit menu.

Big Picture uses a 2×2 cover grid on portrait monitors. Move left or right to select a game, or continue past either edge to turn the page. Use Up, Down, or the mouse wheel to move between rows. Under `[collection]` in `user-data/config.ini`, set `big_picture_layout` to `vertical` or `horizontal` to choose a layout, or `auto` to follow the monitor.

The shortcut for returning to the selected game card is unbound by default. To set it, open **Controls → All games** and double-click **Exit game**. Press a single key or button, or hold two together in either order, then select **Save**. This works with keyboards, controllers, and arcade sticks. Select **Clear** and save to remove the binding.

On a cabinet, use the following command to open Big Picture directly.

```powershell
& '.\EVAC PC LABEL.exe' --big-picture
```

On Linux, use `'./EVAC PC LABEL' --big-picture`.

## Game IDs

| Platform | Game | ID |
| --- | --- | --- |
| Xbox 360 | Mushihimesama Futari | `futari` |
| Xbox 360 | ESPGaluda II | `espgaluda2` |
| Xbox 360 | DoDonPachi SaiDaiOuJou | `sdoj` |
| Xbox 360 | Guwange | `guwange` |
| PS4 | Ketsui Deathtiny | `ketsui` |
| PS4 | DoDonPachi DaiOuJou Re:Incarnation | `daioujou` |
| PS4 | ESP Ra.De. Ψ | `esprade` |
| PS4 | Dangun Feveron | `feveron` |
| PS4 | Battle Garegga Rev.2016 | `garegga` |
| PS2 | ESPGaluda | `espgaluda` |
| PS2 | Ibara | `ibara` |
| PS2 | DaiOuJou (PS2) | `daioujou-ps2` |
| PS2 | R-Type Final | `rtype-final` |
| Arcade | DonPachi | `donpachi` |
| Arcade | DoDonPachi | `dodonpachi` |

## Optional arguments

| Option | When to use it |
| --- | --- |
| `--data-dir <path>` | Use another data folder for this launch, or pass a PS2 ISO/CHD or an arcade ROM ZIP directly. Relative paths start at the collection folder. The default is the location selected in the launcher or `game-data/<id>/`. |
| `--profile <name>` | Use separate saves under `user-data/<id>/<name>/` for built-in games and the two arcade games. The default is `default`. Use up to 64 letters (A–Z, either case), digits, underscores, or hyphens. The eandis version of SaiDaiOuJou manages its own saves. |
| `--root <folder>` | Use a different collection installation. Defaults to the folder containing the launcher executable. |

Quote paths containing spaces. For supported images and filenames, see the [game data guide](GAME_DATA.en.md).

On Windows, DonPachi Recomp 0.10.0 can fail to open its settings or ROM under a Chinese folder name. If this happens, use English folder names for both the collection and the ROM. Spaces are supported.

```powershell
& '.\EVAC PC LABEL.exe' --game ketsui --data-dir 'D:\Game Data\Ketsui' --profile practice
```

```sh
'./EVAC PC LABEL' --game daioujou-ps2 --data-dir 'Game Data/DaiOuJou.chd' --profile practice
```

The launcher waits for the game and returns its exit code to the calling script. A launcher error returns `2` and appears in a dialog on Windows or on standard error on Linux.
