"""Collection source boundary audit and shared preparation utilities."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[2]
LOCAL = {'.local', '.deps', 'game-data', 'prepared', 'generated', 'runtime', 'out',
         'build', 'releases', 'reports', 'logs', 'cache', 'source'}
TEXT = {'.py', '.ps1', '.md', '.txt', '.json', '.ini', '.cpp', '.h', '.hpp', '.c', '.cs',
        '.cmake', '.toml', '.in', '.manifest', '.yml', '.yaml', '.bat', '.gitignore',
        '.s', '.inc', '.inja', '.glsl', '.hlsl', '.vert', '.frag', '.comp',
        '.psm1', '.psd1', '.html', '.rc', '.java'}
SECRET = re.compile(rb'-----BEGIN (?:RSA |EC |OPENSSH |DSA )?PRIVATE KEY-----|'
                    rb'gh[pousr]_[A-Za-z0-9]{30,}|github_pat_[A-Za-z0-9_]{40,}')
LAUNCHER_FONTS = {
    'launcher/fonts/saira/Saira.ttf': 'b4c31da11b0f202b49278ca1b1bd8cf661e440112c62500e0177a946e8d123c2',
    'launcher/fonts/wenyuan/WenYuanRoundedSC-Regular.ttf': '8609ea189b6cedef06f842486702a8132732eb98df11f2db161b04745cdd2bca',
    'launcher/fonts/selawik/selawk.ttf': 'e9d98518d8ac2817782a9a382430463a2e0793ea68350b695bb727d9a830ee1c',
    'launcher/fonts/selawik/selawksb.ttf': '0a9e9d0549a10f24bef9b3a29e06fe6e0b5c21e7a784c503b048a307841a7783',
}
RUNTIME_ARTWORK = {
    'backends/ps4/artwork/x-arrange-184x40.png':
        '63d2b6995a805c840f2f6c93d4ce30ca8a7009b9c36cfbe213192f8a2a3c8777',
    'backends/ps4/artwork/x-arrange-264x56.png':
        'deb4bb75632dd6f6c02e304ff049284642361074d133d6a7b1f54b155a2c489f',
    'backends/ps4/artwork/ketsui-x-arrange-331x58.png':
        '2eecbbd06a0e2cb380656e4dcc75cc2414a762df7c6f46593db8b92158640875',
    'backends/ps4/artwork/ketsui-x-arrange-188x44.png':
        '99167cbc17ef480708f9d79d7013ce285a4159e846dbff53e8cf534b5f3e3c58',
    'backends/ps4/artwork/ketsui-x-arrange-171x18.png':
        '6d1e0d7edeb2a08a018ae16edcfde84c72f93a1ac0aad61accf2fb9f5f470dc3',
    'backends/ps4/artwork/ketsui-x-arrange-160x13.png':
        '9fa80d7621b6e2a8b39af564047084ff5516ef47dd373a50a76e010735b7329b',
    'backends/ps4/artwork/daioujou-death-label.png':
        '860e21e294431c18e2c7d99852261f50ff5a41a1fd1e676139cac17641d52540',
}
DOC_SCREENSHOTS = {
    'docs/images/launcher.png':
        'f64ab48063764a9a5e034950216049a0fa20154f731c2448652c499d80429606',
    'docs/images/launcher-data.png':
        'e9407c0e9f608c6e7e25cb05c3897d76d9b406613ecf0cced3d1fa128098ad2e',
    'docs/images/launcher-details.png':
        'a65cb85ccb0c4ee379ec8bbb943b316749dbe7c537627ac89f609988b95e5df9',
    'docs/images/ketsui-x-arrange.jpg':
        'c92de91289b8fdcb3ffb3b295561c219362dec19021b0b71674859f307c525f4',
    'docs/images/daioujou-death-label-menu.png':
        'd608819448f7986fa43f9367dbe57fbabc3a76865707e49f93c14aecef812bcc',
    'docs/images/daioujou-death-label-gameplay.png':
        '7ca642c277cacdf56f1750d76dfa19830e24a820bb43ce37098feb49f1ae405d',
    # Images for the historical launcher design mockup.
    'launcher/assets/futari.jpg':
        'deb7097c249c2b6f77e5fe3cad309eff858af9f8105f541a90c4c2b955a15aaf',
    'launcher/assets/espgaluda2.jpg':
        '3ea98164208a37b53b38e3aa8684e5c31f22aa09827518e3664fde6c327d69dd',
    'launcher/assets/ketsui.png':
        '006737cb4eb290839538386d004bc34a8c2b92a020e00596151f06b96c33b48e',
    'launcher/assets/daioujou.jpg':
        '5355e708e0038b9b077fe9d91263acda3d6d19aafdf70ec1cb38f4edfef1c241',
    'launcher/assets/esprade.jpg':
        'b2ae1c30532ea4297abfa1511a7e025bff5b9ed6b8dfc7bda3ddd7736c4177be',
}


def digest(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def reject_link(path):
    path = Path(path).absolute()
    for part in (path, *path.parents):
        if part.is_symlink() or part.is_junction():
            raise ValueError(f'Linked source/output: {path.name}')
        if part == ROOT:
            break


def config_path(root=ROOT):
    """Read-only config lookup; relative game paths remain collection-relative."""
    root = Path(root)
    current = root / 'user-data/config.ini'
    reject_link(current)
    if current.exists():
        return current
    legacy = root / 'config.ini'
    reject_link(legacy)
    return legacy if legacy.exists() else current


def write_json_new(path, value):
    reject_link(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open('x', encoding='utf-8', newline='\n') as stream:
        json.dump(value, stream, indent=2, ensure_ascii=False)
        stream.write('\n')


def audit_source(root=ROOT):
    root = Path(root).resolve()
    raw = subprocess.check_output(['git', '--no-optional-locks', '-C', str(root),
                                  'ls-files', '-z', '--cached', '--others', '--exclude-standard'])
    names = sorted(set(p.decode('utf-8') for p in raw.split(b'\0') if p))
    # A development checkout may omit the retired scripts through sparse checkout.
    # An accidentally missing file in a normal checkout still fails the audit.
    archived = subprocess.check_output(['git', '-C', str(root), 'ls-files', '-t', '-z', '--', 'legacy/'])
    skipped = {item[2:].decode() for item in archived.split(b'\0') if item.startswith(b'S ')}
    names = [name for name in names if name not in skipped or (root / name).exists()]
    # Only dependency roots pinned in both the lock and Git index may be skipped.
    # Their own source trees are restored as independent submodules, not vendored
    # recursively by a source/package scan.
    from sdk_sources import index_links, locked_modules
    actual_links = index_links(root)
    expected_links = {item['path']: item['commit'] for item in locked_modules(root)}
    if actual_links != expected_links:
        raise ValueError('SDK dependency index differs from its source lock')
    from generate_artwork import artwork, branding
    art={entry['path'] for entry in artwork(root)}
    brand={entry['path'] for entry in branding(root)}
    from ps2_game import analysis_sources
    from ps2_ibara import analysis_sources as ibara_analysis_sources
    from ps2_daioujou import analysis_sources as daioujou_analysis_sources
    from ps2_rtype import analysis_sources as rtype_analysis_sources
    analysis={**analysis_sources(root), **ibara_analysis_sources(root),
              **daioujou_analysis_sources(root), **rtype_analysis_sources(root)}
    wsl_driver_sources = {'tools/ps2-gs/wsl/build.sh', 'tools/ps2-gs/wsl/run-ps2.sh',
                          'tools/ps2-gs/wsl/dozen.patch'}
    movie_fixtures = {
        # FFmpeg testsrc2 for PS2 save/load, and red frames with an AAC tone for PS4.
        'tests/fixtures/ps2-mpeg-open-gop.m2v': '053d989f50649045c0deab488576ee425c306f601372b067f975cf90ed739924',
        'tests/fixtures/media/red-aac-v1.mp4': 'a9bd25cf8702fc6b02dfbe57458c511915e69520f2265c4842996a9638424e66',
    }
    count, total = 0, 0
    for name in names:
        if not name.isascii():
            raise ValueError(f'Source filenames must use ASCII: {name}')
        if name in actual_links:
            continue
        first = Path(name).parts[0].casefold()
        if (first in LOCAL or first.startswith('user-data') or name == 'config.ini'
                or name.startswith(('tools/apps/', 'tools/downloads/', 'tools/state/'))):
            raise ValueError(f'Local data in source selection: {name}')
        path = root / name
        reject_link(path)
        if name in movie_fixtures:
            if digest(path) != movie_fixtures[name]:
                raise ValueError(f'Decoder test fixture differs from its synthetic source: {name}')
            count += 1
            total += path.stat().st_size
            continue
        if name in LAUNCHER_FONTS:
            if digest(path) != LAUNCHER_FONTS[name]:
                raise ValueError(f'Launcher font differs from the reviewed file: {name}')
            count += 1
            total += path.stat().st_size
            continue
        if name in RUNTIME_ARTWORK:
            if digest(path) != RUNTIME_ARTWORK[name]:
                raise ValueError(f'Runtime artwork differs from the reviewed image: {name}')
            count += 1
            total += path.stat().st_size
            continue
        if name in DOC_SCREENSHOTS:
            if digest(path) != DOC_SCREENSHOTS[name]:
                raise ValueError(f'Documentation screenshot differs from the reviewed image: {name}')
            count += 1
            total += path.stat().st_size
            continue
        if name in art or name in brand:
            count+=1
            total+=path.stat().st_size
            continue
        if name in analysis:
            if path.stat().st_size > 5*1024*1024 or SECRET.search(analysis[name]):
                raise ValueError(f'Invalid PS2 analysis metadata: {name}')
            count+=1
            total+=path.stat().st_size
            continue
        if (not path.is_file() or path.stat().st_size > 5 * 1024 * 1024 or
                (path.suffix.lower() not in TEXT and name not in wsl_driver_sources and
                 name != "launcher/sdoj_compat/v1.51.4.patch" and path.name not in
                 {'.gitignore', '.gitattributes', '.gitmodules', '.editorconfig',
                  '.clang-format', '.clang-tidy', 'LICENSE', 'COPYING', 'NOTICE', 'AUTHORS', 'makefile'})):
            raise ValueError(f'Unexpected source file: {name}')
        data = path.read_bytes()
        if data.startswith((b'MZ', b'XEX2', b'\x7fELF', b'CON ', b'LIVE', b'PIRS')) or SECRET.search(data):
            raise ValueError(f'Binary, game container or credential in source: {name}')
        data.decode('utf-8-sig')
        count += 1
        total += len(data)
    return dict(files=count, bytes=total, submodules=len(actual_links), artworkFiles=len(art),
                brandingFiles=len(brand), gameDataIncluded=False)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['audit'])
    parser.parse_args()
    print(json.dumps(audit_source(), indent=2))
