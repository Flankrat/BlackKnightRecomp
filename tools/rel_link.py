"""Links a GameCube/Wii .rel module at build time, the way the game's OSLink does at run time.

  python tools/rel_link.py <module.rel> <base hex> <bss hex> [<main.dol>] [--verify <dump.bin>]
  python tools/rel_link.py --help

Games load .rel modules into memory and link them with the SDK's OSLink: section offsets
become addresses, and every relocation in the module's import table is applied against the
module itself or against main.dol (module 0). Where the module lands (base: the address of
the loaded file, i.e. of its header; bss: the block OSLink is given for its .bss) depends on
the game's memory use, so it is recorded once per release in the recipe; everything else
comes from the .rel itself. The result is the same linked code the game has in memory, so
it can be recompiled without a memory dump (see tools/modules.py, which build_generated.py
runs).

As a script: links the module and prints its sections and the FNV-1a 64 hash of the linked
executable range (what the runtime checks, runtime/cpu/cpu.cpp). --verify compares the
result with a MEM1 dump taken after the game linked it (BKR_DUMPMEM1, tools/rel_dump.py).
"""
import struct
import sys

R_PPC_ADDR32, R_PPC_ADDR24, R_PPC_ADDR16, R_PPC_ADDR16_LO, R_PPC_ADDR16_HI, R_PPC_ADDR16_HA = 1, 2, 3, 4, 5, 6
R_PPC_ADDR14, R_PPC_ADDR14_BRTAKEN, R_PPC_ADDR14_BRNTAKEN = 7, 8, 9
R_PPC_REL24, R_PPC_REL14, R_PPC_REL14_BRTAKEN, R_PPC_REL14_BRNTAKEN = 10, 11, 12, 13
R_DOLPHIN_NOP, R_DOLPHIN_SECTION, R_DOLPHIN_END = 201, 202, 203


class LinkedModule:
    """A linked module: section addresses and their contents after relocation."""

    def __init__(self, module_id, sections):
        self.id = module_id
        self.sections = sections   # [(index, addr, size, executable, bytearray or None for bss)]

    def code_range(self):
        """(begin, end, bytes) of the executable sections, which must be contiguous."""
        code = [(a, s, d) for _, a, s, x, d in self.sections if x and s]
        code.sort()
        begin, end = code[0][0], code[-1][0] + code[-1][1]
        img = bytearray(end - begin)
        for a, s, d in code:
            img[a - begin:a - begin + s] = d
        return begin, end, bytes(img)


def link(rel, base, bss):
    """Links the .rel file `rel` (bytes) loaded at `base`, its .bss at `bss`."""
    (mod_id, _next, _prev, nsec, secoff, _name, _namesz, version, bss_size, _reloff, impoff,
     impsize) = struct.unpack_from('>12I', rel, 0)
    secs = []      # per section index: [addr, size, exec, data]
    addr = {}
    for i in range(nsec):
        off, size = struct.unpack_from('>II', rel, secoff + 8 * i)
        execu = bool(off & 1)
        off &= ~1
        if off:
            a = base + off
            data = bytearray(rel[off:off + size])
        elif size:   # the .bss: no file data, placed at `bss`
            a, data = bss, None
        else:
            a, data = 0, None
        secs.append([a, size, execu, data])
        addr[i] = a

    def write(sec, pos, value, width):
        a, size, _, data = secs[sec]
        if data is None or not 0 <= pos <= size - width:
            raise ValueError(f'relocation outside section {sec} at +{pos:#x}')
        struct.pack_into({4: '>I', 2: '>H'}[width], data, pos, value & (0xFFFFFFFF if width == 4 else 0xFFFF))

    def read32(sec, pos):
        return struct.unpack_from('>I', secs[sec][3], pos)[0]

    for k in range(impsize // 8):
        imp_id, rel_off = struct.unpack_from('>II', rel, impoff + 8 * k)
        if imp_id not in (0, mod_id):
            raise ValueError(f'module imports from module {imp_id}: linking against other modules is not supported')
        sec, pos = 0, 0
        p = rel_off
        while True:
            off, typ, rsec, addend = struct.unpack_from('>HBBI', rel, p)
            p += 8
            pos += off
            if typ == R_DOLPHIN_END:
                break
            if typ == R_DOLPHIN_SECTION:
                sec, pos = rsec, 0
                continue
            if typ == R_DOLPHIN_NOP:
                continue
            # target: an absolute address in main.dol, or a section of the module itself
            S = addend if imp_id == 0 else (addr[rsec] + addend) & 0xFFFFFFFF
            P = secs[sec][0] + pos
            if typ == R_PPC_ADDR32:
                write(sec, pos, S, 4)
            elif typ == R_PPC_ADDR24:
                write(sec, pos, (read32(sec, pos) & ~0x03FFFFFC) | (S & 0x03FFFFFC), 4)
            elif typ == R_PPC_ADDR16:
                write(sec, pos, S, 2)
            elif typ == R_PPC_ADDR16_LO:
                write(sec, pos, S, 2)
            elif typ == R_PPC_ADDR16_HI:
                write(sec, pos, S >> 16, 2)
            elif typ == R_PPC_ADDR16_HA:
                write(sec, pos, (S >> 16) + (1 if S & 0x8000 else 0), 2)
            elif typ in (R_PPC_ADDR14, R_PPC_ADDR14_BRTAKEN, R_PPC_ADDR14_BRNTAKEN):
                write(sec, pos, (read32(sec, pos) & ~0xFFFC) | (S & 0xFFFC), 4)
            elif typ == R_PPC_REL24:
                write(sec, pos, (read32(sec, pos) & ~0x03FFFFFC) | ((S - P) & 0x03FFFFFC), 4)
            elif typ in (R_PPC_REL14, R_PPC_REL14_BRTAKEN, R_PPC_REL14_BRNTAKEN):
                write(sec, pos, (read32(sec, pos) & ~0xFFFC) | ((S - P) & 0xFFFC), 4)
            else:
                raise ValueError(f'unknown relocation type {typ}')
    return LinkedModule(mod_id, [(i, a, s, x, d) for i, (a, s, x, d) in enumerate(secs)])


def fnv1a64(b):
    h = 0xCBF29CE484222325
    for x in b:
        h = ((h ^ x) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def main(argv):
    if len(argv) < 3 or '-h' in argv or '--help' in argv:
        print(__doc__)
        return 0
    rel = open(argv[0], 'rb').read()
    m = link(rel, int(argv[1], 16), int(argv[2], 16))
    for i, a, s, x, d in m.sections:
        if s:
            print(f'section {i}: {a:08x}+{s:x}{" code" if x else ""}{" bss" if d is None else ""}')
    begin, end, img = m.code_range()
    print(f'module {m.id}: code {begin:08x}-{end:08x}, hash {fnv1a64(img):016x}')
    if '--verify' in argv:
        dump = open(argv[argv.index('--verify') + 1], 'rb').read()
        ok = True
        for i, a, s, x, d in m.sections:
            if d is None or not s:
                continue
            mem = dump[a - 0x80000000:a - 0x80000000 + s]
            diff = [o for o in range(0, s, 4) if mem[o:o + 4] != d[o:o + 4]]
            # code must match exactly; data may have changed since the game started using it
            print(f'section {i}: {"identical" if not diff else f"{len(diff)} words differ, first at {a + diff[0]:08x}"}')
            ok &= not (x and diff)
        print('code matches the dump' if ok else 'CODE DIFFERS from the dump')
        return 0 if ok else 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
