"""Exercise the packaged launcher's external-game shortcut in a private X11 display."""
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


class ExternalExitTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.install = self.root / "library"
        self.pid_file = self.root / "game.pid"
        self.stub = self.install / "external/DonPachi-Recomp/donpachi"
        self.stub.parent.mkdir(parents=True)
        self.stub.write_text(
            '#!/bin/sh\nprintf "%s" "$$" > "$TEST_PID_FILE"\n'
            'exec "$TEST_LAUNCHER" --root "$TEST_WINDOW" --language en\n'
        )
        self.stub.chmod(0o755)
        rom = self.install / "game-data/donpachi/donpachi.zip"
        rom.parent.mkdir(parents=True)
        rom.touch()
        (self.install / "user-data").mkdir()
        (self.root / "window").mkdir()

    def start(self, *args, **kwargs):
        p = subprocess.Popen(args, **kwargs)
        def stop():
            if p.poll() is None:
                p.kill()
                p.wait(timeout=5)
        self.addCleanup(stop)
        return p

    def window(self, pid):
        for _ in range(100):
            found = x11("search", "--all", "--onlyvisible", "--pid", str(pid), "--name", "^EVAC PC LABEL", check=False)
            if found.stdout.strip():
                return found.stdout.splitlines()[-1]
            time.sleep(.05)
        self.fail(f"No launcher test window for PID {pid}")

    def game(self, binding):
        (self.install / "user-data/config.ini").write_text(
            f"[collection]\ncheck_for_updates=false\ngame_exit_key={binding}\n")
        env = dict(os.environ, TEST_PID_FILE=str(self.pid_file), TEST_LAUNCHER=str(LAUNCHER),
                   TEST_WINDOW=str(self.root / "window"))
        proc = self.start(LAUNCHER, "--root", self.install, "--game", "donpachi", env=env)
        for _ in range(100):
            if self.pid_file.exists() and self.pid_file.read_text().isdigit():
                break
            time.sleep(.05)
        pid = int(self.pid_file.read_text())
        return proc, self.window(pid)

    def test_focus_and_reversed_chord(self):
        caller, game = self.game("Control + P")
        other_root = self.root / "other"
        other_root.mkdir()
        other = self.start(LAUNCHER, "--root", other_root)
        other_window = self.window(other.pid)
        self.assertNotEqual(game, other_window)
        x11("windowfocus", "--sync", other_window)
        x11("keydown", "p", "keydown", "Control_L")
        try:
            time.sleep(.15)
            self.assertIsNone(caller.poll())
            x11("windowfocus", "--sync", game)
            time.sleep(.15)
            self.assertIsNone(caller.poll(), "A chord held before focus must be released first")
        finally:
            x11("keyup", "Control_L", "keyup", "p")
        time.sleep(.15)
        x11("keydown", "p")
        try:
            time.sleep(.15)
            self.assertIsNone(caller.poll())
            x11("keydown", "Control_L")
            try:
                self.assertEqual(caller.wait(timeout=4), 0)
                self.assertIsNone(other.poll())
            finally:
                x11("keyup", "Control_L")
        finally:
            x11("keyup", "p")

    def test_single_key(self):
        caller, game = self.game("F9")
        x11("windowfocus", "--sync", game)
        time.sleep(.15)
        # The stand-in is a real launcher window. It should still receive its own F11 binding.
        x11("key", "F11")
        settings = configparser.ConfigParser(interpolation=None)
        for _ in range(50):
            settings.read(self.root / "window/user-data/config.ini")
            if settings.getboolean("collection", "launcher_big_picture", fallback=False):
                break
            time.sleep(.05)
        else:
            self.fail("The game window did not receive its own key binding")
        x11("windowfocus", "--sync", game)
        time.sleep(.08)
        x11("key", "--delay", "0", "F9")
        self.assertEqual(caller.wait(timeout=4), 0)


if __name__ == "__main__":
    unittest.main()
