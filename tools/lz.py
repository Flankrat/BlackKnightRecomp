"""Nintendo LZ77 decompression (the "LZ10" format: header byte 0x10, 24-bit unpacked size).

  python tools/lz.py <file> [<out>]      unpacks a file (prints the size; writes <out> if given)
  python tools/lz.py --help

Used by tools/modules.py for code modules stored compressed on the disc (Super Paper Mario:
files/rel/rel.bin). Format: after the 4-byte header, a flag byte precedes each group of 8
blocks, high bit first; a 0 bit is one literal byte, a 1 bit a back-reference of 2 bytes
(length - 3 in the top 4 bits, distance - 1 in the other 12).
"""
import sys


def is_lz10(data):
    """Whether data looks like an LZ10 stream (header 0x10 and a plausible size)."""
    return len(data) > 4 and data[0] == 0x10 and 0 < int.from_bytes(data[1:4], 'little') < 64 << 20


def decompress(data, limit=None):
    """Unpacks data; with limit, only its first `limit` bytes (enough to read a header)."""
    size = int.from_bytes(data[1:4], 'little')
    if limit is not None:
        size = min(size, limit)
    out = bytearray()
    p = 4
    while len(out) < size:
        flags = data[p]
        p += 1
        for bit in range(7, -1, -1):
            if len(out) >= size:
                break
            if flags >> bit & 1:
                b1, b2 = data[p], data[p + 1]
                p += 2
                length = (b1 >> 4) + 3
                dist = ((b1 & 15) << 8 | b2) + 1
                start = len(out) - dist
                for k in range(length):   # may overlap what it copies
                    out.append(out[start + k])
            else:
                out.append(data[p])
                p += 1
    return bytes(out[:size])


if __name__ == '__main__':
    if len(sys.argv) < 2 or sys.argv[1] in ('-h', '--help'):
        print(__doc__)
        sys.exit(0)
    raw = decompress(open(sys.argv[1], 'rb').read())
    print(f'{len(raw):,} bytes')
    if len(sys.argv) > 2:
        open(sys.argv[2], 'wb').write(raw)
