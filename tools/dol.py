"""DOL executable loader.

Some games carry a second program inside main.dol: a whole DOL stored in one of main.dol's
sections, as is or zlib-compressed, that the game copies into its virtual memory and runs
there. Factor 5's Rogue Squadron II keeps its game code at 0x7FC00000 that way (main.dol's
text section 2 holds the DOL), Rogue Squadron III at 0x7F200000 (data section 7 holds it
compressed: big-endian compressed size, full size, then the zlib stream). Dol finds such a
program (embedded_dol) and gives its sections like main.dol's own, at the addresses the
game runs them at, so the analysis and the recompiler treat its code as code; the section
that holds it becomes data (the game reuses that memory once the program is copied out).
"""
import struct
import zlib


class Section:
    def __init__(self, kind, index, offset, addr, data, embedded=False):
        self.kind = kind          # 'text' or 'data'
        self.index = index
        self.offset = offset      # where its bytes are in the file (None: compressed there)
        self.addr = addr
        self.data = data
        self.size = len(data)
        self.embedded = embedded  # a section of a program stored inside main.dol (embedded_dol)
        self.container = False    # holds such a program (so it isn't the game's code itself)

    @property
    def end(self):
        return self.addr + self.size

    def __repr__(self):
        return f'<{self.kind}{self.index} {self.addr:08x}-{self.end:08x}>'


def parse_sections(d):
    """The non-empty sections of the DOL in d as (kind, index, offset, addr, size), or None
    when d isn't a plausible DOL: every section inside d past the 0x100-byte header, at
    word-aligned addresses, none overlapping another, and at least one text section."""
    if len(d) < 0x100:
        return None
    offs = struct.unpack_from('>18I', d, 0)
    addrs = struct.unpack_from('>18I', d, 72)
    sizes = struct.unpack_from('>18I', d, 144)
    out = []
    for i in range(18):
        if not sizes[i]:
            continue
        if offs[i] < 0x100 or offs[i] + sizes[i] > len(d) or addrs[i] & 3 or addrs[i] + sizes[i] > 1 << 32:
            return None
        out.append(('text' if i < 7 else 'data', i, offs[i], addrs[i], sizes[i]))
    if not any(k == 'text' for k, *_ in out):
        return None
    spans = sorted((a, a + n) for _, _, _, a, n in out)
    if any(spans[k][1] > spans[k + 1][0] for k in range(len(spans) - 1)):
        return None
    return out


def embedded_dol(data):
    """A program stored inside a section (see the module docstring): (its bytes, whether they
    were compressed) when data holds a DOL whose sections are all in the virtual address
    space below the GameCube's RAM mirrors (under 0x80000000, where only a paging game maps
    memory), else None. Real code in a section never parses as such a header."""
    candidates = [(data, False)]
    # compressed: compressed size, full size, then a zlib stream (0x78 and a valid check)
    if len(data) > 10:
        csize, usize = struct.unpack_from('>2I', data, 0)
        if 8 + csize <= len(data) and data[8] == 0x78 and (data[8] << 8 | data[9]) % 31 == 0 and usize < 64 << 20:
            try:
                u = zlib.decompress(data[8:8 + csize])
                if len(u) == usize:
                    candidates.append((u, True))
            except zlib.error:
                pass
    for d, packed in candidates:
        secs = parse_sections(d)
        if secs and all(a + n <= 0x80000000 and a >= 0x10000000 for _, _, _, a, n in secs):
            return d, packed
    return None


class Dol:
    def __init__(self, path):
        # a file name, or the DOL's bytes (a patched copy not written anywhere yet)
        if isinstance(path, (bytes, bytearray)):
            d = bytes(path)
        else:
            with open(path, 'rb') as fp:   # closed right away (no ResourceWarning)
                d = fp.read()
        self.raw = d
        offs = struct.unpack_from('>18I', d, 0)
        addrs = struct.unpack_from('>18I', d, 72)
        sizes = struct.unpack_from('>18I', d, 144)
        self.bss_addr, self.bss_size, self.entry = struct.unpack_from('>3I', d, 216)
        self.sections = []
        for i in range(18):
            if sizes[i]:
                kind = 'text' if i < 7 else 'data'
                self.sections.append(Section(kind, i, offs[i], addrs[i], d[offs[i]:offs[i] + sizes[i]]))
        # a program stored inside a section: its sections too (numbered from 100), and the
        # section that holds it is data
        for outer in list(self.sections):
            found = embedded_dol(outer.data)
            if not found:
                continue
            inner, packed = found
            outer.kind, outer.container = 'data', True
            for kind, i, off, addr, size in parse_sections(inner):
                self.sections.append(Section(kind, 100 + i, None if packed else outer.offset + off, addr,
                                             inner[off:off + size], embedded=True))
        self.text = [s for s in self.sections if s.kind == 'text']
        self.data = [s for s in self.sections if s.kind == 'data']

    def section_at(self, addr):
        for s in self.sections:
            if s.addr <= addr < s.end:
                return s
        return None

    def is_text(self, addr):
        s = self.section_at(addr)
        return s is not None and s.kind == 'text'

    def read32(self, addr):
        s = self.section_at(addr)
        if s is None:
            return None
        o = addr - s.addr
        return struct.unpack_from('>I', s.data, o)[0]

    def words(self, sec):
        n = sec.size // 4
        return struct.unpack(f'>{n}I', sec.data[:n * 4])
