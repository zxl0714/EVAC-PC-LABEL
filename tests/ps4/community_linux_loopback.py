"""Run the native PS4 community client against disposable local leaderboards."""
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from server.games import daioujou, esprade, feveron, garegga, ketsui
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from replay_fixture import record


@contextmanager
def serve(server):
    with server:
        thread = threading.Thread(target=server.serve_forever, kwargs={"poll_interval": 0.02})
        thread.start()
        try:
            yield server.server_port
        finally:
            server.shutdown()
            thread.join()


def write_config(scene, port, route):
    config = scene / "community.ini"
    config.write_text(f"[community]\nenabled=true\nnickname=Ａlice\nendpoint=http://127.0.0.1:{port}{route}\n", encoding="utf-8")
    return config


def check_cancel(executable, scene):
    admitted = threading.Event()
    release = threading.Event()

    class PausedHealth(BaseHTTPRequestHandler):
        def do_GET(self):
            if self.path.endswith("/health"):
                admitted.set()
            release.wait(10)

    with serve(ThreadingHTTPServer(("127.0.0.1", 0), PausedHealth)) as port:
        config = write_config(scene, port, "/ketsui/api/v1")
        with subprocess.Popen([executable, "cancel", config, scene / "cancelled"], stdin=subprocess.PIPE) as process:
            try:
                if not admitted.wait(5):
                    raise RuntimeError("The HTTP health request did not reach the server")
                process.communicate(b"!", timeout=6)
                if process.returncode:
                    raise RuntimeError("The client did not cancel the active request and queued requests")
            finally:
                release.set()
                if process.poll() is None:
                    process.kill()


def main(executable):
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        subprocess.run([executable, root / "offline"], check=True, timeout=15)
        for module in (ketsui, daioujou, esprade, feveron, garegga):
            game = module.__name__.split(".")[-1]
            scene = root / game
            scene.mkdir()
            store = module.Store(scene / "scores.sqlite3")
            with serve(ketsui.Server(0, store)) as port:
                config = write_config(scene, port, store.api)
                subprocess.run([executable, "scores", config, scene / "client", game], check=True, timeout=20)
        scene = root / "replays"
        scene.mkdir()
        store = ketsui.Store(scene / "scores.sqlite3")
        with serve(ketsui.Server(0, store)) as port:
            config = write_config(scene, port, store.api)
            payload = scene / "replay.zlib"
            payload.write_bytes(zlib.compress(record("ketsui")))
            subprocess.run([executable, "replays", config, scene / "client", payload], check=True, timeout=20)
        check_cancel(executable, root)


if __name__ == "__main__":
    main(sys.argv[1])
