"""Resolve build data through the native INI reader, including an Internal pack."""
import argparse
import configparser
import json
from pathlib import Path
import subprocess
import sys

from project import ROOT, config_path


def build_data(game, explicit=None, root=ROOT):
    root = Path(root).resolve()
    if game not in ('espgaluda2', 'futari', 'ketsui', 'sdoj', 'guwange'):
        raise ValueError('Unsupported game build selection')
    if explicit:
        path = Path(explicit).resolve(strict=True)
        if not path.is_dir():
            raise ValueError('Game data must be a directory')
        return path
    # The Internal package keeps one config and one copy of each game's data.
    parent = root.parent
    if root.name.lower() == 'source' and (parent / 'release.json').is_file() and config_path(parent).is_file():
        collection = parent
        inspector = parent / 'runtime/launcher/cave_inspect.exe'
    elif config_path(root).is_file():
        collection = root
        inspector = root / 'out/common/bin/cave_inspect.exe'
        if not inspector.is_file():
            raise FileNotFoundError('Build the native data reader with cmake --build --preset windows --target launcher')
    else:
        return root / 'game-data' / game
    command = [str(inspector), '--root', str(collection), '--game', game, '--full']
    report = json.loads(subprocess.check_output(command))['games'][0]
    if report['dataState'] != 'verified' or report['problems']:
        raise ValueError('Configured game data is incomplete or unsupported: ' + game)
    return Path(report['dataDirectory']).resolve(strict=True)


def missing_build_input(game, data, update=None):
    """Probe for build inputs. The generator still verifies every selected file."""
    if game in ('daioujou-ps2', 'espgaluda', 'ibara', 'rtype-final'):
        candidates = data.iterdir() if data.is_dir() else [data]
        return '' if any(p.suffix.lower() == '.iso' and p.is_file() for p in candidates) else 'disc ISO'
    if not (data / 'default.xex').is_file():
        return 'default.xex'
    metadata = json.loads((ROOT / 'games' / game / 'data.json').read_bytes())
    for item in metadata['files']:
        if not (data / item['path']).is_file():
            return item['path']
    tu = metadata.get('titleUpdate')
    if tu and not (update or data / tu['container']['path']).is_file():
        if update or not all((data / p['path']).is_file() for p in tu['patches']):
            return 'SDOJ disc TU 1.01'
    return ''


def configured_directory(game):
    root = ROOT
    if root.name.lower() == 'source' and (root.parent / 'release.json').is_file() and config_path(root.parent).is_file():
        root = root.parent
    ini = configparser.ConfigParser(interpolation=None, strict=False)
    ini.read(config_path(root), encoding='utf-8-sig')
    return root / ini.get('game.' + game, 'data_dir', fallback='game-data/' + game)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', required=True)
    parser.add_argument('--data-dir', type=Path)
    parser.add_argument('--probe', action='store_true')
    parser.add_argument('--title-update', type=Path)
    args = parser.parse_args()
    sys.stdout.reconfigure(encoding='utf-8')
    if args.probe:
        print(missing_build_input(args.game, args.data_dir or configured_directory(args.game), args.title_update))
    else:
        print(build_data(args.game, args.data_dir))
