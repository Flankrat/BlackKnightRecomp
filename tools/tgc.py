"""Reads the DOL (program) out of a .tgc file, the disc image inside a disc that Nintendo's
collection discs use for each game (Zelda: Collector's Edition, the Ocarina of Time
multi-pack): a small GameCube disc with its own header, file table and main program.

  python tools/tgc.py <file.tgc|file.dol> [<out.dol>]
  python tools/tgc.py --help

Prints the program's sections and entry point; with <out.dol>, writes the DOL there.
A .dol is taken as it is. tools/regions.py (Executable) uses dol_of() for a release's other
programs (recipe "executables"), which are recompiled like releases of their own.

The .tgc header (big-endian; the layout Dolphin's DiscIO/TGCBlob.cpp reads):
  0x00 magic AE0F38A2, 0x08 header size (the embedded disc image starts after it),
  0x10/0x14 file table offset and size, 0x1C/0x20 the DOL's offset and size (offsets from the
  start of the .tgc file), 0x24 file area offset, 0x34 file area "virtual" offset.
"""
import struct
import sys

TGC_MAGIC = 0xAE0F38A2


def dol_size(dol):
    """A DOL's size from its header: the end of its furthest section (text 0-6, data 0-10)."""
    offs = struct.unpack_from('>18I', dol, 0)
    sizes = struct.unpack_from('>18I', dol, 0x90)
    return max([0x100] + [o + s for o, s in zip(offs, sizes) if s])


def dol_of(path):
    """The DOL bytes of a .tgc file (or of a .dol file, unchanged)."""
    with open(path, 'rb') as fp:
        head = fp.read(0x38)
        if len(head) < 0x38 or struct.unpack_from('>I', head, 0)[0] != TGC_MAGIC:
            fp.seek(0)
            return fp.read()   # a plain .dol
        dol_off = struct.unpack_from('>I', head, 0x1C)[0]
        fp.seek(dol_off)
        header = fp.read(0x100)
        size = dol_size(header)
        fp.seek(dol_off)
        data = fp.read(size)
    if len(data) != size:
        raise ValueError(f'{path}: the DOL at {dol_off:#x} is cut off ({len(data)} of {size} bytes)')
    return data


def describe(dol):
    """Lines describing a DOL's sections and entry point."""
    offs = struct.unpack_from('>18I', dol, 0)
    addrs = struct.unpack_from('>18I', dol, 0x48)
    sizes = struct.unpack_from('>18I', dol, 0x90)
    bss, bss_size, entry = struct.unpack_from('>3I', dol, 0xD8)
    lines = [f'entry {entry:08X}, bss {bss:08X}+{bss_size:X}, {len(dol)} bytes']
    for i in range(18):
        if sizes[i]:
            kind = f'text{i}' if i < 7 else f'data{i - 7}'
            lines.append(f'  {kind:6} {addrs[i]:08X}-{addrs[i] + sizes[i]:08X} (file {offs[i]:#x})')
    return lines


def main(argv):
    if not argv or argv[0] in ('-h', '--help'):
        print(__doc__)
        return 0
    dol = dol_of(argv[0])
    print('\n'.join(describe(dol)))
    if len(argv) > 1:
        with open(argv[1], 'wb') as fp:
            fp.write(dol)
        print(f'wrote {argv[1]}')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
