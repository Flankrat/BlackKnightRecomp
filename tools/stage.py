"""Stages each release's main.dol for recompiling: out/<id>/staging/main.dol.

  RECOMP_GAME=<game> python tools/stage.py [--gecko <game ID>=<file> ...]
      stages every installed release of the game and prints what the patches did
  python tools/stage.py --help

The installed game data (game/<id>/, written by recomparch_install) is the read-only base:
nothing here changes it, and the runtime keeps reading the game's files from it. The
recompiler reads the staged copy instead (tools/regions.py Region.dol()), which is the base
main.dol with the enabled patches applied. tools/build_generated.py runs this first.

Code mods (--mod <folder>, repeatable, in load order; tools/code_mods.py says what counts)
come first: a mod's replacement main.dol (the first one in load order), then the mods' BPS/
IPS patches (a BPS patch that isn't for this release's main.dol is skipped). Their C++
hooks are listed for tools/recomp.py. The program applies the staged main.dol's changes when
it loads main.dol (tools/recomp.py writes them into the generated code).

Gecko codes, in this order (see tools/gecko.py for what happens to each code):
  1. the release's Gecko code files from recipe.json, "gecko": {"<game ID>": [file, ...]}
     (paths relative to the recipe folder)
  2. --gecko <game ID>=<file> arguments (any path; repeatable)
  3. the code mods' Gecko files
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
import code_mods                               # noqa: E402
import gecko                                   # noqa: E402
import patches                                 # noqa: E402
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


def mod_args(argv):
    """The code mods given with --mod <folder> (repeatable), in load order."""
    mods = []
    for i, a in enumerate(argv):
        if a == '--mod' and i + 1 < len(argv):
            if not os.path.isdir(argv[i + 1]):
                sys.exit(f'--mod {argv[i + 1]}: not a folder')
            mods.append(code_mods.CodeMod(argv[i + 1]))
    return mods


def apply_mods(region, mods, base):
    """main.dol with the mods' replacement and patches applied, in load order, and a report
    per mod: {name, fingerprint, applied: [...], skipped: [...]}."""
    dol, reports = base, []
    replaced_by = None
    for m in mods:
        rep = {'name': m.name, 'fingerprint': m.fingerprint(), 'for_release': m.for_release(region.game_id),
               'applied': [], 'skipped': []}
        reports.append(rep)
        if not m.for_release(region.game_id):
            rep['skipped'].append(f'made for {", ".join(m.releases)}, not {region.game_id}')
            continue
        if m.dol:
            if replaced_by:
                rep['skipped'].append(f'its main.dol: {replaced_by} comes first in the load order and replaces it too')
            else:
                with open(m.dol, 'rb') as fp:
                    dol = fp.read()
                replaced_by = m.name
                rep['applied'].append('replaces main.dol')
        for p in m.patches:
            name = os.path.relpath(p, m.dir).replace(os.sep, '/')
            with open(p, 'rb') as fp:
                data = fp.read()
            try:
                dol = patches.apply(p, data, dol)
                rep['applied'].append(f'patch {name}')
            except patches.PatchError as e:
                # a mod may bring one patch per release: the others don't fit this main.dol
                rep['skipped'].append(f'patch {name}: {e}')
        for p, why in m.unsupported:
            rep['skipped'].append(f'{os.path.relpath(p, m.dir)}: {why}')
    return dol, reports


def stage(region, argv):
    """Writes out/<id>/staging/main.dol (+ staged.json) for one release; returns staged.json's content."""
    base_path = region.base_dol()
    with open(base_path, 'rb') as fp:
        base = fp.read()
    mods = mod_args(argv)
    modded, mod_reports = apply_mods(region, mods, base)
    files = gecko_files(region, argv)
    for m in mods:
        if m.for_release(region.game_id):
            files += m.gecko_for(region.game_id)
    codes = [c for f in files for c in gecko.load(f)]
    res = gecko.classify(codes, Dol(modded)) if codes else gecko.Result()
    staged = gecko.apply(modded, Dol(modded), res.baked) if res.baked else modded

    os.makedirs(region.out('staging'), exist_ok=True)
    _write_if_changed(region.out('staging', 'main.dol'), staged)
    info = {
        'base': os.path.relpath(base_path, region.out('staging')).replace(os.sep, '/'),
        'base_sha1': gecko.sha1(base),
        'staged_sha1': gecko.sha1(staged),
        'gecko_files': files,
        **res.to_json(),
        # code mods: what each did here, and their C++ hooks (tools/recomp.py compiles them in)
        'mods': mod_reports,
        'hooks': [{'mod': m.name, 'file': p} for m in mods if m.for_release(region.game_id) for p in m.hooks],
    }
    _write_if_changed(region.out('staging', 'staged.json'), json.dumps(info, indent=1).encode() + b'\n')
    return info


def report(region, info):
    """Prints one line per release, plus a warning per code that wasn't baked."""
    n = len(info['baked'])
    patched = 'unchanged copy of the install' if info['staged_sha1'] == info['base_sha1'] else f'{n} baked writes'
    print(f'{region.game_id}: staged main.dol ({patched})')
    for m in info.get('mods', []):
        print(f'  mod {m["name"]}: ' + ('; '.join(m['applied']) or 'no main.dol changes'))
        for s in m['skipped']:
            print(f'    skipped: {s}')
    for hk in info.get('hooks', []):
        print(f'  mod {hk["mod"]}: C++ hooks {os.path.basename(hk["file"])}')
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
