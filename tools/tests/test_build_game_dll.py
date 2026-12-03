"""tools/build_game_dll.py: the source list and the incremental check (clang dependency files)."""
import os
import sys
import tempfile
import time
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..'))
import build_game_dll as b  # noqa: E402


class BuildGameDllTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, name, text=''):
        p = os.path.join(self.dir, name)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, 'w') as f:
            f.write(text)
        return p

    def test_sources_keep_order_and_subfolders(self):
        # sources.cmake lists the heaviest first: that order is kept
        self.write('sources.cmake', 'list(APPEND PPC_RECOMP_SOURCES\n'
                   '\t${CMAKE_CURRENT_LIST_DIR}/ppc_regions.cpp\n'
                   '\t${CMAKE_CURRENT_LIST_DIR}/ppc_recomp.9.cpp\n'
                   '\t${CMAKE_CURRENT_LIST_DIR}/rsbe01/ppc_func_mapping.cpp\n)\n')
        self.assertEqual(b.sources(self.dir), [os.path.join(self.dir, 'ppc_regions.cpp'),
                                               os.path.join(self.dir, 'ppc_recomp.9.cpp'),
                                               os.path.join(self.dir, 'rsbe01', 'ppc_func_mapping.cpp')])

    def test_deps_windows_paths(self):
        # a drive letter's colon is not the target's; continuation lines and escaped spaces
        d = self.write('a.o.d', 'C:\\o\\a.o: C:\\g\\a.cpp \\\n  C:\\r\\cpu\\ppc_context.h \\\n'
                       '  C:\\Program\\ Files\\LLVM\\stdint.h\n')
        self.assertEqual(b.deps(d), ['C:\\g\\a.cpp', 'C:\\r\\cpu\\ppc_context.h',
                                     'C:\\Program Files\\LLVM\\stdint.h'])

    def test_deps_missing(self):
        self.assertIsNone(b.deps(os.path.join(self.dir, 'none.d')))

    def test_stale(self):
        src, hdr = self.write('a.cpp'), self.write('h.h')
        obj = os.path.join(self.dir, 'a.o')
        self.assertTrue(b.stale(src, obj, obj + '.d'))           # never built
        self.write('a.o')
        self.assertTrue(b.stale(src, obj, obj + '.d'))           # built, but no dependency file
        self.write('a.o.d', f'{obj}: {src} {hdr}\n')
        old = time.time() - 100
        os.utime(src, (old, old))
        os.utime(hdr, (old, old))
        self.assertFalse(b.stale(src, obj, obj + '.d'))          # nothing changed
        os.utime(hdr, None)
        os.utime(obj, (old + 50, old + 50))
        self.assertTrue(b.stale(src, obj, obj + '.d'))           # a header changed
        os.utime(hdr, (old, old))
        os.remove(hdr)
        self.assertTrue(b.stale(src, obj, obj + '.d'))           # a header went away


if __name__ == '__main__':
    unittest.main()
