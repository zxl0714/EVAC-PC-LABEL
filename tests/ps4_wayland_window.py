"""Run the PS4 window handoff test on a private Wayland display."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time


def main(weston, player, gpu):
    with tempfile.TemporaryDirectory(prefix="evac-wayland-") as directory:
        env = {**os.environ, "XDG_RUNTIME_DIR": directory, "WAYLAND_DISPLAY": "wayland-evac",
               "SDL_VIDEO_DRIVER": "wayland", "SDL_AUDIO_DRIVER": "dummy"}
        env.pop("DISPLAY", None)
        with subprocess.Popen([weston, "--no-config", "--backend=headless", "--renderer=pixman",
                               "--shell=kiosk-shell.so", "--socket=wayland-evac", "--idle-time=0"],
                              cwd=directory, env=env) as compositor:
            try:
                socket = Path(directory) / env["WAYLAND_DISPLAY"]
                deadline = time.monotonic() + 10
                while not socket.is_socket():
                    if compositor.poll() is not None or time.monotonic() >= deadline:
                        raise RuntimeError("Weston did not open its Wayland display")
                    time.sleep(0.05)
                subprocess.run([player, gpu], env=env, cwd=directory, check=True, timeout=30)
            finally:
                compositor.terminate()
                try:
                    compositor.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    compositor.kill()


if __name__ == "__main__":
    main(*sys.argv[1:])
