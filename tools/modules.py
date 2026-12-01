"""Recompiles the code module a release links at run time, from the recipe (no memory dump).

  RECOMP_GAME=<game> python tools/modules.py GAMEID     (tools/build_generated.py runs it)
  python tools/modules.py --help

Some games keep code in a module they load and link at run time (Zero Gravity: _MAIN.REL in
Image2.cvm). A release's recipe entry names it and records where the game puts it:

  "module": { "file": "files/Image2.cvm:_MAIN.REL",     path in the install ("x.cvm:name" for
                                                        a file inside a CRI archive)
              "base": "808A4C00", "bss": "80C0D380",    where the game loads it / its .bss
              "code_hash": "bfa520b79f719296" }         FNV-1a 64 of the linked code

"compression": "lz10" says the file is stored compressed (Nintendo LZ77, tools/lz.py; Super
Paper Mario's files/rel/rel.bin). A .rel module is linked against main.dol by module number (tools/rel_link.py). An .rso
module (Black Knight's HOME menu, files/hbm_part.rso) is linked by symbol name against the
disc's symbol table (recipe symbol_file, the static .sel module) and also needs "stubs":
where the game puts its jump stubs to main.dol (tools/rso_link.py).

This links it the way the game does, checks the hash (a mismatch stops
the build: the result would not be what the game runs), runs the function analysis and
writes out/<id>/rso_image.bin, rso_functions.json, rso_info.json for tools/recomp.py. The
runtime uses the recompiled module only once the code in memory has that hash
(runtime/cpu/cpu.cpp), so the build never depends on guessing right.

base/bss/code_hash come from one memory dump per release, taken by whoever adds the game:
BKR_DUMPMEM1=1, then tools/rel_dump.py prints them (docs/adding-a-game.md).
"""
import json
import os
import struct
import sys

if __name__ == '__main__' and ('-h' in sys.argv or '--help' in sys.argv):
    print(__doc__)
    sys.exit(0)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dol import Section                                          # noqa: E402
from analyze import Analyzer, cross_targets, data_code_pointers   # noqa: E402
from rso import Image, fnv1a64                                    # noqa: E402
import rel_link                                                   # noqa: E402
import rso_link                                                   # noqa: E402
import cvm                                                        # noqa: E402
import lz                                                         # noqa: E402


def write_module(region, begin, img, data, extra):
    """Analyses the linked code img at begin (data: [(addr, bytes)]) and writes the rso_* files."""
    text = Section('text', 1, 0, begin, img)
    datas = [Section('data', i, 0, a, d) for i, (a, d) in enumerate(data, start=2)]
    an = Analyzer(Image(text, datas), [begin])
    funcs = an.run()
    jt = {t for f in funcs for ts in f.jumptables.values() for t in ts}
    an.starts |= data_code_pointers(an, jt) - an.starts
    while True:
        funcs = an.run()
        more = cross_targets(an, funcs) - an.starts
        if not more:
            break
        an.starts |= more
    end = begin + len(img)
    funcs = [f for f in funcs if begin <= f.start < end]
    print(f'{len(funcs)} functions')
    with open(region.out('rso_image.bin'), 'wb') as fp:
        fp.write(img)
    with open(region.out('rso_functions.json'), 'w') as fp:
        json.dump([f.to_json() for f in funcs], fp)
    info = {'text': begin, 'size': len(img), 'hash': fnv1a64(img), 'data': [[a, len(d)] for a, d in data]}
    info.update(extra)
    with open(region.out('rso_info.json'), 'w') as fp:
        json.dump(info, fp)


def read_module(region, spec):
    """The module file's bytes: a path in the install, or "archive.cvm:name"; unpacked if
    the entry says it is compressed."""
    path, _, inner = spec['file'].partition(':')
    full = os.path.join(region.data_dir(), *path.split('/'))
    data = cvm.read(full, inner) if inner else open(full, 'rb').read()
    return lz.decompress(data) if spec.get('compression') == 'lz10' else data


def _rel_header_matches(head, mod_id, code_size):
    """Whether the first bytes of a (unpacked) file are a .rel header of module `mod_id`
    whose executable sections add up to code_size: a cheap check before linking it."""
    if len(head) < 0x40:
        return False
    mid, _, _, nsec, secoff = struct.unpack_from('>5I', head, 0)
    if mid != mod_id or not 0 < nsec < 64 or secoff + 8 * nsec > len(head):
        return False
    code = [struct.unpack_from('>II', head, secoff + 8 * i) for i in range(nsec)]
    return sum(size for off, size in code if off & 1) == code_size


