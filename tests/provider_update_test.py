"""Test the installer in a disposable library without running any downloaded code."""
import hashlib
import io
import json
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import zipfile

test = Path(sys.argv[1]).resolve()
providers = json.loads((Path(__file__).parents[1] / "launcher/providers.json").read_text())["providers"]
windows = sys.platform == "win32"
target = "windows-x64" if windows else "linux-x64"
pattern = "*.zip" if windows else "*.tar.gz"

with tempfile.TemporaryDirectory() as folder:
    root = Path(folder)
    metadata = root / "release.json"

    def install(provider, archive, error="", digest=None, repo=None):
        tag = "v1.2.3"
        url = f"https://github.com/{repo or provider['repository']}/releases/download/{tag}/{archive.name}"
        asset = dict(name=archive.name, size=archive.stat().st_size, browser_download_url=url,
                     digest="sha256:" + (digest or hashlib.sha256(archive.read_bytes()).hexdigest()))
        metadata.write_text(json.dumps(dict(tag_name=tag, assets=[asset])))
        result = subprocess.run([test, root, provider["id"], metadata, archive], capture_output=True, text=True)
        if error:
            assert result.returncode and error in result.stderr, result.stderr
        else:
            assert not result.returncode, result.stderr

    for provider in providers:
        if target not in provider["builds"]:
            continue
        exe = provider["builds"][target]
        dest = root / "external" / provider["directory"]
        dest.mkdir(parents=True)
        for name in ("save.dat", "futari.toml", "settings.ini", "donpachi.eeprom"):
            (dest / name).write_text("player")
        if len(sys.argv) > 2:
            prefix = provider["repository"].split("/")[1].lower().replace("-recomp", "")
            archive, = [f for f in Path(sys.argv[2]).glob(pattern) if f.name.lower().startswith(prefix)
                        and "vulkan" not in f.name and ("win" in f.name or "linux" in f.name)]
        else:
            archive = root / ("fixture-win64.zip" if windows else "fixture-linux-x64.tar.gz")

            def pack(extra):
                files = {"wrapper/" + exe: b"fixture", "wrapper/save.dat": b"overwrite",
                         "wrapper/futari.toml": b"overwrite", **extra}
                if windows:
                    with zipfile.ZipFile(archive, "w") as out:
                        for name, data in files.items():
                            out.writestr(name, data)
                else:
                    with tarfile.open(archive, "w:gz") as out:
                        for name, data in files.items():
                            entry = tarfile.TarInfo(name)
                            entry.size = len(data)
                            out.addfile(entry, io.BytesIO(data))
            pack({"../escape": b"bad"})
            install(provider, archive, "Invalid provider file name")
            assert not (dest / exe).exists()
            pack({})
            install(provider, archive, "SHA-256", digest="0" * 64)
            install(provider, archive, "Invalid provider download", repo="other/other")
        install(provider, archive)
        install(provider, archive)
        for name in ("save.dat", "futari.toml", "settings.ini", "donpachi.eeprom"):
            assert (dest / name).read_text() == "player"
        print(provider["id"], "OK")