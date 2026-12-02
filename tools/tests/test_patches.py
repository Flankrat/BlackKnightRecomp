"""Tests for tools/patches.py (BPS and IPS) on made-up data.

  python -m unittest discover -s tools/tests      (from the repo root)
"""
import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import patches   # noqa: E402


def enc(n):
    """A BPS number (the inverse of patches._varint)."""
    out = bytearray()
    while True:
        x = n & 0x7F
        n >>= 7
        if n == 0:
            out.append(0x80 | x)
            return bytes(out)
        out.append(x)
        n -= 1


def bps(source, target, actions, meta=b''):
    """A BPS patch from (action, length, payload) steps: 0 SourceRead, 1 TargetRead (payload
    = bytes), 2 SourceCopy / 3 TargetCopy (payload = relative offset)."""
    p = bytearray(b'BPS1') + enc(len(source)) + enc(len(target)) + enc(len(meta)) + meta
    for action, length, payload in actions:
        p += enc(((length - 1) << 2) | action)
        if action == 1:
            p += payload
        elif action in (2, 3):
            p += enc((abs(payload) << 1) | (payload < 0))
    p += struct.pack('<II', patches.crc32(source), patches.crc32(target))
    p += struct.pack('<I', patches.crc32(bytes(p)))
    return bytes(p)


class PatchTest(unittest.TestCase):
    SRC = b'ABCDEFGHIJ'
    DST = b'ABCxyzABCABCABC'

    def patch(self):
        # every BPS action: SourceRead "ABC", TargetRead "xyz", SourceCopy "ABC" from 0,
        # TargetCopy 6 bytes from output offset 6 (overlapping: repeats "ABC")
        return bps(self.SRC, self.DST, [(0, 3, None), (1, 3, b'xyz'), (2, 3, 0), (3, 6, 6)], meta=b'note')

    def test_bps_every_action(self):
        self.assertEqual(patches.apply_bps(self.patch(), self.SRC), self.DST)
        self.assertEqual(patches.bps_info(self.patch())[:2], (10, 15))

    def test_bps_refuses_another_source(self):
        with self.assertRaises(patches.PatchError) as e:
            patches.apply_bps(self.patch(), b'ABCDEFGHIX')
        self.assertIn('another file', str(e.exception))

    def test_bps_damaged_patch(self):
        p = bytearray(self.patch())
        p[10] ^= 1
        with self.assertRaises(patches.PatchError):
            patches.apply_bps(bytes(p), self.SRC)

    def test_bps_negative_source_copy(self):
        dst = b'JIJ'
        p = bps(self.SRC, dst, [(2, 1, 9), (2, 1, -2), (2, 1, 0)])   # 9 -> J, back to I, then J
        self.assertEqual(patches.apply_bps(p, self.SRC), dst)

    def test_ips(self):
        p = b'PATCH' + b'\x00\x00\x01\x00\x02xy' + b'\x00\x00\x08\x00\x00\x00\x04Z' + b'EOF'
        self.assertEqual(patches.apply_ips(p, self.SRC), b'AxyDEFGHZZZZ')   # grows past the end
        self.assertEqual(patches.apply_ips(b'PATCH' + b'EOF' + b'\x00\x00\x04', self.SRC), b'ABCD')   # truncate
        with self.assertRaises(patches.PatchError):
            patches.apply_ips(b'PATCH\x00\x00', self.SRC)

    def test_apply_by_name(self):
        self.assertEqual(patches.apply('mod/main.dol.bps', self.patch(), self.SRC), self.DST)
        with self.assertRaises(patches.PatchError):
            patches.apply('main.dol.xdelta', b'', self.SRC)


if __name__ == '__main__':
    unittest.main()
