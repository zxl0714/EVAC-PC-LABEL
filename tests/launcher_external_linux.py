"""Exercise the Linux launcher against the directory layouts shipped by external projects."""
from pathlib import Path
import configparser
import json
import os
import select
import subprocess
import sys
import tempfile
import unittest


LAUNCHER = Path(sys.argv.pop(1)).resolve()


def install_stub(path):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text('#!/bin/sh\npwd\nprintf "%s\\n" "$@"\n')
    path.chmod(0o755)


class ExternalLaunchTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="EVAC external ")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name) / "Install"
        self.root.mkdir()
        self.environment = dict(os.environ)
        self.environment.pop("REX_INPUT_BACKEND", None)

    def launch(self, game, *args, success=True):
        result = subprocess.run([LAUNCHER, "--root", self.root, "--game", game, *args],
                                cwd=self.root.parent, env=self.environment, capture_output=True, text=True, timeout=15)
        if success:
            self.assertEqual(result.returncode, 0, result.stderr)
            return result.stdout.splitlines()
        self.assertNotEqual(result.returncode, 0, result.stdout)
        return result.stderr

    def test_native_providers_preserve_saves_and_config(self):
        for game, repo, binary, directory in [
                ("futari", "futari-linux", "futari", "game_root"),
                ("espgaluda2", "espgaluda2-recomp", "espgaluda2_recomp", "game_data")]:
            with self.subTest(game=game):
                folder = self.root / "external" / repo / "release"
                install_stub(folder / binary)
                data = self.root / "custom game data" / game
                data.mkdir(parents=True)
                (data / "default.xex").touch()
                save = self.root / "user-data" / game / "default/save.bin"
                save.parent.mkdir(parents=True)
                save.write_bytes(b"original")
                config = self.root / "user-data/config.ini"
                before = f"[game.{game}]\ndata_dir={data}\nlinux_provider=cerroverb.{game}\n"
                config.write_text(before)
                (folder / directory).mkdir()
                self.assertEqual(self.launch(game), [str(folder), f"--game_data_root={data}"])
                self.assertEqual(list((folder / directory).iterdir()), [])
                upgraded = config.read_bytes()
                ini = configparser.ConfigParser(interpolation=None)
                ini.read_string(upgraded.decode("utf-8"))
                self.assertEqual(ini[f"game.{game}"]["data_dir"], str(data))
                self.assertEqual(ini[f"game.{game}"]["linux_provider"], f"cerroverb.{game}")
                self.assertFalse(ini.getboolean("xbox360_intro", "enabled"))
                copies = list((self.root / "backups/config").glob("*/config.ini"))
                self.assertIn(before, [path.read_text() for path in copies])
                self.assertEqual(self.launch(game)[0], str(folder))
                self.assertEqual(config.read_bytes(), upgraded)
                self.assertCountEqual((self.root / "backups/config").glob("*/config.ini"), copies)
                self.assertEqual(save.read_bytes(), b"original")
                self.assertIn("--profile", self.launch(game, "--profile", "other", success=False))
                config.write_text(before + f"cerroverb_display=true\n[game.{game}.display]\n"
                                  "fullscreen=false\nwindow_width=1280\nwindow_height=720\nvsync=true\n")
                self.assertEqual(self.launch(game)[2:], ["--fullscreen=false", "--window_width=1280",
                                                        "--window_height=720", "--renut_vsync=true"])
                self.assertEqual(save.read_bytes(), b"original")

    def test_existing_native_data_is_never_replaced(self):
        folder = self.root / "external/espgaluda2-recomp"
        install_stub(folder / "espgaluda2_recomp")
        existing = folder / "game_data/default.xex"
        existing.parent.mkdir()
        existing.write_bytes(b"keep")
        config = self.root / "user-data/config.ini"
        config.parent.mkdir()
        config.write_text("[game.espgaluda2]\nlinux_provider=cerroverb.espgaluda2\n")
        self.assertEqual(self.launch("espgaluda2")[0], str(folder))
        override = self.root / "override"
        override.mkdir()
        (override / "default.xex").touch()
        self.assertEqual(self.launch("espgaluda2", "--data-dir", override)[1], f"--game_data_root={override}")
        self.assertEqual(existing.read_bytes(), b"keep")

    def test_local_edition(self):
        folder = self.root / "external/example"
        install_stub(folder / "demo")
        (folder / "roms").mkdir()
        (folder / "roms/demo.zip").touch()
        registry = self.root / "user-data/providers.json"
        registry.parent.mkdir()
        registry.write_text(json.dumps({
            "format": 1,
            "editions": [{"id": "demo-arcade", "title": "demo", "name": "Demo",
                          "platform": "arcade", "marker": "demo.zip"}],
            "providers": [{"id": "example.demo", "title": "demo", "edition": "demo-arcade",
                           "adapter": "native", "repository": "example/demo", "directory": "example",
                           "builds": {"linux-x64": "demo"}, "data": "roms"}],
        }))
        self.assertEqual(self.launch("demo-arcade")[0], str(folder))

    def test_arcade_release_layout(self):
        folder = self.root / "external/DonPachi-Recomp"
        rom = self.root / "game-data/donpachi/donpachi.zip"
        rom.parent.mkdir(parents=True)
        rom.touch()  # The external program owns ROM validation.
        wrapped = folder / "DonPachi-0.9.0-linux-x64/donpachi"
        install_stub(wrapped)
        result = self.launch("donpachi")
        self.assertEqual(result[0], str(wrapped.parent))
        self.assertEqual(result[result.index("--rom") + 1], str(rom))
        self.assertTrue(Path(result[result.index("--settings") + 1]).is_file())
        self.assertEqual(Path(result[result.index("--eeprom") + 1]).name, "donpachi.eeprom")

        flat = folder / "donpachi"
        install_stub(flat)
        self.assertEqual(self.launch("donpachi")[0], str(folder))
        flat.unlink()
        install_stub(folder / "another-version/donpachi")
        self.assertIn("Install DonPachi Recomp", self.launch("donpachi", success=False))
        wrapped.unlink()
        other = self.root.parent / "unrelated/donpachi"
        install_stub(other)
        wrapped.symlink_to(other)
        self.assertEqual(self.launch("donpachi")[0], str(folder / "another-version"))

    def test_arcade_file_and_profiles(self):
        install_stub(self.root / "external/DonPachi-Recomp/donpachi")
        folder = self.root / "街机 ROM"
        folder.mkdir()
        rom = folder / "DonPachi.ZIP"
        rom.touch()
        for profile, source in (("practice", rom), ("player-2", folder)):
            args = self.launch("donpachi", "--profile", profile, "--data-dir", source.relative_to(self.root))
            self.assertEqual(Path(args[args.index("--rom") + 1]), rom)
            save = self.root / "user-data/donpachi" / profile
            self.assertEqual(Path(args[args.index("--settings") + 1]), save / "donpachi.ini")
            self.assertEqual(Path(args[args.index("--eeprom") + 1]), save / "donpachi.eeprom")
        self.assertFalse((self.root / "user-data/donpachi/default").exists())
        self.assertEqual(list(folder.iterdir()), [rom])

    def test_external_game_holds_collection_until_exit(self):
        game = self.root / "external/DonPachi-Recomp/donpachi"
        install_stub(game)
        rom = self.root / "game-data/donpachi/donpachi.zip"
        rom.parent.mkdir(parents=True)
        rom.touch()
        game.write_text('#!/bin/sh\necho ready\nread -r done\nexit 17\n')
        other = self.root / "external/SDOJ-Recomp/DoDonPachi SaiDaiOuJou"
        install_stub(other)
        config = self.root / "user-data/config.ini"
        config.parent.mkdir()
        config.write_text("[game.sdoj]\neandis=true\n")
        with subprocess.Popen([LAUNCHER, "--root", self.root, "--game", "donpachi"],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as first:
            try:
                self.assertTrue(select.select([first.stdout], [], [], 5)[0])
                self.assertEqual(first.stdout.readline().strip(), "ready")
                self.assertIn("already running", self.launch("sdoj", success=False))
            finally:
                try:
                    first.communicate("done\n", timeout=5)
                except subprocess.TimeoutExpired:
                    first.kill()
                    first.wait(timeout=5)
                    raise
        self.assertEqual(first.returncode, 17)
        self.assertEqual(self.launch("sdoj")[0], str(other.parent))

    def test_sdoj_setup_without_tu(self):
        directory = self.root / "external/SDOJ-Recomp/sdoj-recomp-linux-amd64"
        install_stub(directory / "DoDonPachi SaiDaiOuJou")
        config = self.root / "user-data/config.ini"
        config.parent.mkdir()
        config.write_text("[game.sdoj]\neandis=true\n[display]\nfullscreen=false\n"
                          "window_width=960\nwindow_height=720\n")
        manifest = self.root / "runtime/included-games.txt"
        manifest.parent.mkdir()
        manifest.write_text("sdoj\n")
        result = self.launch("sdoj")
        self.assertEqual(result[0], str(directory))
        for argument in ("--input_backend=sdl", "--fullscreen=false", "--window_width=960",
                         "--window_height=720"):
            self.assertIn(argument, result)
        self.assertFalse(any(arg.startswith("--game_data_root=") for arg in result))
        for settings in ('input_backend="xinput"\n', '[input]\nbackend="sdl"\n'):
            (directory / "saidaioujou_recomp_tu1.toml").write_text(settings)
            self.assertFalse(any(arg.startswith("--input_backend=") for arg in self.launch("sdoj")))
        (directory / "saidaioujou_recomp_tu1.toml").unlink()
        self.environment["REX_INPUT_BACKEND"] = "sdl"
        self.assertFalse(any(arg.startswith("--input_backend=") for arg in self.launch("sdoj")))
        manifest.write_text("ketsui\n")
        self.assertIn("This build does not include this game", self.launch("sdoj", success=False))


if __name__ == "__main__":
    unittest.main()
