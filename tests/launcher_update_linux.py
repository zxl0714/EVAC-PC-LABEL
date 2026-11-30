"""Upgrade a synthetic Linux player installation through the release API and install code."""
import fcntl
import hashlib
import http.server
import json
import os
from pathlib import Path
import shutil
import ssl
import subprocess
import sys
import tarfile
import tempfile
import threading

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/collection'))
from linux_runtime import release_manifest, source_fields


def write(root, name, data, executable=False):
    target = root / name
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(data)
    target.chmod(0o755 if executable else 0o644)


def game_package(root, version, source=None):
    root.mkdir()
    write(root, 'EVAC PC LABEL', ('#!/bin/sh\necho ' + version + '\n').encode(), True)
    (root / 'evac-pc-label').symlink_to('EVAC PC LABEL')
    write(root, 'runtime/included-games.txt', b'ibara\n')
    write(root, 'runtime/bin-' + version, version.encode())
    (root / 'runtime/shared').symlink_to('bin-' + version)
    write(root, 'game-data/ibara/README.txt', version.encode())
    write(root, 'external/SDOJ-Recomp/EVAC-Setup.txt', version.encode())
    write(root, 'release.json', json.dumps(release_manifest(root, version, 'full', source)).encode())


def local_release_server(work, archive, record):
    key, cert = work / 'test-key.pem', work / 'test-cert.pem'
    subprocess.run(['openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '1',
                    '-subj', '/CN=github.com', '-addext',
                    'subjectAltName=DNS:github.com,DNS:api.github.com,DNS:release-assets.githubusercontent.com',
                    '-keyout', key, '-out', cert], check=True, capture_output=True)
    requests = []

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            requests.append((self.headers['Host'], self.path))
            if self.path == '/repos/zxl0714/EVAC-PC-LABEL/releases/latest':
                payload = json.dumps(record).encode()
            elif self.path.endswith(archive.name):
                self.send_response(302)
                self.send_header('Location', 'https://release-assets.githubusercontent.com/test-asset')
                self.send_header('Content-Length', '0')
                self.end_headers()
                return
            elif self.path == '/test-asset':
                payload = archive.read_bytes()
            else:
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header('Content-Length', str(len(payload)))
            self.end_headers()
            self.wfile.write(payload)

        def log_message(self, *args):
            pass

    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.load_cert_chain(cert, key)
    server.socket = tls.wrap_socket(server.socket, server_side=True)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server, requests, {**os.environ, 'EVAC_TEST_UPDATE_CA': str(cert),
                              'EVAC_TEST_UPDATE_HTTPS_PORT': str(server.server_port)}


