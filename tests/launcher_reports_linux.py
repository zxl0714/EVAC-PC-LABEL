"""Exercise both upload dialogs and multipart retries against the real local report service."""
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from server import reports
from test_file_uploads import Storage


class RetryStorage(Storage):
    failures = 0

    def put(self, key, upload, number, body):
        if number == 2 and self.failures:
            self.failures -= 1
            self.calls.append(number)
            raise OSError('Temporary storage failure')
        return super().put(key, upload, number, body)


def check(executable, launcher, root):
    storage = RetryStorage()
    server = reports.serve(root / 'received', 0, storage)
    server.file_uploads.part_size = 1 << 20
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        collection = root / 'player install'
        user = collection / 'user-data'
        user.mkdir(parents=True)
        (user / 'config.ini').write_text(f'[community]\nendpoint = http://127.0.0.1:{server.server_port}/cave/api/v1\nnickname = Test Player\n')
        log = collection / 'logs'
        (log / 'daioujou').mkdir(parents=True)
        (log / 'daioujou/ps4-1234-56.log').write_text('PS4 game log\n')
        run = log / 'ibara/run-abc123'
        run.mkdir(parents=True)
        (run / 'play.log').write_text('native PS2 session\n')
        (run / 'private.bin').write_bytes(b'excluded')
        secret = root / 'private.txt'
        secret.write_bytes(b'not a game log')
        (run / 'linked.txt').symlink_to(secret)
        (run / 'folder').symlink_to(root, target_is_directory=True)
        early = log / 'futari/startup-error-123'
        early.mkdir(parents=True)
        (early / 'startup-error.txt').write_text('Xbox startup failure')
        (log / 'daioujou/ps4-other.log').symlink_to(secret)

        def invoke(operation, game):
            result = subprocess.run([executable, operation, collection, game], capture_output=True,
                                    text=True, timeout=30, env={**os.environ, 'QT_QPA_PLATFORM': 'offscreen'})
            assert result.returncode == 0, (operation, result.stderr)
            return result.stdout.strip()

        sessions = invoke('sessions', 'ibara').splitlines()
        assert sorted(sessions) == ['daioujou ps4-1234-56.log', 'futari startup-error-123', 'ibara run-abc123'], sessions
        for game, expected in [('daioujou', 'logs/ps4-1234-56.log'), ('ibara', 'logs/play.log'),
                               ('futari', 'logs/startup-error.txt')]:
            receipt = invoke('logs', game)
            body = (root / 'received' / (receipt + '.zip')).read_bytes()
            assert reports.inspect(body)['game'] == game
            with zipfile.ZipFile(io.BytesIO(body)) as archive:
                assert set(archive.namelist()) == {expected, 'report.json'}, archive.namelist()
                meta = json.loads(archive.read('report.json'))
                assert meta['message'] == 'fixture note' and meta['platform'] == 'linux'
                assert meta['nickname'] == 'Test Player' and meta['version'] != 'development'

        (collection / 'feedback.txt').write_text('fixture note')
        receipt = invoke('message', 'futari')
        body = (root / 'received' / (receipt + '.zip')).read_bytes()
        assert reports.inspect(body)['message'] == 'fixture note'
        with zipfile.ZipFile(io.BytesIO(body)) as archive:
            assert set(archive.namelist()) == {'logs/feedback.txt', 'report.json'}
            assert archive.read('logs/feedback.txt') == b'fixture note'

        oversized = run / 'oversized.log'
        with oversized.open('wb') as out:
            out.write(b'launch context\n')
            out.seek(1 << 26)
            out.write(b'\nERROR score request failed\n')
            out.seek(129 << 20)
            out.write(b'\nexit context\n')
        receipt = invoke('logs', 'ibara')
        with zipfile.ZipFile(root / 'received' / (receipt + '.zip')) as archive:
            excerpt = archive.read('logs/oversized.log')
            assert all(text in excerpt for text in (b'launch context', b'ERROR score request failed', b'exit context'))
            assert b'oversized.log' in archive.read('logs/upload-selection.txt')
            assert len(excerpt) < (5 << 20) and archive.read('logs/play.log') == b'native PS2 session\n'
        oversized.unlink()

        # A real launcher failure before execv should be available on the next GUI launch.
        failed = subprocess.run([launcher, '--root', collection, '--game', 'rtype-final'],
                                capture_output=True, text=True, timeout=15)
        assert failed.returncode and failed.stderr
        receipt = invoke('logs', 'rtype-final')
        with zipfile.ZipFile(root / 'received' / (receipt + '.zip')) as archive:
            assert failed.stderr.strip().encode() in archive.read('logs/startup-error.txt')

        payload = b'ab' * 1200000
        (collection / 'player file.bin').write_bytes(payload)
        receipt = invoke('file', 'dodonpachi')
        assert storage.objects['player-file-reports/' + receipt] == payload
        assert storage.calls == [1, 2, 2, 3], storage.calls
        storage.calls.clear()
        storage.failures = 3
        receipt = invoke('retry', 'donpachi')
        assert storage.objects['player-file-reports/' + receipt] == payload
        assert storage.calls == [1, 2, 2, 2, 2, 3], storage.calls
        before = set(storage.parts)
        assert not invoke('cancel', 'daioujou-ps2')
        assert set(storage.parts) == before
    finally:
        server.shutdown()
        server.server_close()


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as temp:
        check(sys.argv[1], sys.argv[2], Path(temp))
