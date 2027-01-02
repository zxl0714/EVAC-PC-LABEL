"""Prepare only the SDK, never the game or a precompiled provider binary."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile

REV = "cf0afe107d02fa16980e8c8f90a5969aafac81a7"
TREE = "efb8a02a1af9b2ccef8b56564ef45da5bc689ade"
SDK = "thirdparty/rexglue-sdk"
PATCH = Path(__file__).resolve().with_name("v1.51.4.patch")


def prepare(cache):
    path = cache / ("sdoj-" + hashlib.sha256(PATCH.read_bytes()).hexdigest()[:12])
    if not path.exists():
        cache.mkdir(parents=True, exist_ok=True)
        staging = Path(tempfile.mkdtemp(dir=cache, prefix="sdoj-build-"))
        subprocess.run(["git", "clone", "--depth=1", "--filter=blob:none", "--sparse",
                        "--branch=v1.51.4", "https://github.com/eandis/SDOJ-Recomp.git",
                        str(staging)], check=True, stdout=sys.stderr)
        verify_revision(staging)
        git(staging, "sparse-checkout", "set", SDK)
        git(staging, "apply", "--index", str(PATCH))
        staging.rename(path)
    verify_revision(path)
    if git(path, "write-tree", "--prefix=" + SDK + "/") != TREE:
        raise RuntimeError("Unexpected patched SDOJ SDK tree")
    git(path, "diff", "--exit-code", "--", SDK)
    print((path / SDK).resolve().as_posix())


def git(root, *args):
    return subprocess.check_output(["git", "-C", str(root), *args], text=True).strip()


def verify_revision(root):
    if git(root, "rev-parse", "HEAD") != REV:
        raise RuntimeError("Unexpected SDOJ-Recomp revision")


if __name__ == "__main__":
    prepare(Path(sys.argv[1]))
