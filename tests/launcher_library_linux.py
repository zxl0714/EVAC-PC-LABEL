"""Drive the native Qt library with a keyboard and mouse on a private X11 display."""
from pathlib import Path
import configparser
import subprocess
import sys
import tempfile
import time
import unittest


LAUNCHER = Path(sys.argv.pop(1)).resolve()


def x11(*args, check=True):
    return subprocess.run(["xdotool", *args], capture_output=True, text=True, check=check, timeout=3)


class LibraryTest(unittest.TestCase):
    def open(self, selected):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        root = Path(directory.name)
        self.config = root / "user-data/config.ini"
        self.config.parent.mkdir()
        self.config.write_text(
            f"[collection]\nselected_game={selected}\ncheck_for_updates=false\n"
            "launcher_covers_width=980\nlauncher_covers_height=750\n"
            "[display]\nfullscreen=true\nwindow_width=1234\nwindow_height=696\n"
        )
        self.launcher = subprocess.Popen([LAUNCHER, "--root", root, "--language", "en"])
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
        config = configparser.ConfigParser()
        for _ in range(50):
            config.read(self.config)
            if config.get(section, key, fallback=None) == value:
                return
            time.sleep(.04)
        self.assertEqual(config.get(section, key, fallback=None), value)

    def test_reorder_and_hide(self):
        self.open("futari")
        first = ("mousemove", "--window", self.window, "95", "205")
        # In the 980px desktop grid, x=260 is in the gap just before card two.
        gap = ("mousemove", "--window", self.window, "260", "205")
        x11(*first, "mousedown", "1", *gap, "mouseup", "1")
        order = ("espgaluda2,futari,sdoj,guwange,ketsui,daioujou,esprade,feveron,garegga,"
                 "espgaluda,ibara,daioujou-ps2,rtype-final,donpachi,dodonpachi")
        self.expect("collection", "game_order", order)
        x11(*first, "mousedown", "1", *gap, "key", "Escape", "mouseup", "1")
        x11("key", "End", "shift+F10", "Down", "Down", "Return")
        self.expect("collection", "hidden_games", "dodonpachi")
        self.expect("collection", "game_order", order)

    def display_choice(self, *keys):
        geometry = x11("getwindowgeometry", "--shell", self.window).stdout
        fields = dict(line.split("=", 1) for line in geometry.splitlines() if "=" in line)
        x11("mousemove", "--window", self.window, str(int(fields["WIDTH"]) - 100),
            str(int(fields["HEIGHT"]) - 80), "click", "1")
        self.wait_for_display_popup(True)
        x11("key", *keys, "Return")
        self.wait_for_display_popup(False)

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
        self.expect("collection", "selected_game", "dodonpachi")
        x11("click", "4")
        x11("key", "F11")
        self.expect("collection", "selected_game", "donpachi")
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
        for _ in range(50):
            prompt = x11("search", "--onlyvisible", "--all", "--pid", str(self.launcher.pid),
                         "--name", "^Refresh configuration$", check=False)
            if prompt.stdout.strip():
                break
            time.sleep(.05)
        else:
            self.fail("Reloading with an unsaved nickname did not ask for confirmation")
        x11("key", "Escape", "Return")
        self.expect("community", "nickname", "Player Two")


if __name__ == "__main__":
    unittest.main()
