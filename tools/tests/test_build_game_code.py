"""Tests for tools/build_game_code.py's marking of the memory dumps a build used (the hub's
module_dump/<ID>/pending.txt -> included.txt), with a made-up hub.

  python -m unittest discover -s tools/tests      (from the repo root)
"""
import os
import shutil
import sys
import tempfile
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import build_game_code   # noqa: E402


class MarkDumpsTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)
        # the hub: games/<game>/build/ (the build's work folder) and module_dump/<ID>/
        self.work = os.path.join(self.dir, 'games', 'AnimalCrossing', 'build')
        self.dump = os.path.join(self.dir, 'module_dump', 'GAFE01')
        os.makedirs(self.dump)
        os.makedirs(os.path.join(self.work, 'out', 'GAFE01'))
        self.touch(os.path.join(self.dump, 'mem1_dump.bin'))
        self.touch(os.path.join(self.dump, 'pending.txt'))

    def touch(self, path, when=None):
        with open(path, 'w') as f:
            f.write('x')
        if when is not None:
            os.utime(path, (when, when))

    def info(self, when):
        self.touch(os.path.join(self.work, 'out', 'GAFE01', 'rso_info.json'), when)

    def test_used_dump_is_marked_included(self):
        # the module was made from the dump (rso_info.json newer than it)
        self.info(time.time() + 10)
        build_game_code.mark_dumps_used({}, self.work)
        self.assertFalse(os.path.exists(os.path.join(self.dump, 'pending.txt')))
        self.assertTrue(os.path.exists(os.path.join(self.dump, 'included.txt')))

    def test_newer_dump_stays_pending(self):
        # a dump taken after the module was made (another module, a later session): not used yet
        self.info(time.time() - 100)
        build_game_code.mark_dumps_used({}, self.work)
        self.assertTrue(os.path.exists(os.path.join(self.dump, 'pending.txt')))

    def test_no_module_made_stays_pending(self):
        build_game_code.mark_dumps_used({}, self.work)
        self.assertTrue(os.path.exists(os.path.join(self.dump, 'pending.txt')))

    def test_hub_from_the_environment(self):
        # an experimental game's build names the hub's games/ (RECOMP_HUB_GAMES)
        self.info(time.time() + 10)
        build_game_code.mark_dumps_used({'RECOMP_HUB_GAMES': os.path.join(self.dir, 'games')}, self.work)
        self.assertTrue(os.path.exists(os.path.join(self.dump, 'included.txt')))


if __name__ == '__main__':
    unittest.main()
