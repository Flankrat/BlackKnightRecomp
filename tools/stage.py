"""Stages each release's main.dol for recompiling: out/<id>/staging/main.dol.

  RECOMP_GAME=<game> python tools/stage.py [--gecko <game ID>=<file> ...]
      stages every installed release of the game and prints what the patches did
  python tools/stage.py --help

The installed game data (game/<id>/, written by recomparch_install) is the read-only base:
nothing here changes it, and the runtime keeps reading the game's files from it. The
recompiler reads the staged copy instead (tools/regions.py Region.dol()), which is the base
main.dol with the enabled patches applied. tools/build_generated.py runs this first.

Patches, applied in this order (see tools/gecko.py for what happens to each code):
  1. the release's Gecko code files from recipe.json, "gecko": {"<game ID>": [file, ...]}
     (paths relative to the recipe folder)
  2. --gecko <game ID>=<file> arguments (any path; repeatable)
Only codes that write the game's code (.text) are baked in; inserted assembly (C2) is listed
in out/<id>/staging/staged.json ("inserted") for tools/recomp.py to recompile into the
function it hooks; the others are listed there too ("runtime", "unsupported") and printed
as warnings.

staged.json also records the SHA-1 of the base and the staged main.dol; build_generated.py
reanalyses a release when the staged main.dol changed since its functions.json was made.
Files are only rewritten when their content changes.
"""
import json
import os
import sys

if __name__ == '__main__' and ('-h' in sys.argv or '--help' in sys.argv):
    print(__doc__)                             # before game_config, which needs RECOMP_GAME
    sys.exit(0)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gecko                                   # noqa: E402
from dol import Dol                            # noqa: E402
from game_config import CONFIG, game_file      # noqa: E402
from regions import REGIONS                    # noqa: E402


def gecko_args(argv):
    """{game ID: [file, ...]} from --gecko ID=FILE arguments."""
    found = {}
    for i, a in enumerate(argv):
        if a == '--gecko' and i + 1 < len(argv):
            gid, sep, path = argv[i + 1].partition('=')
            if not sep or not path:
                sys.exit(f'--gecko {argv[i + 1]}: expected <game ID>=<file>')
            found.setdefault(gid.upper(), []).append(os.path.abspath(path))
    return found


def gecko_files(region, argv):
    """The release's Gecko code files: recipe.json first, then --gecko arguments."""
    files = [game_file(*f.split('/')) for f in CONFIG.get('gecko', {}).get(region.game_id, [])]
    files += gecko_args(argv).get(region.game_id, [])
    for f in files:
        if not os.path.exists(f):
            sys.exit(f'{region.game_id}: Gecko code file {f} does not exist')
    return files


def _write_if_changed(path, data):
    """Writes data (bytes) unless the file already holds exactly that."""
    if os.path.exists(path):
        with open(path, 'rb') as fp:
            if fp.read() == data:
                return
    with open(path, 'wb') as fp:
        fp.write(data)


def stage(region, argv):
    """Writes out/<id>/staging/main.dol (+ staged.json) for one release; returns staged.json's content."""
    base_path = region.base_dol()
    with open(base_path, 'rb') as fp:
        base = fp.read()
    files = gecko_files(region, argv)
    codes = [c for f in files for c in gecko.load(f)]
    res = gecko.classify(codes, Dol(base_path)) if codes else gecko.Result()
    staged = gecko.apply(base, Dol(base_path), res.baked) if res.baked else base

    os.makedirs(region.out('staging'), exist_ok=True)
    _write_if_changed(region.out('staging', 'main.dol'), staged)
    info = {
        'base': os.path.relpath(base_path, region.out('staging')).replace(os.sep, '/'),
        'base_sha1': gecko.sha1(base),
        'staged_sha1': gecko.sha1(staged),
        'gecko_files': files,
        **res.to_json(),
    }
    _write_if_changed(region.out('staging', 'staged.json'), json.dumps(info, indent=1).encode() + b'\n')
    return info


def report(region, info):
    """Prints one line per release, plus a warning per code that wasn't baked."""
    n = len(info['baked'])
    patched = 'unchanged copy of the install' if info['staged_sha1'] == info['base_sha1'] else f'{n} baked writes'
    print(f'{region.game_id}: staged main.dol ({patched})')
    for c in info.get('inserted', []):
        print(f'  inserted: {c["code"]}: assembly at {c["addr"]} ({len(c["words"])} words), '
              'recompiled into the function there')
        if c.get('guard'):
            print(f'    inside an if-block: it runs once the program reaches it with the if true, so put the '
                  f'same code file in gecko/{region.game_id}.ini next to the program (switch {c["guard"]})')
    for r in info['runtime']:
        print(f'  note: {r["code"]}: {r["lines"][0]}: {r["reason"]} - not baked in; it runs every frame '
              'when its code file is gecko/<game ID>.ini next to the program (runtime/gecko)')
    for u in info['unsupported']:
        print(f'  warning: {u["code"]}: {u["reason"]} (not applied)')


def main():
    present = [r for r in REGIONS if r.data_dir()]
    if not present:
        sys.exit('no installed release of this game (game/<game ID>/)')
    for r in present:
        report(r, stage(r, sys.argv[1:]))


if __name__ == '__main__':
    main()
