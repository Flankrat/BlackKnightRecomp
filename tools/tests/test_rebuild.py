"""Tests for tools/rebuild.py (the Mods tab's Rebuild) without building anything: its
command line, the build folder's cache, and the steps with the commands replaced by
stand-ins (the program copied over the old one, the status file, a failed step).

  python -m unittest discover -s tools/tests      (from the repo root)
"""
import os
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import rebuild   # noqa: E402


class RebuildTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.calls = []
        self.saved = rebuild.run, rebuild.shutil.which

    def tearDown(self):
        rebuild.run, rebuild.shutil.which = self.saved
        shutil.rmtree(self.dir)   # this test's own temporary folder

    def file(self, *parts, text='x'):
        path = os.path.join(self.dir, *parts)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'w') as fp:
            fp.write(text)
        return path

    def stand_ins(self, fail_at=None):
        """run() records the commands (failing the one containing fail_at); cmake is 'found'."""
        def run(cmd, out, env=None, cwd=None):
            self.calls.append((cmd, env))
            return 1 if fail_at and any(fail_at in c for c in cmd) else 0
        rebuild.run = run
        rebuild.shutil.which = lambda name, path=None: '/bin/' + name

    def test_options(self):
        single, mods, flags = rebuild.options(['x', '--game', 'ttyd', '--mod', 'a', '--mod', 'b c', '--no-start'])
        self.assertEqual((single, mods, flags), ({'game': 'ttyd'}, ['a', 'b c'], {'--no-start'}))
        with self.assertRaises(SystemExit):
            rebuild.options(['x', 'stray'])

    def test_cache_value(self):
        self.file('build', 'CMakeCache.txt', text='// c\nCMAKE_GENERATOR:INTERNAL=Ninja\nX:PATH=/a=b\n')
        build = os.path.join(self.dir, 'build')
        self.assertEqual(rebuild.cache_value(build, 'CMAKE_GENERATOR'), 'Ninja')
        self.assertEqual(rebuild.cache_value(build, 'X'), '/a=b')
        self.assertEqual(rebuild.cache_value(build, 'Y'), '')

    def test_rebuild_copies_and_reports(self):
        self.stand_ins()
        new = self.file('out', 'Game.exe', text='NEW')
        exe = self.file('dist', 'Game.exe', text='OLD')
        status = os.path.join(self.dir, 'status.txt')
        argv = ['rebuild.py', '--game', 'ttyd', '--build', os.path.join(self.dir, 'build'), '--out',
                os.path.dirname(new), '--exe', exe, '--status', status, '--log', os.path.join(self.dir, 'r.log'),
                '--mod', os.path.join(self.dir, 'mods', 'Speed'), '--no-start']
        self.assertEqual(rebuild.main(argv), 0)
        with open(exe) as fp:
            self.assertEqual(fp.read(), 'NEW')
        with open(status) as fp:
            self.assertEqual(fp.read(), 'ok Rebuilt with 1 code mod: Speed.\n')
        gen, env = self.calls[0]
        self.assertTrue(gen[1].endswith('build_generated.py') and gen[2:] == ['--mod', os.path.join(self.dir, 'mods', 'Speed')])
        self.assertEqual(env['RECOMP_GAME'], 'ttyd')
        self.assertEqual(self.calls[1][0][1:], ['--build', os.path.join(self.dir, 'build')])
        with open(os.path.join(self.dir, 'r.log')) as fp:
            self.assertIn('Rebuilt with 1 code mod', fp.read())

    def test_failed_step(self):
        self.stand_ins(fail_at='build_generated.py')
        exe = self.file('dist', 'Game.exe', text='OLD')
        status = os.path.join(self.dir, 'status.txt')
        argv = ['rebuild.py', '--game', 'ttyd', '--build', self.dir, '--exe', exe, '--status', status, '--no-start']
        self.assertEqual(rebuild.main(argv), 1)
        self.assertEqual(len(self.calls), 1)   # nothing built after the failed step
        with open(status) as fp:
            self.assertTrue(fp.read().startswith('failed The rebuild failed while generating'))
        with open(exe) as fp:
            self.assertEqual(fp.read(), 'OLD')


if __name__ == '__main__':
    unittest.main()