def check(exe, work):
    old, new = work / 'old', work / 'new'
    game_package(old, '1.0')
    game_package(new, '1.1', source_fields('a' * 40, False))
    protected = {'game-data/ibara/custom.chd': b'player disc', 'logs/ibara/user.log': b'logs',
                 'user-data/ibara/state-99': b'saved game', 'user-data/config.ini': b'[collection]\ncheck_for_updates=false\n',
                 'external/SDOJ-Recomp/player-program': b'external', 'runtime/additional-file': b'local'}
    for name, data in protected.items():
        write(old, name, data)
    archive = work / 'EVAC-PC-LABEL-v1.1-linux-x64.tar.gz'
    with tarfile.open(archive, 'w:gz', dereference=False) as tar:
        for path in sorted(new.rglob('*')):
            tar.add(path, arcname=path.relative_to(new), recursive=False)
    url = 'https://github.com/zxl0714/EVAC-PC-LABEL/releases/download/v1.1/'
    asset = dict(name=archive.name, state='uploaded', size=archive.stat().st_size,
                 browser_download_url=url+archive.name, digest='sha256:'+hashlib.sha256(archive.read_bytes()).hexdigest())
    windows = dict(asset, name='EVAC-PC-LABEL-v1.1-win-x64.zip')
    partial = dict(asset, name=archive.name.replace('.tar.gz', '-partial.tar.gz'))
    record = dict(draft=False, prerelease=False, tag_name='v1.1',
                  html_url='https://github.com/zxl0714/EVAC-PC-LABEL/releases/tag/v1.1', assets=[windows, partial, asset])
    metadata = work / 'feed.json'

    def run(operation, root, error=None):
        result = subprocess.run([exe, operation, root, metadata], capture_output=True, text=True, timeout=20)
        if error is None:
            assert result.returncode == 0, result.stderr
        else:
            assert result.returncode and error in result.stderr, result.stderr
        return result.stdout.strip()

    metadata.write_text(json.dumps(dict(record, assets=[windows, partial])))
    run('select', old, 'No trusted Linux package')
    metadata.write_text(json.dumps(record))
    assert run('select', old) == url+archive.name
    run('remember', old)
    store = old / 'user-data/updates'
    server, requests, env = local_release_server(work, archive, record)
    try:
        for attempt in range(2):
            result = subprocess.run([exe, 'fetch', old], env=env, capture_output=True, text=True, timeout=10)
            assert result.returncode == 0 and result.stdout.strip() == 'v1.1', result.stderr
        assert [host for host, _ in requests] == ['api.github.com', 'github.com', 'release-assets.githubusercontent.com',
                                                  'api.github.com'], requests
        assert (store / archive.name).read_bytes() == archive.read_bytes()
    finally:
        server.shutdown()
        server.server_close()
    # The cached tarball is verified again immediately before any installed file changes.
    with (store / archive.name).open('ab') as out:
        out.write(b'damaged')
    run('apply', old, 'SHA-256 mismatch')
    shutil.copyfile(archive, store / archive.name)

    # A player file at a newly introduced program path must survive intact.
    new_name = 'runtime/bin-1.1'
    write(old, new_name, b'user file')
    manifest_before = (old / 'release.json').read_bytes()
    run('install', old, 'unowned file')
    assert (old / new_name).read_bytes() == b'user file'
    assert (old / 'release.json').read_bytes() == manifest_before
    (old / new_name).unlink()
    # Installing while a runtime owns this installation is refused.
    fd = os.open(old, os.O_RDONLY)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX)
        run('install', old, 'already running')
    finally:
        os.close(fd)

    # Restart after installing dependencies and the launcher, but before committing the manifest.
    txn = store / 'linux-transaction'
    shutil.rmtree(txn)
    backup = txn / 'backup'
    (backup / 'runtime').mkdir(parents=True)
    launcher = 'EVAC PC LABEL'
    shared = 'runtime/shared'
    retired = 'runtime/bin-1.0'

    def fingerprints(root):
        entries = json.loads((root / 'release.json').read_bytes())['files']
        result = {}
        for entry in entries:
            name = entry.pop('path')
            result[name] = entry
        return result

    before, after = fingerprints(old), fingerprints(new)
    changes = []
    for name in [new_name, shared, launcher, retired]:
        changes.append(dict(name=name, before=before.get(name), after=after.get(name)))
        if name in before:
            (old / name).rename(backup / name)
        if name in after:
            shutil.copy2(new / name, old / name, follow_symlinks=False)
    (store / 'pending-linux.json').write_text(json.dumps(dict(schema=1, files=changes)))
    run('recover', old)
    run('recover', old)
    assert subprocess.check_output([old / launcher], text=True).strip() == '1.0'
    assert (old / shared).is_symlink() and (old / shared).read_bytes() == b'1.0'
    assert not (old / new_name).exists()

    run('install', old)
    assert subprocess.check_output([old / 'evac-pc-label'], text=True).strip() == '1.1'
    assert (old / 'runtime/shared').read_bytes() == b'1.1'
    assert not (old / 'runtime/bin-1.0').exists()
    assert (old / 'release.json').read_bytes() == (new / 'release.json').read_bytes()
    assert (old / 'external/SDOJ-Recomp/EVAC-Setup.txt').read_bytes() == b'1.1'
    assert all((old / name).read_bytes() == data for name, data in protected.items())
    assert not (store / 'pending-linux.json').exists()
    print('Linux release selection, cached download, installation, restart target, rollback and player data passed')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as temp:
        check(sys.argv[1], Path(temp))
