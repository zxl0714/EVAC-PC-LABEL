"""Exercise launcher and SDK on loopback. Never submit to a live service."""
import base64
import hashlib
import io
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import subprocess
import sys
import os
import tempfile
import zipfile
import threading
from urllib.parse import urlsplit, parse_qs

DATA = b'test-replay'
SHA = hashlib.sha256(DATA).hexdigest()
FORMATS = {'demo': 'demo-v1', 'futari': 'futari-xstorage-v1', 'espgaluda2': 'espgaluda2-native-v2',
           'guwange': 'guwange-base-native-v1', 'sdoj': 'sdoj-disc-native-v1',
           'ketsui': 'ketsui-npscore-1.02', 'daioujou': 'daioujou-npscore-1.04',
           'esprade': 'esprade-npscore-1.04', 'feveron': 'feveron-npscore-1.00',
           'garegga': 'garegga-npscore-1.00'}
DIRECTORY = dict(format=1, editions=[dict(id='demo-test', title='demo', name='Demo', platform='arcade',
                                        marker='test.zip', tips=[dict(edition='Arcade', text=dict(en='Demo guide'))])],
                 providers=[dict(id='demo.provider', title='demo', edition='demo-test', adapter='native',
                                 repository='example/demo', directory='test-app', data='roms', community=True,
                                 protocol='native-v1', replayFormat='demo-v1', saveFormat='demo-save-v1',
                                 builds={'windows-x64': 'test.exe'})])


