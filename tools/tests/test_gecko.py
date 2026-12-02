"""Tests for tools/gecko.py on a small made-up DOL (no game data needed).

  python -m unittest discover -s tools/tests      (from the repo root)
"""
import os
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import gecko   # noqa: E402
from dol import Dol   # noqa: E402

TEXT = 0x80003100      # one .text section, 0x100 bytes of "nop"
DATA = 0x80004000      # one data section, 0x40 bytes of zero
NOP = 0x60000000


def make_dol():
    """A DOL with text0 at TEXT and data0 (section 7) at DATA; returns (path, bytes)."""
    text = struct.pack('>I', NOP) * 0x40
    data = bytes(0x40)
    offs, addrs, sizes = [0] * 18, [0] * 18, [0] * 18
    offs[0], addrs[0], sizes[0] = 0x100, TEXT, len(text)
    offs[7], addrs[7], sizes[7] = 0x100 + len(text), DATA, len(data)
    hdr = struct.pack('>18I', *offs) + struct.pack('>18I', *addrs) + struct.pack('>18I', *sizes)
    hdr += struct.pack('>3I', 0x80005000, 0x100, TEXT)
    raw = hdr.ljust(0x100, b'\0') + text + data
    fd, path = tempfile.mkstemp(suffix='.dol')
    with os.fdopen(fd, 'wb') as fp:
        fp.write(raw)
    return path, raw


def code(name, *lines):
    """A Code from 'XXXXXXXX YYYYYYYY' strings."""
    return gecko.Code(name, [gecko._hex_line(l) for l in lines])


