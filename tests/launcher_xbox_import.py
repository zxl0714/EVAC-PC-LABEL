"""Import authored Xbox discs and XBLA containers with the Linux launcher's native code."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile

from test_xbla_extract import fixture
from test_xbox360_extract_native import iso


def exercise(executable, root, game, source, name, payload, reject=None, cancel=False):
    collection = root / (game + " collection")
    destination = collection / "game-data" / game
    destination.mkdir(parents=True, exist_ok=True)
    guide = destination / "README.txt"
    guide.write_bytes(b"placement guide")
    config = collection / "user-data/config.ini"
    config.parent.mkdir(exist_ok=True)
    config.write_bytes(f"[game.{game}]\ndata_dir=other folder\n".encode())
    before = {p: p.read_bytes() for p in [config, *destination.rglob("*")] if p.is_file()}
    with source.open("rb") as stream:
        source_hash = hashlib.file_digest(stream, "sha256").digest()
    result = subprocess.run([executable, game, source, collection, name, str(len(payload)),
                             hashlib.sha256(payload).hexdigest(), "cancel" if cancel else "import"],
                            capture_output=True, text=True, timeout=20)
    assert not list(destination.parent.glob(".copy-*"))
    assert guide.read_bytes() == b"placement guide"
    with source.open("rb") as stream:
        assert hashlib.file_digest(stream, "sha256").digest() == source_hash
    if reject:
        assert result.returncode == 1 and reject in result.stderr, result
        assert {p: p.read_bytes() for p in [config, *destination.rglob("*")] if p.is_file()} == before
    else:
        assert result.returncode == 0, result.stderr
        assert (destination / name).read_bytes() == payload
        assert config.read_bytes() != before[config]


def main():
    executable = Path(sys.argv[1]).resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="evac Xbox 导入 ") as area:
        root = Path(area)
        disc = root / "disc image.iso"
        payload = iso(disc)
        exercise(executable, root, "futari", disc, "default.xex", payload, "cancelled", cancel=True)
        exercise(executable, root, "futari", disc, "default.xex", b"wrong", "Unsupported or incomplete")
        iso(disc, filename="../escape")
        exercise(executable, root, "futari", disc, "default.xex", payload, "Unsafe filename")
        iso(disc)
        exercise(executable, root, "futari", disc, "default.xex", payload)
        exercise(executable, root, "futari", disc, "default.xex", payload, "not empty")
        xbla = root / "原始内容包"
        package, contents, *_ = fixture(boundary=True)
        xbla.write_bytes(fixture(dlc=True)[0])
        exercise(executable, root, "guwange", xbla, "module/sample.bin", contents, "Expected XBLA")
        damaged = bytearray(package)
        damaged[-4096] ^= 1
        xbla.write_bytes(damaged)
        exercise(executable, root, "guwange", xbla, "module/sample.bin", contents, "checksum mismatch")
        xbla.write_bytes(package)
        exercise(executable, root, "guwange", xbla, "module/sample.bin", contents)
        exercise(executable, root, "guwange", xbla, "module/sample.bin", contents, "not empty")
    print("Xbox disc and XBLA import, validation, cancellation and existing-data checks passed")


if __name__ == "__main__":
    main()
