"""Binary patch files a code mod brings for main.dol: BPS and IPS.

  python tools/patches.py PATCH SOURCE [--out TARGET]
      applies PATCH (.bps or .ips) to SOURCE; prints what it did, writes TARGET with --out
  python tools/patches.py --help

BPS (byuu's format, the usual one for DOL patches): "BPS1", sizes, then actions that copy
from the source, from the patch, or from earlier output, and three CRC32s at the end (source,
target, patch). The source CRC says which file a patch is for, so a .bps is checked against
the file before it is applied, and the result against the target CRC.
IPS: "PATCH", then records (3-byte offset, 2-byte size, data; size 0: a run of one byte),
"EOF", and an optional 3-byte size to cut the file to. IPS has no checks, so it is only
used for a file it is named after (main.dol.ips).
xdelta (VCDIFF) is not read yet: such a mod is reported, not applied.

tools/stage.py applies a mod's patches to the staged main.dol before Gecko codes; tests in
tools/tests/test_patches.py.
"""
import struct
import sys
import zlib


class PatchError(Exception):
    pass


def crc32(data):
    return zlib.crc32(data) & 0xFFFFFFFF


# ---------------------------------------------------------------- BPS

def _varint(p, pos):
    """BPS number at p[pos]: (value, next position)."""
    data, shift = 0, 1
    while True:
        if pos >= len(p):
            raise PatchError('BPS patch ends inside a number')
        x = p[pos]
        pos += 1
        data += (x & 0x7F) * shift
        if x & 0x80:
            return data, pos
        shift <<= 7
        data += shift


def bps_info(patch):
    """(source size, target size, source CRC32, target CRC32) of a BPS patch."""
    if patch[:4] != b'BPS1' or len(patch) < 4 + 3 + 12:
        raise PatchError('not a BPS patch (no BPS1 header)')
    src_size, pos = _varint(patch, 4)
    dst_size, pos = _varint(patch, pos)
    src_crc, dst_crc, patch_crc = struct.unpack_from('<III', patch, len(patch) - 12)
    if crc32(patch[:-4]) != patch_crc:
        raise PatchError('BPS patch is damaged (its own checksum does not match)')
    return src_size, dst_size, src_crc, dst_crc


def apply_bps(patch, source):
    """The target of a BPS patch applied to source. Raises PatchError when the source isn't
    the file the patch was made for, or the result doesn't match its checksum."""
    src_size, dst_size, src_crc, dst_crc = bps_info(patch)
    if len(source) != src_size or crc32(source) != src_crc:
        raise PatchError(f'made for another file (expects {src_size} bytes, CRC32 {src_crc:08X}; '
                         f'this one has {len(source)} bytes, CRC32 {crc32(source):08X})')
    pos = 4
    _, pos = _varint(patch, pos)               # source size
    _, pos = _varint(patch, pos)               # target size
    meta, pos = _varint(patch, pos)            # metadata length (skipped)
    pos += meta
    out = bytearray()
    src_rel = dst_rel = 0                      # SourceCopy / TargetCopy positions
    end = len(patch) - 12
    while pos < end:
        data, pos = _varint(patch, pos)
        action, length = data & 3, (data >> 2) + 1
        if action == 0:                        # SourceRead: the source at the output position
            o = len(out)
            out += source[o:o + length]
        elif action == 1:                      # TargetRead: bytes from the patch
            out += patch[pos:pos + length]
            pos += length
        else:
            d, pos = _varint(patch, pos)
            delta = -(d >> 1) if d & 1 else d >> 1
            if action == 2:                    # SourceCopy: from anywhere in the source
                src_rel += delta
                out += source[src_rel:src_rel + length]
                src_rel += length
            else:                              # TargetCopy: from earlier output (may overlap)
                dst_rel += delta
                for _ in range(length):
                    out.append(out[dst_rel])
                    dst_rel += 1
    if len(out) != dst_size or crc32(bytes(out)) != dst_crc:
        raise PatchError('the patched file does not match the patch\'s checksum')
    return bytes(out)


# ---------------------------------------------------------------- IPS

def apply_ips(patch, source):
    """The target of an IPS patch applied to source."""
    if patch[:5] != b'PATCH':
        raise PatchError('not an IPS patch (no PATCH header)')
    out = bytearray(source)
    pos = 5
    while True:
        if pos + 3 > len(patch):
            raise PatchError('IPS patch ends without EOF')
        if patch[pos:pos + 3] == b'EOF':
            pos += 3
            break
        off = int.from_bytes(patch[pos:pos + 3], 'big')
        size = int.from_bytes(patch[pos + 3:pos + 5], 'big')
        pos += 5
        if size:
            data = patch[pos:pos + size]
            pos += size
        else:                                  # run: 2-byte count, 1 byte value
            count = int.from_bytes(patch[pos:pos + 2], 'big')
            data = patch[pos + 2:pos + 3] * count
            pos += 3
        if off + len(data) > len(out):
            out.extend(bytes(off + len(data) - len(out)))
        out[off:off + len(data)] = data
    if pos + 3 <= len(patch):                  # truncate to this size
        del out[int.from_bytes(patch[pos:pos + 3], 'big'):]
    return bytes(out)


def apply(path_or_name, patch, source):
    """Applies a .bps or .ips patch (chosen by the file name's extension)."""
    name = path_or_name.lower()
    if name.endswith('.bps'):
        return apply_bps(patch, source)
    if name.endswith('.ips'):
        return apply_ips(patch, source)
    raise PatchError(f'{path_or_name}: patch format not supported (BPS and IPS are)')


def main(argv):
    if not argv or '-h' in argv or '--help' in argv:
        print(__doc__)
        return 0
    out_path = None
    if '--out' in argv:
        i = argv.index('--out')
        out_path = argv[i + 1]
        argv = argv[:i] + argv[i + 2:]
    patch_path, src_path = argv[0], argv[1]
    patch, src = open(patch_path, 'rb').read(), open(src_path, 'rb').read()
    try:
        out = apply(patch_path, patch, src)
    except PatchError as e:
        print(f'{patch_path}: {e}', file=sys.stderr)
        return 1
    changed = sum(1 for a, b in zip(src, out) if a != b) + abs(len(out) - len(src))
    print(f'{patch_path}: {len(src)} -> {len(out)} bytes, {changed} bytes differ')
    if out_path:
        open(out_path, 'wb').write(out)
        print(f'wrote {out_path}')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