def find_module_file(region, base, bss, code_hash, stubs=None, mod_id=None, code_size=None):
    """The install's file that, linked at base/bss (and stubs, for .rso), gives code_hash
    (mod_id/code_size, when given, skip .rel files whose header can't be it):
    (its "file" value for the recipe, "lz10" if it is stored compressed or None), or
    (None, None). Looks at every .rel/.rso/.bin file (unpacked first when it is LZ10
    compressed) and every .rel/.rso inside a .cvm archive."""
    root = region.data_dir()
    for folder, _, names in os.walk(root):
        for name in names:
            path = os.path.join(folder, name)
            rel_path = os.path.relpath(path, root).replace(os.sep, '/')
            low = name.lower()
            candidates = []
            if low.endswith(('.rel', '.rso', '.bin')):
                candidates.append((rel_path, lambda p=path: open(p, 'rb').read()))
            elif low.endswith('.cvm'):
                try:
                    inner = [n for n in cvm.files(path) if n.lower().endswith(('.rel', '.rso'))]
                except ValueError:
                    continue
                candidates += [(f'{rel_path}:{n}', lambda p=path, n=n: cvm.read(p, n)) for n in inner]
            for spec_file, load in candidates:
                try:
                    data = load()
                    packed = lz.is_lz10(data)   # stored compressed (Nintendo LZ77)
                    # a .rel: look at its header first (unpacking only that much)
                    if mod_id is not None and not spec_file.lower().endswith('.rso'):
                        head = lz.decompress(data, 0x400) if packed else data[:0x400]
                        if not _rel_header_matches(head, mod_id, code_size):
                            continue
                    compression = None
                    if packed:
                        data, compression = lz.decompress(data), 'lz10'
                    if spec_file.lower().endswith('.rso'):
                        if stubs is None or not region.sel():
                            continue
                        exports = rso_link.sel_exports(open(region.sel(), 'rb').read(), open(region.base_dol(), 'rb').read())
                        linked = rso_link.link(data, base, bss, exports, stubs)
                    else:
                        linked = rel_link.link(data, base, bss)
                    if f'{fnv1a64(linked.code_range()[2]):016x}' == code_hash:
                        return spec_file, compression
                except (ValueError, struct.error, IndexError, KeyError, OverflowError):
                    continue   # not this one (another format or layout)
    return None, None


def save_entry(region, entry):
    """Writes the release's module entry to out/<id>/module.json (used like the recipe's,
    Region.module()) and says how to share it."""
    with open(region.out('module.json'), 'w', encoding='utf-8') as fp:
        json.dump(entry, fp, indent=2)
    print(f'{region.game_id}: saved the module entry to {region.out("module.json")}; builds use it from now on.')
    print(f'  Add it to the release in recipe.json (or send it to the project: addresses and a hash, no game data):')
    print(f'  "module": {json.dumps(entry)}')


def main():
    from regions import by_id
    region = by_id(sys.argv[1])
    spec = region.module()
    if not spec:
        sys.exit(f'{region.game_id}: the recipe lists no module')
    raw = read_module(region, spec)
    base, bss = int(spec['base'], 16), int(spec['bss'], 16)
    if spec['file'].lower().endswith('.rso'):
        # imports by name from the disc's symbol table (.sel) and main.dol's sections
        if not region.sel() or not os.path.exists(region.sel()):
            sys.exit(f'{region.game_id}: an .rso module needs the disc symbol table (recipe symbol_file)')
        exports = rso_link.sel_exports(open(region.sel(), 'rb').read(), open(region.base_dol(), 'rb').read())
        linked = rso_link.link(raw, base, bss, exports, int(spec['stubs'], 16))
    else:
        linked = rel_link.link(raw, base, bss)
    begin, end, img = linked.code_range()
    got = f'{fnv1a64(img):016x}'
    if got != spec['code_hash'].lower():
        sys.exit(f'{region.game_id}: {spec["file"]} linked at {spec["base"]} hashes {got}, the recipe says '
                 f'{spec["code_hash"]}: different file or load address (see docs/adding-a-game.md)')
    print(f'{region.game_id}: {spec["file"]} linked, code {begin:08x}-{end:08x} ({len(img):,} bytes), hash matches')
    data = [(a, bytes(d)) for _, a, s, x, d in linked.sections if s and not x and d is not None]
    write_module(region, begin, img, data, {'module': linked.id, 'source': 'recipe'})


if __name__ == '__main__':
    main()
