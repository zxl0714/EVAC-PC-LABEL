"""Check the player-facing layout of an extracted Windows or Linux package."""
import argparse
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GAMES = json.loads((ROOT / 'games/catalogue.json').read_text(encoding='utf-8'))['games']


def verify(root, *, platform, included, source_commit=None):
    titles = [game['id'] for game in GAMES] + ['donpachi', 'dodonpachi', 'esprade-arcade']
    guides = {f'game-data/{title}/README.txt' for title in titles}
    guides.update(f'game-data/{title}/x-arrange/README.txt' for title in ('ketsui', 'daioujou'))
    guides.update(f'external/{project}/EVAC-Setup.txt'
                  for project in ('SDOJ-Recomp', 'DonPachi-Recomp', 'DoDonPachi-Recomp', 'ESPRaDe-Recomp'))
    actual = {path.relative_to(root).as_posix()
              for folder in ('game-data', 'external') for path in (root / folder).rglob('*')
              if path.is_file() or path.is_symlink()}
    if actual != guides:
        raise ValueError(f'Placement guides: missing {sorted(guides - actual)}, unexpected {sorted(actual - guides)}')
    launcher = 'EVAC PC LABEL.exe' if platform == 'windows' else 'EVAC PC LABEL'
    for name in (launcher, 'README.txt', 'runtime/included-games.txt'):
        if not (root / name).is_file():
            raise ValueError(f'Missing package entry: {name}')
    if source_commit is not None:
        manifest = json.loads((root / 'release.json').read_text(encoding='utf-8'))
        if manifest.get('sourceCommit') != source_commit:
            raise ValueError(f'Package source differs from the checkout: expected {source_commit}')
    for name in ('config.ini', 'user-data', 'logs', 'prepared', 'cache'):
        if (root / name).exists():
            raise ValueError(f'Unexpected player data: {name}')
    actual_games = (root / 'runtime/included-games.txt').read_text(encoding='utf-8').splitlines()
    if sorted(actual_games) != sorted(included):
        raise ValueError(f'Expected {sorted(included)} in the package, got {actual_games}')

    for game in GAMES:
        executable = root / game['executable']
        if platform == 'linux':
            executable = executable.with_suffix('')
        if game['id'] in included:
            if not executable.is_file():
                raise ValueError(f'Missing game executable: {executable.relative_to(root)}')
        elif executable.exists() or executable.is_symlink():
            raise ValueError(f'Unexpected game executable: {executable.relative_to(root)}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--platform', choices=('windows', 'linux'), required=True)
    parser.add_argument('--source-commit', help='Expected Git revision of the package')
    parser.add_argument('--full', action='store_true',
                        help='Expect every built-in game in this release candidate (CI expects the five PS4 titles).')
    args = parser.parse_args()
    included = [game['id'] for game in GAMES if args.full or game['backend'] == 'ps4']
    verify(args.root, platform=args.platform, included=included, source_commit=args.source_commit)
