"""Player-facing data folders and external setup guides shared by both packages."""
import json
from pathlib import Path
import sys


def player_guides(games, name='README.txt'):
    guides = {}
    for game in games:
        folder = f'game-data/{game}'
        source = f'config/game-data/{game}.txt'
        current = f'config/game-data/current/{game}.txt'
        root = Path(__file__).resolve().parents[2]
        guides[f'{folder}/{name}'] = current if (root / current).is_file() else source
        if game in ('ketsui', 'daioujou'):
            guides[f'{folder}/x-arrange/{name}'] = f'config/game-data/current/{game}-x-arrange.txt'
        project = {'sdoj': 'SDOJ-Recomp', 'donpachi': 'DonPachi-Recomp',
                   'dodonpachi': 'DoDonPachi-Recomp', 'esprade-arcade': 'ESPRaDe-Recomp'}.get(game)
        if project:
            setup = f'external/{project}/EVAC-Setup.txt'
            guides[setup] = setup
    return guides


if __name__ == '__main__':
    print(json.dumps(player_guides(sys.argv[1:])))
