"""The game this checkout builds, and where its per-game files are.

  RECOMP_GAME=<game> python tools/game_config.py    prints the game, its folder and releases

The game is picked by the RECOMP_GAME environment variable; there is no default. The exe
itself contains every game under games/ and picks one at run time from the installed disc.
A game's files live in games/<name>/:
  game.json         names, releases, disc symbol file (read here and by CMake)
  game_addrs.txt    the game addresses (tools/game_addrs.py writes game_addrs.inc next to it)
  sdk_names.txt     SDK function names recorded from Dolphin's signature database
  hooks.json        recompiler probes and instruction patches (tools/recomp.py)
  files_<id>.inc    installed-file manifests (tools/gen_file_manifest.py)
"""
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAMES_DIR = os.path.join(ROOT, 'games')


def all_games():
    """Every game folder under games/ that has a game.json, sorted by name."""
    return sorted(d for d in os.listdir(GAMES_DIR) if os.path.exists(os.path.join(GAMES_DIR, d, 'game.json')))


# There is no default game: the scripts that work on one game need RECOMP_GAME.
# (tools/build_generated.py without it runs itself once per game.)
if __name__ == '__main__' and len(sys.argv) > 1 and sys.argv[1] in ('-h', '--help'):
    print(__doc__)
    sys.exit(0)
GAME = os.environ.get('RECOMP_GAME', '')
if not GAME:
    sys.exit('set RECOMP_GAME to the game to work on (a folder under games/): ' + ', '.join(all_games()))
GAME_DIR = os.path.join(GAMES_DIR, GAME)

_json_path = os.path.join(GAME_DIR, 'game.json')
if not os.path.exists(_json_path):
    sys.exit(f'RECOMP_GAME={GAME}: {os.path.relpath(_json_path, ROOT)} does not exist (games: {", ".join(all_games())})')
with open(_json_path, encoding='utf-8') as fp:
    CONFIG = json.load(fp)


def game_file(*name):
    """Path of a file in the selected game's folder."""
    return os.path.join(GAME_DIR, *name)


def load_hooks():
    """(probes, patches) for tools/recomp.py from hooks.json; empty if the game has none.

    probes:  {game address name: (slot, register)}
    patches: {game address name: C++ statement}
    """
    path = game_file('hooks.json')
    if not os.path.exists(path):
        return {}, {}
    with open(path, encoding='utf-8') as fp:
        data = json.load(fp)
    probes = {name: tuple(v) for name, v in data.get('probes', {}).items()}
    return probes, data.get('patches', {})


if __name__ == '__main__':
    print(f'game: {GAME} ({CONFIG["title"]})')
    print(f'folder: {os.path.relpath(GAME_DIR, ROOT)}')
    for r in CONFIG['releases']:
        print(f'  {r["game_id"]}  {r["name"]}')
