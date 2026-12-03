"""Finds the game recipes: recipes/<console>/<game>/recipe.json.

  python tools/recipes.py          lists every recipe (game, console, core, folder)
  python tools/recipes.py --help   shows this text

A recipe is one game's folder: its recipe.json (names, console, core, releases) and the
per-game files next to it (game_addrs.txt, sdk_names.txt, hooks.json, ...). The folder name
is the game's short name (e.g. blackknight). It is used for RECOMP_GAME / RECOMP_GAMES,
generated/<game>/ and the C++ namespaces, so it must be unique across all consoles.
One recipe covers every release (region) of its game; the releases' disc IDs are listed in
recipe.json.

This module has no side effects on import (unlike game_config.py, which needs RECOMP_GAME),
so any script can use it to list the games.
"""
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RECIPES_DIR = os.path.join(ROOT, 'recipes')
# where a build's own files go: out/<ID>/ (each release's work: staging, analysis, modules)
# and generated/<game>/ (the C++). The checkout (or a program folder's build kit) itself, or
# a hub game's own build folder, games/<game>/build/ (RECOMP_WORK, set by
# tools/build_game_code.py --work), so each game's build files stay in its folder.
WORK = os.environ.get('RECOMP_WORK') or ROOT

# cores this checkout can build; recipes naming another core are reported, not built
SUPPORTED_CORES = ('core_gc_wii',)
# cores with a build of their own (their own CMake project and toolchain)
OTHER_CORES = {'core_x360': 'cores/x360', 'core_xbox': 'cores/xbox'}


def recipe_dirs():
    """{game: folder} for every recipes/<console>/<game>/ with a recipe.json.

    Exits with an error when two consoles have a game with the same folder name.
    """
    found = {}
    if not os.path.isdir(RECIPES_DIR):
        return found
    for console in sorted(os.listdir(RECIPES_DIR)):
        cdir = os.path.join(RECIPES_DIR, console)
        if not os.path.isdir(cdir):
            continue
        for game in sorted(os.listdir(cdir)):
            gdir = os.path.join(cdir, game)
            if not os.path.exists(os.path.join(gdir, 'recipe.json')):
                continue
            if game in found:
                sys.exit(f'two recipes are named {game}: {os.path.relpath(found[game], ROOT)} and '
                         f'{os.path.relpath(gdir, ROOT)} (game folder names must be unique)')
            found[game] = gdir
    return found


def all_games():
    """Every game with a recipe of a core this checkout's tools build (GameCube/Wii), sorted
    by name: the same list CMake builds into the exe. Recipes of other cores (Xbox 360:
    cores/x360) have their own build and are left out."""
    out = []
    for game, d in sorted(recipe_dirs().items()):
        with open(os.path.join(d, 'recipe.json'), encoding='utf-8') as fp:
            if json.load(fp).get('core') in SUPPORTED_CORES:
                out.append(game)
    return out


def recipe_dir(game):
    """Folder of one game's recipe, or None if there is none."""
    return recipe_dirs().get(game)


def load_recipe(game):
    """The parsed recipe.json of a game (exits if the game has no recipe)."""
    d = recipe_dir(game)
    if d is None:
        sys.exit(f'no recipe for {game} (games: {", ".join(all_games())})')
    with open(os.path.join(d, 'recipe.json'), encoding='utf-8') as fp:
        return json.load(fp)


if __name__ == '__main__':
    if '-h' in sys.argv or '--help' in sys.argv:
        print(__doc__)
        sys.exit(0)
    for game, d in recipe_dirs().items():
        r = load_recipe(game)
        core = r.get('core', '?')
        note = ('' if core in SUPPORTED_CORES else f'  (built by {OTHER_CORES[core]})' if core in OTHER_CORES
                else '  (core not supported by this checkout)')
        print(f'{game:14} {r.get("console", "?"):6} {core:12} {os.path.relpath(d, ROOT)}{note}')
