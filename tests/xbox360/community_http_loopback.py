"""Exercise the same native HTTP client used by the Xbox game host."""
import json
import subprocess
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class Handler(BaseHTTPRequestHandler):
    def respond(self, status, body):
        self.send_response(status)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def do_GET(self):
        if self.path == "/health":
            self.respond(200, b'{"status":"ok"}')
        elif self.path == "/redirect":
            self.send_response(302)
            self.send_header("Location", "/health")
            self.end_headers()
        elif self.path == "/invalid-json":
            self.respond(200, b"{")
        elif self.path == "/large":
            self.respond(200, b" " * (12 * 1024 * 1024 + 1))
        elif self.path == "/slow":
            self.server.finished.wait(6)
        else:
            self.respond(404, b"{}")

    def do_POST(self):
        if self.path != "/echo" or self.headers.get_content_type() != "application/json":
            self.respond(400, b"{}")
            return
        self.respond(200, self.rfile.read(int(self.headers["Content-Length"])))

    def log_message(self, *_):
        pass


def main(program):
    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        server.finished = threading.Event()
        worker = threading.Thread(target=server.serve_forever)
        worker.start()
        try:
            result = subprocess.run(
                [program, "--probe", f"http://127.0.0.1:{server.server_port}"],
                check=True, stdout=subprocess.PIPE, text=True, timeout=20)
            report = json.loads(result.stdout.strip().splitlines()[-1])
            assert report["health"] == {"status": "ok"}
            assert report["echo"] == {"nickname": "TransportTest", "score": "9007199254740993"}
            assert report["redirectStatus"] == 302
            assert report["invalidJsonError"] == 13 and report["largeResponseError"] == 111
            assert report["busy"] > 0 and report["cancelled"] > 0
            assert report["stopMs"] < 2000
        finally:
            server.finished.set()
            server.shutdown()
            worker.join()


if __name__ == "__main__":
    main(sys.argv[1])
