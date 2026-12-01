"""Prepares the code modules a game links itself (OSLink, .rel files) for static recompilation.

  RECOMP_GAME=<game> python tools/rel_dump.py GAMEID      (tools/build_generated.py runs it
                                                          when out/<id>/mem1_dump.bin exists)
  python tools/rel_dump.py --help

Some games keep most of their code in .rel modules that they load and link at run time
(Zero Gravity: _MAIN.REL inside a CRI .cvm archive), so the code is not in main.dol and
would otherwise run in the interpreter. Like tools/rso.py does for Black Knight's HOME menu
module, this works from a memory dump taken after the game linked its modules, where the
code is already relocated to its final addresses:

  1. run the game once with BKR_DUMPMEM1=1: on the first call into code that isn't
     recompiled, the runtime writes MEM1 (24 MiB) to mem1_dump.bin next to the exe;
  2. copy it to out/<game ID>/mem1_dump.bin and run tools/build_generated.py.

The SDK keeps every linked module in a list starting at 0x800030C8 (first) / 0x800030CC
(last); each entry is the module's own header (OSModuleInfo: id, next, prev, numSections,
sectionInfo, ...), whose section table OSLink has turned into absolute addresses (bit 0 =
executable). This walks that list, takes the executable sections of the module (they must
be contiguous; one code range is supported), runs the normal function analysis over them
and writes, to out/<id>/, the same files tools/rso.py writes (tools/recomp.py reads them):

  rso_image.bin       the linked code
  rso_info.json       {"text": addr, "size": n, "hash": fnv1a64, "data": [[addr, size], ...]}
  rso_functions.json  function list (same format as functions.json)

At run time the recompiled module is only used after the code in memory hashes the same
(runtime/cpu/cpu.cpp); otherwise it keeps running in the interpreter. So a game that links
the module at another address (different load order, other memory use) stays correct.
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
from regions import by_id                                         # noqa: E402
from rso import Image, fnv1a64                                    # noqa: E402

MEM1 = 0x80000000          # the dump starts at this address
MODULE_LIST = 0x800030C8   # __OSModuleInfoList: first, last


def modules(mem):
    """[(id, header address, [(addr, size, executable)])] for every linked module."""
    def r32(a):
        return struct.unpack_from('>I', mem, a - MEM1)[0]

    out = []
    m, seen = r32(MODULE_LIST), set()
    while m and m not in seen and MEM1 <= m < MEM1 + len(mem):
        seen.add(m)
        mod_id, nxt, _prev, nsec, secinfo = struct.unpack_from('>5I', mem, m - MEM1)
        secs = []
        for i in range(nsec):
            off, size = struct.unpack_from('>II', mem, secinfo - MEM1 + 8 * i)
            if off & ~1 and size:
                secs.append((off & ~1, size, bool(off & 1)))
        out.append((mod_id, m, secs))
        m = nxt
    return out


def main():
    region = by_id(sys.argv[1])
    mem = open(region.out('mem1_dump.bin'), 'rb').read()
    mods = modules(mem)
    if not mods:
        sys.exit('no linked module in the dump (was it taken after the game linked one?)')
    for mod_id, hdr, secs in mods:
        print(f'module {mod_id} at {hdr:08x}: ' + ', '.join(f'{a:08x}+{s:x}{"x" if x else ""}' for a, s, x in secs))
    if len(mods) > 1:
        print('note: only the first module is recompiled (the runtime has one module slot)')
    mod_id, hdr, secs = mods[0]
    code = sorted((a, s) for a, s, x in secs if x)
    if not code:
        sys.exit(f'module {mod_id} has no executable section')
    begin, end = code[0][0], code[-1][0] + code[-1][1]
    gaps = sum(b - (a + s) for (a, s), (b, _) in zip(code, code[1:]))
    if gaps > 0x100:
        sys.exit(f'module {mod_id}: executable sections are not contiguous ({gaps:#x} bytes apart)')
    img = mem[begin - MEM1:end - MEM1]
    text = Section('text', 1, 0, begin, img)
    data = [Section('data', i, 0, a, mem[a - MEM1:a - MEM1 + s])
            for i, (a, s, x) in enumerate(secs, start=2) if not x and a - MEM1 + s <= len(mem)]
    print(f'module {mod_id}: code {begin:08x}-{end:08x} ({len(img):,} bytes)')

    view = Image(text, data)
    an = Analyzer(view, [a for a, _ in code])
    funcs = an.run()
    jt = {t for f in funcs for ts in f.jumptables.values() for t in ts}
    an.starts |= data_code_pointers(an, jt) - an.starts
    while True:
        funcs = an.run()
        extra = cross_targets(an, funcs) - an.starts
        if not extra:
            break
        an.starts |= extra
    funcs = [f for f in funcs if begin <= f.start < end]
    print(f'{len(funcs)} functions')
    open(region.out('rso_image.bin'), 'wb').write(img)
    json.dump([f.to_json() for f in funcs], open(region.out('rso_functions.json'), 'w'))
    json.dump({'text': begin, 'size': len(img), 'hash': fnv1a64(img),
               'data': [[s.addr, s.size] for s in data], 'module': mod_id, 'source': 'mem1_dump.bin'},
              open(region.out('rso_info.json'), 'w'))


if __name__ == '__main__':
    main()
