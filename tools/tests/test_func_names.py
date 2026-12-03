"""Tests for tools/recomp.py func_names: the function-name table the program puts in crash
and hang reports (runtime/cpu/cpu.cpp Cpu_NameLabel, which looks names up by binary search,
so the table must be sorted and hold only named functions).

  python -m unittest discover -s tools/tests      (from the repo root)
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
os.environ.setdefault('RECOMP_GAME', 'brawl')   # game_config needs a game to import
import recomp   # noqa: E402


class FuncNamesTest(unittest.TestCase):
    def test_named_sorted(self):
        m = []
        funcs = [
            {'start': 0x80005000, 'end': 0x80005040, 'name': 'OSReport'},
            {'start': 0x80004000, 'end': 0x80004010},                         # no name: left out
            {'start': 0x80003100, 'end': 0x80003120, 'sym': 'memcpy'},        # a recipe symbol
            {'start': 0x80006000, 'end': 0x80006008, 'name': 'Obj<"x">::f'},  # quote escaped
        ]
        init = recomp.func_names(m, 'FuncNames', funcs)
        self.assertEqual(init, 'FuncNames, 3')
        text = ''.join(m)
        self.assertIn('static const PPCFuncName FuncNames[] = {', text)
        rows = [ln.strip() for ln in text.splitlines() if ln.strip().startswith('{ 0x')]
        self.assertEqual(rows, [
            '{ 0x80003100u, 0x80003120u, "memcpy" },',
            '{ 0x80005000u, 0x80005040u, "OSReport" },',
            '{ 0x80006000u, 0x80006008u, "Obj<\\042x\\042>::f" },',
        ])

    def test_none_named(self):
        m = []
        self.assertEqual(recomp.func_names(m, 'Names_x', [{'start': 0x80003100, 'end': 0x80003104}]), 'nullptr, 0')
        self.assertEqual(m, [])

    def test_missing_end(self):
        m = []
        recomp.func_names(m, 'N', [{'start': 0x80003100, 'name': 'f'}])
        self.assertIn('{ 0x80003100u, 0x80003104u, "f" }', ''.join(m))


if __name__ == '__main__':
    unittest.main()
