"""Exercise the managed reader using tiny base/update PKGs built without game data."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def main():
    compiler, mono, upstream, reader, sample = map(Path, sys.argv[1:])
    env = dict(os.environ, MONO_PATH=str(upstream.parent))
    zeros, custom = "0" * 32, "a" * 32
    content_id = "UP0000-CUSA00000_00-0000000000000000"
    with tempfile.TemporaryDirectory(prefix="evac-pkg-") as directory:
        root = Path(directory)
        builder = root / "Fixture.exe"
        subprocess.run([compiler, f"-r:{upstream}", f"-out:{builder}",
                        Path(__file__).parent / "ps4/BuildImportFixture.cs"], check=True)

        def make(name, category, product, key):
            path = root / name
            subprocess.run([mono, builder, path, category, product, key], env=env, check=True)
            return path

        def extract(name, *packages):
            out = root / name
            result = subprocess.run([mono, reader, out, *(file for file, _ in packages)], env=env,
                                    input="".join(key + "\n" for _, key in packages),
                                    text=True, capture_output=True, timeout=30)
            return out, result

        base = make("本体 game.pkg", "gd", content_id, zeros)
        update = make("update.pkg", "gp", content_id, custom)
        other = make("other.pkg", "gp", content_id[:-1] + "1", zeros)

        out, result = extract("merged", (update, custom), (base, zeros))
        assert result.returncode == 0, result.stderr
        assert (out / "base-only").read_bytes() == b"base"
        assert (out / "overlaid").read_bytes() == b"short"
        assert (out / "sce_sys/param.sfo").read_bytes().startswith(b"\x00PSF")
        assert "100" in result.stdout.splitlines()
        for name, packages in [("wrong-key", [(update, zeros)]),
                               ("unrelated", [(base, zeros), (other, zeros)]),
                               ("two-bases", [(base, zeros), (base, zeros)])]:
            out, result = extract(name, *packages)
            assert result.returncode != 0 and result.stderr.strip(), name
            assert not out.exists(), name
        existing, result = extract("merged", (base, zeros))
        assert result.returncode != 0 and (existing / "overlaid").read_bytes() == b"short"

        # The clean Debian player job reuses this authored package without installing Mono.
        sample.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(base, sample)


if __name__ == "__main__":
    main()
