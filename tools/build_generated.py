"""Regenerate the recompiled C++ sources of every game and release whose inputs are here.

  python tools/build_generated.py [--reanalyze] [--dsy PATH] [--require-all]
      every game under games/ with installed data (one run per game)
  RECOMP_GAME=<game> python tools/build_generated.py [...]
      that game only

Per game, the code goes to generated/<game>/. CMake joins the games a build contains
(RECOMP_GAMES: all of them into one exe, or one for its standalone program): it reads each
game's generated/<game>/sources.cmake and writes the list of their release tables and the
union of their address names itself.

The releases and where their inputs go are listed in games/<game>/game.json (RECOMP_GAME,
tools/game_config.py; tools/regions.py) (game/<id>/ or
game/extracted/DATA, out/<id>/mem2_dump.bin). For each one: function analysis (cached in
out/<id>/functions.json), the HOME menu module (tools/rso.py, when there is a MEM2 dump),
the override scan of runtime/ (PPC_OVERRIDE), then code generation of all of them in one
run into generated/ (tools/recomp.py: the functions the releases share are generated once;
files are only rewritten when their content changes). With every release here it also
refreshes games/<game>/game_addrs.inc (tools/game_addrs.py). The exe contains the code of the
releases generated here; --require-all stops unless that is all of them (releases).

SDK function names only matter for tools/xref.py and reports; the generated code is
the same without them. They come from games/<game>/sdk_names.txt (recorded from a match
against Dolphin's signature database), or, to rematch, from a totaldb.dsy given with
--dsy or the BKR_TOTALDB environment variable; the other releases get the USA names of
the matching functions. Dolphin is not needed.
"""
import json
import os
import re
import subprocess
import sys

TOOLS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)
if os.environ.get('RECOMP_GAME'):
    # one game: the per-game modules need RECOMP_GAME to load
    from game_addrs import load_inc                  # noqa: E402
    from regions import REFERENCE, REGIONS           # noqa: E402
    from game_config import game_file                # noqa: E402


def run(*args):
    print('>', ' '.join(os.path.relpath(a, ROOT) if os.path.isabs(a) else a for a in args), flush=True)
    subprocess.check_call([sys.executable, *args], cwd=ROOT)


def scan_overrides():
    pat = re.compile(r'PPC_OVERRIDE\(\s*(\w+)\s*\)')
    found = set()
    for d, _, files in os.walk(os.path.join(ROOT, 'runtime')):
        for f in files:
            if f.endswith(('.cpp', '.h')) and f != 'game_addrs.h':
                txt = open(os.path.join(d, f), encoding='utf-8', errors='ignore').read()
                found.update(pat.findall(txt))
    return sorted(found)


def find_dsy():
    if '--dsy' in sys.argv:
        return sys.argv[sys.argv.index('--dsy') + 1]
    dsy = os.environ.get('BKR_TOTALDB')
    return dsy if dsy and os.path.exists(dsy) else None


def translate_names(region):
    """SDK names for another release: the reference release's names of the same functions."""
    import region_map
    ref = {f['start']: f.get('sig') for f in json.load(open(REFERENCE.out('functions.json')))}
    m = region_map.load(region)
    names = {m.func_pairs[a]: n for a, n in ref.items() if n and a in m.func_pairs}
    path = region.out('functions.json')
    funcs = json.load(open(path))
    for f in funcs:
        if f['start'] in names:
            f['sig'] = names[f['start']]
    json.dump(funcs, open(path, 'w'))
    print(f'{region.game_id}: {len(names)} SDK names from {REFERENCE.game_id}')


def all_games():
    """Every folder under games/ with a game.json (the same list CMake builds into the exe)."""
    games = os.path.join(ROOT, 'games')
    return sorted(d for d in os.listdir(games) if os.path.exists(os.path.join(games, d, 'game.json')))


def all_addr_names():
    """Every name in every game's game_addrs.txt (the runtime's GA enum is their union)."""
    names = []
    for g in all_games():
        for ln in open(os.path.join(ROOT, 'games', g, 'game_addrs.txt'), encoding='utf-8'):
            ln = ln.split('#', 1)[0].split()
            if ln:
                names.append(ln[0])
    return names


def main():
    present = [r for r in REGIONS if r.data_dir()]
    missing = [r for r in REGIONS if r not in present]
    for r in missing:
        print(f'{r.game_id} ({r.name}): no game data in game/{r.game_id} or game/extracted/DATA, skipped')
    if not present:
        sys.exit(f'{os.environ["RECOMP_GAME"]}: no game data: install a disc first (see README)')
    if missing and '--require-all' in sys.argv:
        sys.exit('--require-all: ' + ', '.join(r.game_id for r in missing) + ' missing')

    reanalyze = '--reanalyze' in sys.argv
    analyzed = []
    for r in present:
        os.makedirs(r.out(), exist_ok=True)
        if reanalyze or not os.path.exists(r.out('functions.json')):
            # the disc's symbol table names functions; '-' when the game has none
            sel = r.sel() if r.sel() and os.path.exists(r.sel()) else '-'
            run(os.path.join(TOOLS, 'analyze.py'), r.dol(), sel, r.out('functions.json'))
            analyzed.append(r)
        dump = r.out('mem2_dump.bin')
        info = r.out('rso_info.json')
        if os.path.exists(dump) and (not os.path.exists(info) or os.path.getmtime(info) < os.path.getmtime(dump)):
            run(os.path.join(TOOLS, 'rso.py'), r.game_id)
    if REFERENCE in analyzed:
        # SDK names: rematch with a given totaldb.dsy, else the recorded names
        run(os.path.join(TOOLS, 'sigdb.py'), REFERENCE.dol(), REFERENCE.out('functions.json'),
            find_dsy() or game_file('sdk_names.txt'))
    if REFERENCE in present:
        for r in present:
            if r is not REFERENCE and (r in analyzed or REFERENCE in analyzed):
                translate_names(r)
    if not missing:
        run(os.path.join(TOOLS, 'game_addrs.py'))

    # the runtime overrides functions of every game; this game's code only forwards the ones
    # it has (Zero Gravity has no Wii Remote sword code, Black Knight no GameCube pad)
    ovr_all = scan_overrides()
    names_everywhere = set(all_addr_names())
    unknown = [n for n in ovr_all if n not in names_everywhere]
    if unknown:
        sys.exit('PPC_OVERRIDE of names that no games/<game>/game_addrs.txt lists: ' + ', '.join(unknown))
    known = {name for name, kind, _ in load_inc() if kind == 'func'}
    ovr = [n for n in ovr_all if n in known]
    print(f'{len(ovr)} runtime overrides')
    for r in present:
        with open(r.out('overrides.txt'), 'w') as fp:
            fp.write('\n'.join(ovr))
    # all releases in one run: the code of the functions they share is generated once
    run(os.path.join(TOOLS, 'recomp.py'), *(r.game_id for r in present))
    print('releases in this build: ' + ', '.join(f'{r.game_id} ({r.name})' for r in present))


if __name__ == '__main__':
    if '-h' in sys.argv or '--help' in sys.argv:
        print(__doc__)
    elif os.environ.get('RECOMP_GAME'):
        main()
    else:
        # every game with installed data: one run each
        for g in all_games():
            print(f'=== {g}', flush=True)
            r = subprocess.call([sys.executable, __file__, *sys.argv[1:]], cwd=ROOT,
                                env={**os.environ, 'RECOMP_GAME': g})
            if r and '--require-all' in sys.argv:
                sys.exit(r)