class Service(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def reply(self, body, status=200, **headers):
        if not isinstance(body, bytes):
            body = json.dumps(body).encode()
        self.send_response(status)
        self.send_header('Content-Length', str(len(body)))
        for k, v in headers.items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        url = urlsplit(self.path)
        if url.path == '/directory':
            self.reply(b'{' if self.server.synced else DIRECTORY)
            self.server.synced = True
            return
        _, games, game, op, *rest = url.path.split('/')
        assert games == 'games'
        fmt = FORMATS[game]
        ps4 = 'npscore' in fmt
        key = 'board' if ps4 else 'view'
        view_id = {'sdoj': 23, 'espgaluda2': 24, 'guwange': 1}.get(game, 100)
        if op == 'boards':
            if game == 'futari':
                return self.reply(dict(boards=[dict(view=view, rules='standard', players=4)
                                               for view in (100, 101, 102, 103, 104, 110, 111, 120, 300, 500, 520)]))
            if ps4:
                boards = [dict(id=6 if game == 'daioujou' else 0, mode='arcade', ship='all')]
                if game == 'ketsui':
                    boards = [dict(id=base + i, mode=mode, ship=ship)
                              for base, mode in [(0, 'arcade'), (10, 'arcade_2'), (20, 'arcade_sp'), (40, 'deathtiny')]
                              for i, ship in enumerate(('all', 'type_a', 'type_b'))]
                    boards.append(dict(id=99, mode='unclassified', ship='unclassified'))
                return self.reply(dict(boards=boards))
            return self.reply(dict(boards=[dict(view=view_id, rules='standard', players=4)]))
        if op == ('leaderboards' if ps4 else 'leaderboard'):
            query = parse_qs(url.query)
            if game == 'futari':
                assert query[key][0] in ('100', '101', '102', '103', '104', '110', '111', '120', '300', '500', '520')
            elif game == 'ketsui':
                assert query[key][0] in ('0', '20', '22', '42')
            elif ps4:
                assert query[key] == (['6'] if game == 'daioujou' else ['0'])
            else:
                assert query[key] == [str(view_id)]
            assert query['rules'] == ['standard'] and query['start'] == ['1']
            rows = []
            for i, nick in enumerate(['Player 1', 'Player 2', 'Player 3', 'Player 4']):
                row = dict(nickname=nick, rank=i+1, score=str(482953119-i*20560000), id='c'*32, build='fixture')
                if ps4:
                    if game == 'ketsui':
                        row['nickname'] = 'Board ' + query[key][0]
                    selector = dict(garegga=104, ketsui=5, daioujou=3, esprade=5, feveron=275)[game]
                    stage = dict(garegga=12, ketsui=159, daioujou=132, esprade=25, feveron=10)[game]
                    comment = [f'U1={stage},U0={selector},U2=0,', 'U0=0,U1=31,', 'U0=2,U0=3,U1=1,U1=2,', 'U0=5,U1=12,'][i]
                    row['comment_base64'] = base64.b64encode(comment.encode().ljust(64, b'\0')).decode()
                    if i == 3:
                        row['replay_character'] = 0
                        row['replay_stage'] = dict(garegga=14, ketsui=95, daioujou=167, esprade=0, feveron=21)[game]
                if game in ('espgaluda2', 'guwange'):
                    row['columns'] = [dict(id=0x10000008, type=1, value=1)]
                if game == 'futari':
                    # Includes an old entry with no character metadata.
                    if query[key]==['100'] and i<3:
                        row['columns']=[dict(id=4,type=1,value=i%2),dict(id=5,type=1,value=i//2)]
                    elif query[key]==['110']:
                        row['columns']=[dict(id=4,type=1,value=i%2),dict(id=5,type=1,value=i//2)]
                if not ps4 and game != 'demo' and not i:
                    column, value = dict(futari=(6, 5), espgaluda2=(0x1000000c, 5),
                                         guwange=(0x10000006, 6), sdoj=(0x10000006, 0))[game]
                    row.setdefault('columns', []).append(dict(id=column, type=1, value=value))
                if not i:
                    if ps4:
                        row.update(entry_id='a'*32, replay=dict(sha256=SHA, size=len(DATA), format=fmt))
                    else:
                        row.update(replay_id='a'*32, replay_size=len(DATA), replay_format=fmt)
                        if game != 'futari':
                            row['replay_sha256'] = SHA
                rows.append(row)
            return self.reply({key: int(query[key][0]), 'entries' if ps4 else 'rows': rows,
                               'rules': 'standard', 'total': len(rows), 'start': 1})
        raw = DATA if rest[0] == 'a'*32 else b'bad-replay!'
        if ps4:
            assert op == 'entries' and rest[1] == 'replay'
            return self.reply(raw, **{'X-Replay-SHA256': SHA, 'X-Replay-Format': fmt})
        assert op == 'replays'
        obj = dict(id=rest[0], format=fmt, sha256=SHA, score_id='c'*32)
        obj['size' if game == 'futari' else 'bytes'] = len(raw)
        obj['payload' if game == 'futari' else 'data'] = base64.b64encode(raw).decode()
        self.reply(obj)

    def do_POST(self):
        if self.path == '/reports':
            with zipfile.ZipFile(io.BytesIO(self.rfile.read(int(self.headers['Content-Length'])))) as archive:
                report = json.loads(archive.read('report.json'))
                assert report['game'] == 'futari'
                if report['message'] == 'check':
                    data = archive.read('logs/runtime-check.txt')
                    assert b'game=futari\nstate=' in data and b'\ndata=' in data
                else:
                    assert report['message'] == 'omit'
                    assert set(archive.namelist()) == {'report.json', 'logs/feedback.txt'}
            self.reply(dict(id='feedback-test'), status=201)
            return
        _, _, game, op = self.path.split('/')
        body = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        ps4 = 'npscore' in FORMATS[game]
        if not ps4:
            assert body['protocol'] == 1
        if op == 'scores':
            assert body['score'] == '12345'
        else:
            assert op == 'replays' and body['sha256'] == SHA and body['format'] == FORMATS[game]
            assert base64.b64decode(body['payload_base64' if ps4 else 'payload' if game == 'futari' else 'data']) == DATA
        self.reply(dict(ok=True))


if __name__ == '__main__':
    with ThreadingHTTPServer(('127.0.0.1', 0), Service) as server:
        server.synced = False
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            with tempfile.TemporaryDirectory() as folder:
                name = os.path.join(folder, "demo-v2.0.0-win64.zip")
                with zipfile.ZipFile(name, "w") as archive:
                    archive.writestr("release/test.exe", b"offline-program")
                subprocess.run([sys.argv[1], '--community-checks', f'http://127.0.0.1:{server.server_port}'],
                               env=dict(os.environ, EVAC_DROP_FIXTURE=name), check=True, timeout=60)
        finally:
            server.shutdown()