class GeckoTest(unittest.TestCase):
    def setUp(self):
        self.path, self.raw = make_dol()
        self.dol = Dol(self.path)

    def tearDown(self):
        os.remove(self.path)

    def word(self, data, addr):
        """32-bit word at a .text address in DOL bytes."""
        return struct.unpack_from('>I', data, 0x100 + addr - TEXT)[0]

    def test_32bit_write_into_text_is_baked(self):
        res = gecko.classify([code('a', '04003104 38600001')], self.dol)
        self.assertEqual([(n, a) for n, a, _ in res.baked], [('a', 0x80003104)])
        out = gecko.apply(self.raw, self.dol, res.baked)
        self.assertEqual(self.word(out, 0x80003104), 0x38600001)
        self.assertEqual(self.word(out, 0x80003100), NOP)      # neighbours untouched

    def test_write_into_data_is_runtime(self):
        res = gecko.classify([code('d', '04004000 00000001')], self.dol)
        self.assertFalse(res.baked)
        self.assertIn('data memory', res.runtime[0][2])

    def test_write_outside_the_dol_is_runtime(self):
        # heap/BSS memory the DOL doesn't contain
        res = gecko.classify([code('h', '04400000 00000001')], self.dol)
        self.assertFalse(res.baked)
        self.assertEqual(len(res.runtime), 1)

    def test_write_crossing_the_end_of_text_is_runtime(self):
        # 16-bit fill of 4 halfwords starting 4 bytes before the end of text0
        res = gecko.classify([code('x', '020031FC 00034E80')], self.dol)
        self.assertFalse(res.baked)

    def test_fills(self):
        res = gecko.classify([code('f8', '00003110 000200AB'), code('f16', '02003120 00014E80')], self.dol)
        self.assertEqual([b for _, _, b in res.baked], [b'\xab' * 3, b'\x4e\x80' * 2])

    def test_address_bit_24(self):
        # 05 = 32-bit write with address bit 24 set: 0x81000000 + offset (not in this DOL)
        res = gecko.classify([code('hi', '05003104 00000001')], self.dol)
        self.assertFalse(res.baked)

    def test_string_write(self):
        res = gecko.classify([code('s', '06003130 00000006', '11223344 55667788')], self.dol)
        self.assertEqual(res.baked[0][1:], (0x80003130, bytes.fromhex('112233445566')))

    def test_if_block_makes_writes_runtime_until_endif(self):
        res = gecko.classify([code('c', '20004000 00000001',      # if [0x80004000] == 1
                                        '04003104 38600001',      #   write (runtime)
                                        'E2000001 00000000',      # endif
                                        '04003108 38600002')],    # write (baked)
                             self.dol)
        self.assertEqual([a for _, a, _ in res.baked], [0x80003108])
        self.assertIn('inside an if-block', [r for _, _, r in res.runtime])

    def test_full_terminator_closes_blocks(self):
        res = gecko.classify([code('c', '20004000 00000001', 'E0000000 80008000', '04003104 38600001')],
                             self.dol)
        self.assertEqual(len(res.baked), 1)

    def test_base_address_change_makes_later_writes_runtime(self):
        res = gecko.classify([code('ba', '42000000 90000000', '04003104 38600001'),
                              code('next', '04003108 38600002')], self.dol)
        self.assertFalse(res.baked)                       # state carries into the next code
        res = gecko.classify([code('ba', '42000000 90000000', 'E0000000 80008000', '04003104 38600001')],
                             self.dol)
        self.assertEqual(len(res.baked), 1)               # E0 80008000 restores it

    def test_pointer_write_is_runtime(self):
        res = gecko.classify([code('po', '14000010 00000001')], self.dol)
        self.assertIn('pointer', res.runtime[0][2])

    def test_branch_write(self):
        res = gecko.classify([code('b', 'C6003100 80003180')], self.dol)
        self.assertEqual(res.baked[0][2], struct.pack('>I', 0x48000080))   # b +0x80

    def test_insert_assembly_is_inserted_and_skipped_correctly(self):
        res = gecko.classify([code('asm', 'C2003104 00000001', '38600001 00000000', '04003108 38600002')],
                             self.dol)
        self.assertEqual(res.inserted, [('asm', 0x80003104, [0x38600001, 0])])
        self.assertEqual(res.unsupported, [])
        self.assertEqual([a for _, a, _ in res.baked], [0x80003108])   # line after the asm
        # the main.dol bytes are not changed by it (the recompiler puts it in place)
        self.assertEqual(gecko.apply(self.raw, self.dol, res.baked)[0x100 + 4:0x108], struct.pack('>I', NOP))

    def test_inserted_assembly_gets_its_own_cave(self):
        res = gecko.classify([code('a', 'C2003104 00000001', '38600001 00000000'),
                              code('b', 'C2003110 00000002', '38600001 38800002', '60000000 00000000')], self.dol)
        caves = [(n, a, c, len(w)) for n, a, c, w in res.caves()]
        self.assertEqual(caves, [('a', 0x80003104, gecko.CAVE_BASE, 2), ('b', 0x80003110, gecko.CAVE_BASE + 8, 4)])
        self.assertEqual(res.to_json()['inserted'][1]['cave'], f'{gecko.CAVE_BASE + 8:08X}')

    def test_inserted_assembly_later_code_wins(self):
        res = gecko.classify([code('a', 'C2003104 00000001', '38600001 00000000'),
                              code('b', 'C2003104 00000001', '38600002 00000000')], self.dol)
        self.assertEqual([n for n, _, _ in res.inserted], ['b'])
        self.assertIn('replaced', res.unsupported[0][1])

    def test_inserted_assembly_outside_code_or_conditional_is_unsupported(self):
        res = gecko.classify([code('data', 'C2004000 00000001', '38600001 00000000'),
                              code('if', '20003100 60000000', 'C2003104 00000001', '38600001 00000000',
                                   'E2000001 00000000'),
                              code('short', 'C2003104 00000003', '38600001 00000000')], self.dol)
        self.assertEqual(res.inserted, [])
        self.assertEqual([n for n, _ in res.unsupported], ['data', 'if', 'short'])

    def test_execute_assembly_is_unsupported_and_skipped_correctly(self):
        res = gecko.classify([code('c0', 'C0000000 00000001', '4E800020 00000000', '04003108 38600002')],
                             self.dol)
        self.assertIn('C0', res.unsupported[0][1])
        self.assertEqual([a for _, a, _ in res.baked], [0x80003108])

    def test_unknown_type_stops_baking(self):
        res = gecko.classify([code('u', 'F6000001 00000000', '04003104 38600001'),
                              code('later', '04003108 38600002')], self.dol)
        self.assertFalse(res.baked)
        self.assertEqual([n for n, _ in res.unsupported], ['u', 'later'])

    def test_dolphin_ini_uses_only_enabled_codes(self):
        ini = ('[Gecko]\n$On [me]\n04003104 38600001\n*a note\n$Off\n04003108 38600002\n'
               '[Gecko_Enabled]\n$On [me]\n[OnFrame]\n$x\n')
        codes = gecko.parse_text(ini)
        self.assertEqual([c.name for c in codes], ['On [me]'])
        self.assertEqual(codes[0].lines, [(0x04003104, 0x38600001)])

    def test_plain_list_uses_every_code(self):
        codes = gecko.parse_text('$A\n04003104 38600001\n$B\n04003108 38600002\n')
        self.assertEqual([c.name for c in codes], ['A', 'B'])

    def test_gct(self):
        data = gecko.GCT_MAGIC + bytes.fromhex('04003104 38600001 F0000000 00000000'.replace(' ', ''))
        codes = gecko.parse_gct(data, 'x.gct')
        self.assertEqual(codes[0].lines, [(0x04003104, 0x38600001)])
        with self.assertRaises(ValueError):
            gecko.parse_gct(b'nope', 'bad.gct')


if __name__ == '__main__':
    unittest.main()
