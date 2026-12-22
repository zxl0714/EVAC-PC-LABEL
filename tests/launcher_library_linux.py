"""Drive the native Qt library with a keyboard and mouse on a private X11 display."""
from pathlib import Path
import configparser
import os
import subprocess
import sys
import tempfile
import time
import unittest


LAUNCHER = Path(sys.argv.pop(1)).resolve()


def x11(*args, check=True):
    return subprocess.run(["xdotool", *args], capture_output=True, text=True, check=check, timeout=3)


class LibraryTest(unittest.TestCase):
    def open(self, selected, install_arcade=False, extra_config=""):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        root = Path(directory.name)
        self.config = root / "user-data/config.ini"
        self.config.parent.mkdir()
        self.config.write_text(
            f"[collection]\nselected_game={selected}\ncheck_for_updates=false\n"
            "launcher_covers_width=980\nlauncher_covers_height=750\n"
            "[display]\nfullscreen=true\nwindow_width=1234\nwindow_height=696\n" + extra_config
        )
        if install_arcade:
            rom = root / "game-data/donpachi/donpachi.zip"
            rom.parent.mkdir(parents=True)
            rom.touch()
            player = root / "external/DonPachi-Recomp/donpachi"
            player.parent.mkdir(parents=True)
            player.write_text('#!/bin/sh\ncp ../../user-data/config.ini ../../launched.ini\n')
            player.chmod(0o755)
        self.launcher = subprocess.Popen([LAUNCHER, "--root", root, "--language", "en"],
                                         env=dict(os.environ, XDG_CONFIG_HOME=str(root / "qt-settings")))
        self.addCleanup(self.stop)
        for _ in range(100):
            result = x11("search", "--onlyvisible", "--all", "--pid", str(self.launcher.pid),
                         "--name", "^EVAC PC LABEL", check=False)
            if result.stdout.strip():
                self.window = result.stdout.splitlines()[-1]
                x11("windowfocus", "--sync", self.window)
                return
            self.assertIsNone(self.launcher.poll())
            time.sleep(.05)
        self.fail("The library window did not open")

    def stop(self):
        if self.launcher.poll() is None:
            self.launcher.kill()
            self.launcher.wait(timeout=5)

    def expect(self, section, key, value):
        for _ in range(50):
            config = configparser.ConfigParser()
            config.read(self.config)
            if config.get(section, key, fallback=None) == value:
                return
            time.sleep(.04)
        self.assertEqual(config.get(section, key, fallback=None), value)

    def test_desktop_tab_reaches_drawn_actions(self):
        self.open("futari")
        x11("key", "Home", "shift+Tab", "space")
        self.expect("collection", "theme", "dark")
        x11("key", "Return")
        self.expect("collection", "theme", "light")
        x11("key", "Home", "Tab", "Tab", "Tab", "Tab", "space")
        self.wait_for_display_popup(True)
        x11("key", "Up", "Return")
        self.wait_for_display_popup(False)
        self.expect("collection", "language", "ko")
        x11("key", "Home", "Tab", "Tab", "Tab", "Tab", "space")
        self.wait_for_display_popup(True)
        x11("key", "Up", "Up", "Return")
        self.wait_for_display_popup(False)
        self.expect("collection", "language", "ja")
        # From the game grid, tab directly into the nickname field.
        x11("key", "Home", "Tab", "ctrl+a")
        x11("type", "Tab Pilot")
        x11("key", "Tab", "Return")
        self.expect("community", "nickname", "Tab Pilot")

    def test_tab_skips_disabled_actions_and_enters_big_picture(self):
        self.open("futari")
        # Neither Save nor Launch is available for an unchanged profile without data.
        # Pressing Left at the first card must keep focus on the Big Picture button.
        x11("key", "Home", *(["Tab"] * 3), "Left", "Return")
        self.expect("collection", "launcher_big_picture", "true")
        x11("key", "F11", "End", "Return")
        self.wait_for_dialog("Set up ESP Ra.De. Recomp", True)
        x11("key", "Escape")
        self.wait_for_dialog("Set up ESP Ra.De. Recomp", False)
        # The missing arcade program has an enabled setup action in the Launch position.
        x11("key", "End", *(["Tab"] * 3), "space")
        self.wait_for_dialog("Set up ESP Ra.De. Recomp", True)

    def test_reorder_and_hide(self):
        self.open("futari")
        first = ("mousemove", "--window", self.window, "95", "205")
        # In the 980px desktop grid, x=260 is in the gap just before card two.
        gap = ("mousemove", "--window", self.window, "260", "205")
        x11(*first, "mousedown", "1", *gap, "mouseup", "1")
        order = ("espgaluda2,futari,sdoj,guwange,ketsui,daioujou,esprade,feveron,garegga,"
                 "espgaluda,ibara,daioujou-ps2,rtype-final,donpachi,dodonpachi,esprade-arcade")
        self.expect("collection", "game_order", order)
        x11(*first, "mousedown", "1", *gap, "key", "Escape", "mouseup", "1")
        x11("key", "End", "shift+F10", "Down", "Down", "Return")
        self.expect("collection", "hidden_games", "esprade-arcade")
        self.expect("collection", "game_order", order)

    def choose_version(self, badge, number):
        x11(*badge, "click", "1")
        self.wait_for_dialog("Game details.*", True)
        self.assertTrue(x11("getwindowname", self.window).stdout.startswith("Game details"))
        x11("key", "Down", "Up", f"alt+{number}")
        self.wait_for_dialog("Game details.*", False)

    def test_big_picture_details_stay_in_library(self):
        self.open("futari")
        x11("key", "F11", "F1")
        self.wait_for_dialog("Game details.*", True)
        self.assertIn("ふたり", x11("getwindowname", self.window).stdout)
        x11("key", "Down", "Right", "Escape")
        self.wait_for_dialog("Game details.*", False)
        self.expect("collection", "launcher_big_picture", "true")
        self.expect("collection", "selected_game", "futari")

    def test_native_version_page_saves_and_restores_default(self):
        self.open("futari")
        version = ("mousemove", "--window", self.window, "80", "435")
        details = ("mousemove", "--window", self.window, "220", "435")
        self.choose_version(version, 2)
        self.expect("game.futari", "linux_provider", "cerroverb.futari")
        self.choose_version(details, 1)
        self.expect("game.futari", "linux_provider", None)

    def test_version_choice_and_drag_do_not_reorder_card(self):
        self.open("futari")
        switch = ("mousemove", "--window", self.window, "530", "435")
        self.choose_version(switch, 2)
        self.expect("game.sdoj", "eandis", "true")
        self.expect("collection", "selected_game", "futari")
        self.choose_version(switch, 1)
        self.expect("game.sdoj", "eandis", "false")
        x11(*switch, "sleep", ".6", "mousedown", "1", "mousemove", "--window", self.window,
            "95", "205", "sleep", ".1", "mouseup", "1")
        x11("key", "F11")
        self.expect("collection", "launcher_big_picture", "true")
        config = configparser.ConfigParser()
        config.read(self.config)
        self.assertFalse(config.has_option("collection", "game_order"))

    def test_big_picture_menu_blocks_double_click_on_game(self):
        self.open("donpachi", install_arcade=True)
        x11("key", "F11")
        self.expect("collection", "launcher_big_picture", "true")
        geometry = x11("getwindowgeometry", "--shell", self.window).stdout
        fields = dict(line.split("=", 1) for line in geometry.splitlines() if "=" in line)
        width, height = int(fields["WIDTH"]), int(fields["HEIGHT"])
        columns = 4 if width / height >= 1.48 else 3
        # DonPachi is the second card on its page in both horizontal layouts.
        target = ("mousemove", "--window", self.window, str(width * 3 // (columns * 2)), str(height // 3))
        launched = self.config.parents[1] / "launched.ini"
        x11("key", "Escape", *target, "click", "--repeat", "2", "--delay", "60", "1", "key", "Escape")
        x11("key", "F11")
        self.expect("collection", "launcher_big_picture", "false")
        self.assertFalse(launched.exists())
        x11("key", "F11", *target, "click", "1")
        for _ in range(100):
            if launched.exists():
                return
            time.sleep(.03)
        self.fail("The same click did not launch the selected game with the menu closed")

    def display_choice(self, *keys):
        geometry = x11("getwindowgeometry", "--shell", self.window).stdout
        fields = dict(line.split("=", 1) for line in geometry.splitlines() if "=" in line)
        x11("mousemove", "--window", self.window, str(int(fields["WIDTH"]) - 53), "32", "click", "1")
        time.sleep(.12)
        x11("mousemove", "--window", self.window, str(int(fields["WIDTH"]) - 128), "141", "click", "1")
        self.wait_for_display_popup(True)
        x11("key", *keys, "Return")
        self.wait_for_display_popup(False)
        x11("mousemove", "--window", self.window, str(int(fields["WIDTH"]) - 98),
            str(int(fields["HEIGHT"]) - 56), "click", "1")
        time.sleep(.08)

    def wait_for_display_popup(self, visible):
        for _ in range(100):
            windows = x11("search", "--onlyvisible", "--pid", str(self.launcher.pid), check=False)
            if bool(set(windows.stdout.splitlines()) - {self.window}) == visible:
                return
            time.sleep(.02)
        self.fail(f"Display selector did not {'open' if visible else 'close'}")

    def test_arcade_display_and_config_reload(self):
        self.open("dodonpachi")
        self.display_choice("Home", "Down")
        self.expect("display", "fullscreen", "false")
        self.expect("display", "window_width", "1234")
        self.expect("display", "window_height", "696")
        config = configparser.ConfigParser()
        config.read(self.config)
        config["display"].update(fullscreen="true", window_width="1111", window_height="777")
        with self.config.open("w") as stream:
            config.write(stream)
        x11("key", "F5")
        self.display_choice("End")
        self.expect("display", "fullscreen", "false")
        self.expect("display", "window_width", "1111")
        self.expect("display", "window_height", "777")
        x11("key", "Home")
        self.display_choice("Home")
        self.expect("display", "fullscreen", "true")
        self.display_choice("Home", "Down")
        self.expect("display", "window_width", "1280")
        self.display_choice("Home")
        self.expect("display", "fullscreen", "true")
        self.expect("display", "window_width", "1280")

    def test_navigation_in_both_modes(self):
        self.open("futari")
        x11("key", "End", "F11")
        self.expect("collection", "selected_game", "esprade-arcade")
        x11("click", "4")
        x11("key", "F11")
        self.expect("collection", "selected_game", "dodonpachi")
        x11("key", "Home", "F11")
        self.expect("collection", "selected_game", "futari")
        # A second Down stays on Quit; Right chooses Quit as well.
        x11("key", "Escape", "Down", "Down", "Right", "Return")
        self.assertEqual(self.launcher.wait(timeout=4), 0)

    def test_refresh_preserves_nickname_draft_on_cancel(self):
        self.open("futari")
        x11("mousemove", "--window", self.window, "745", "80", "click", "1",
            "key", "ctrl+a", "type", "Player Two")
        x11("key", "F5")
        self.wait_for_dialog("Refresh configuration", True)
        x11("key", "Escape")
        self.wait_for_dialog("Refresh configuration", False)
        x11("key", "Return")
        self.expect("community", "nickname", "Player Two")

    def wait_for_dialog(self, title, visible):
        for _ in range(60):
            match = x11("search", "--onlyvisible", "--all", "--pid", str(self.launcher.pid),
                        "--name", f"^{title}$", check=False)
            if bool(match.stdout.strip()) == visible:
                # Xvfb runs without a window manager to focus modal windows.
                x11("windowfocus", "--sync", match.stdout.splitlines()[-1] if visible else self.window)
                return
            time.sleep(.04)
        self.fail(f"{title} did not {'open' if visible else 'close'}")

    def test_nickname_warning_before_save_and_launch(self):
        self.open("donpachi", install_arcade=True)
        draft = "VeryLongPlayerName"
        warning = "Check leaderboard nickname"
        original = self.config.read_bytes()
        x11("mousemove", "--window", self.window, "745", "80", "click", "1",
            "key", "ctrl+a", "type", draft)
        x11("key", "Return")
        self.wait_for_dialog(warning, True)
        x11("key", "Escape")
        self.wait_for_dialog(warning, False)
        self.assertEqual(self.config.read_bytes(), original)

        # Launch from the desktop with the draft still in the nickname field.
        x11("mousemove", "--window", self.window, "880", "690", "click", "1")
        self.wait_for_dialog(warning, True)
        x11("key", "Escape")
        self.wait_for_dialog(warning, False)
        started = self.config.parents[1] / "launched.ini"
        self.assertFalse(started.exists())
        self.assertEqual(self.config.read_bytes(), original)

        # The child should see the approved name and the latest desktop window size.
        x11("windowsize", "--sync", self.window, "940", "740")
        x11("mousemove", "--window", self.window, "860", "680", "click", "1")
        self.wait_for_dialog(warning, True)
        x11("key", "Right", "space")
        for _ in range(100):
            if started.exists():
                break
            time.sleep(.04)
        settings = configparser.ConfigParser()
        self.assertTrue(settings.read(started), "The approved launch did not start the game")
        self.assertEqual(settings["community"]["nickname"], draft)
        self.assertEqual(settings["collection"]["launcher_covers_width"], "940")
        self.assertEqual(settings["collection"]["launcher_covers_height"], "740")

    def test_enter_saves_nickname_without_opening_game(self):
        self.open("donpachi", install_arcade=True)
        x11("mousemove", "--window", self.window, "745", "80", "click", "1",
            "key", "ctrl+a", "type", "Player Two")
        x11("key", "Return", "F11")
        self.expect("community", "nickname", "Player Two")
        self.expect("collection", "launcher_big_picture", "true")
        self.assertFalse((self.config.parents[1] / "launched.ini").exists())

    def install_rom_recorder(self, relative):
        player = self.config.parents[1] / "external" / relative
        player.parent.mkdir(parents=True)
        player.write_text('#!/bin/sh\nprintf "%s\\n" "$@" > launched.txt\n')
        player.chmod(0o755)
        return player.with_name("launched.txt")

    def launch_with_rom(self, trace, rom):
        x11("key", "Return")
        for _ in range(80):
            if trace.exists() and str(rom) in trace.read_text().splitlines():
                return
            time.sleep(.04)
        self.fail(f"The game did not receive the selected ROM: {rom}")

    def test_install_arcade_while_library_is_open(self):
        self.open("donpachi")
        x11("key", "Return")
        self.wait_for_dialog("Set up DonPachi", True)
        x11("key", "Escape")
        self.wait_for_dialog("Set up DonPachi", False)

        # Unpack the program and place the ROM after the launcher took its inventory.
        trace = self.install_rom_recorder("DonPachi-Recomp/upstream-release/donpachi")
        rom = self.config.parents[1] / "game-data/donpachi/donpachi.zip"
        rom.parent.mkdir(parents=True, exist_ok=True)
        rom.touch()
        self.launch_with_rom(trace, rom)

    def test_missing_eandis_shows_install_guide(self):
        self.open("sdoj", extra_config="[game.sdoj]\neandis=true\n")
        x11("key", "F11", "Return")
        self.wait_for_dialog("Set up SDOJ-Recomp", True)
        x11("key", "Escape")
        self.wait_for_dialog("Set up SDOJ-Recomp", False)
        self.expect("game.sdoj", "eandis", "true")
        self.assertFalse((self.config.parents[1] / "logs").exists())

    def test_big_picture_can_navigate_immediately_after_launch_failure(self):
        self.open("donpachi", install_arcade=True)
        root = self.config.parents[1]
        player = root / "external/DonPachi-Recomp/donpachi"
        player.write_text("#!/bin/sh\necho 'donpachi: error while loading shared libraries: "
                          "libevac-test.so: cannot open shared object file' >&2\nexit 127\n")
        x11("key", "F11", "Return")
        for _ in range(100):
            reports = list((root / "logs/donpachi").glob("startup-error-*/startup-error.txt"))
            if reports and "libevac-test.so" in reports[0].read_text():
                break
            time.sleep(.04)
        else:
            self.fail("The launcher did not record the missing library")
        x11("key", "Right", "F11")
        self.expect("collection", "launcher_big_picture", "false")
        self.expect("collection", "selected_game", "dodonpachi")

    def test_choose_arcade_zip_from_big_picture_setup(self):
        self.open("dodonpachi")
        root = self.config.parents[1]
        trace = self.install_rom_recorder("DoDonPachi-Recomp/ddonpach")
        rom = root / "ROM library/ddonpachj.zip"
        rom.parent.mkdir()
        rom.touch()

        x11("key", "F11", "Return")
        self.wait_for_dialog("Set up DoDonPachi", True)
        x11("key", "Tab", "space")
        self.wait_for_dialog("Select ROM…", True)
        x11("key", "ctrl+l", "ctrl+a", "type", str(rom))
        x11("key", "Return")
        self.wait_for_dialog("Select ROM…", False)
        self.expect("game.dodonpachi", "data_dir", "ROM library/ddonpachj.zip")
        self.launch_with_rom(trace, rom)


if __name__ == "__main__":
    unittest.main()
