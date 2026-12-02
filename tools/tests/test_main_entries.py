"""Tests for a release's recipe "main_entries" (tools/regions.py) and how
tools/build_generated.py's discovered_main adds them to the main.dol function starts, next
to the program's recomp_discovered.txt lines.

  python -m unittest discover -s tools/tests      (from the repo root)
"""
import os
import shutil
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
os.environ.setdefault('RECOMP_GAME', 'brawl')   # game_config needs a game to import
import build_generated   # noqa: E402
import regions           # noqa: E402

# one main.dol code section, 80004000-80010000, for discovered_main's range check
TEXT = [(0x80004000, 0xC000)]


class MainEntriesTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)
        os.makedirs(os.path.join(self.dir, 'sys'))
        open(os.path.join(self.dir, 'sys', 'main.dol'), 'wb').close()
        patcher = mock.patch.object(build_generated.dtk_symbols, 'dol_text_sections', return_value=TEXT)
        patcher.start()
        self.addCleanup(patcher.stop)

    def region(self, entries):
        r = regions.Region('TEST01', 'Test', 'test', main_entries=entries)
        r.data_dir = lambda: self.dir   # the fake install
        return r

    def test_parsed(self):
        self.assertEqual(self.region(['800e20c8']).main_entries, [0x800E20C8])
        self.assertEqual(self.region(None).main_entries, [])

    def test_recipe_only(self):
        # no recomp_discovered.txt (a fresh checkout): the recipe's entries still count;
        # outside main.dol's code or unaligned ones don't
        r = self.region(['80005000', '80020000', '80005002'])
        self.assertEqual(build_generated.discovered_main(r, b''), {0x80005000})

    def test_with_discovered_file(self):
        with open(os.path.join(self.dir, 'recomp_discovered.txt'), 'w') as fp:
            fp.write('80006000 main lr=80574884\n'
                     '80007000 patch word=4903a1f8\n')   # an instruction, not a function
        r = self.region(['80005000'])
        self.assertEqual(build_generated.discovered_main(r, b''), {0x80005000, 0x80006000})


if __name__ == '__main__':
    unittest.main()
