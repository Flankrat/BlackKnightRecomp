"""tools/code_stamp.py: what a game code library's stamp covers (and what it doesn't), on a
made-up source tree; and build_game_dll.py's stamp file."""
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..'))
import build_game_dll  # noqa: E402
import code_stamp as cs  # noqa: E402


class CodeStampTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name
        # a tiny tree like the repository's (or the build kit's)
        self.write('tools/recomp.py', 'print(1)\n')
        self.write('runtime/cpu/ppc_context.h', '// header\n')
        self.write('runtime/cpu/game_dll_support.cpp', '// support\n')
        self.write('runtime/ui/thing.cpp', 'PPC_OVERRIDE(OSReport) { }\n')
        self.write('recipes/wii/brawl/recipe.json', '{}\n')
        self.write('recipes/wii/brawl/symbols/main.txt', 'a\n')
        self.write('recipes/gc/melee/recipe.json', '{}\n')

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, rel, text, newline=None):
        p = os.path.join(self.root, *rel.split('/'))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, 'w', newline=newline) as f:
            f.write(text)
        return p

    def stamp(self, game='brawl'):
        return cs.stamp(game, self.root)

    def test_format_and_stable(self):
        s = self.stamp()
        self.assertRegex(s, r'^gen:[0-9a-f]{16} lib:[0-9a-f]{16}$')
        self.assertEqual(s, self.stamp())

    def test_generator_and_recipe_change_gen(self):
        before = self.stamp()
        self.write('tools/recomp.py', 'print(2)\n')
        self.assertNotEqual(self.stamp(), before)
        before = self.stamp()
        self.write('recipes/wii/brawl/symbols/main.txt', 'b\n')   # a file in a subfolder counts
        self.assertNotEqual(self.stamp(), before)

    def test_other_games_recipe_doesnt_count(self):
        before = self.stamp()
        self.write('recipes/gc/melee/recipe.json', '{"x": 1}\n')
        self.assertEqual(self.stamp(), before)

    def test_override_names_count_not_their_code(self):
        before = self.stamp()
        self.write('runtime/ui/thing.cpp', 'PPC_OVERRIDE(OSReport) { return; }\n')   # same name
        self.assertEqual(self.stamp(), before)
        self.write('runtime/ui/other.cpp', 'PPC_OVERRIDE(OSPanic) { }\n')            # a new one
        self.assertNotEqual(self.stamp(), before)

    def test_runtime_header_changes_lib(self):
        gen, lib = cs.gen_part('brawl', self.root), cs.lib_part(self.root)
        self.write('runtime/cpu/ppc_context.h', '// header 2\n')
        self.assertEqual(cs.gen_part('brawl', self.root), gen)
        self.assertNotEqual(cs.lib_part(self.root), lib)

    def test_line_endings_dont_matter(self):
        before = self.stamp()
        self.write('tools/recomp.py', 'print(1)\r\n', newline='')
        self.assertEqual(self.stamp(), before)

    def test_kit_list_ignores_leftovers(self):
        # a kit staged over an older one (an update): files it no longer has stay behind
        listed = ['tools/recomp.py', 'runtime/cpu/ppc_context.h', 'runtime/cpu/game_dll_support.cpp',
                  'runtime/ui/thing.cpp', 'recipes/wii/brawl/recipe.json', 'recipes/wii/brawl/symbols/main.txt',
                  'recipes/gc/melee/recipe.json']
        self.write(cs.KIT_LIST, '\n'.join(listed) + '\n')
        before = self.stamp()
        self.write('tools/old_tool.py', 'gone\n')
        self.write('runtime/old.cpp', 'PPC_OVERRIDE(OSFatal) { }\n')
        self.write('recipes/wii/brawl/old_notes.txt', 'x\n')
        self.assertEqual(self.stamp(), before)
        self.assertNotIn('OSFatal', cs.scan_overrides(self.root))
        self.write('tools/recomp.py', 'print(3)\n')                  # a listed file still counts
        self.assertNotEqual(self.stamp(), before)

    def test_cpp_table_lists_every_recipe(self):
        text = cs.cpp_table(self.root)
        self.assertIn(f'{{ "brawl", "{self.stamp()}" }}', text)
        self.assertIn(f'{{ "melee", "{self.stamp("melee")}" }}', text)
        self.assertIn('{ nullptr, nullptr }', text)

    def test_gen_part_round_trip_and_missing(self):
        gen = os.path.join(self.root, 'generated', 'brawl')
        os.makedirs(gen)
        self.assertEqual(cs.read_gen(gen), cs.NONE)   # generated before stamps
        cs.write_gen('brawl', gen, self.root)
        self.assertEqual(cs.read_gen(gen), cs.gen_part('brawl', self.root))

    def test_library_stamp_matches_program(self):
        # what build_game_dll.py compiles in is what the program's table holds
        gen = os.path.join(self.root, 'generated', 'brawl')
        objs = os.path.join(self.root, 'objs')
        os.makedirs(gen)
        os.makedirs(objs)
        cs.write_gen('brawl', gen, self.root)
        path = build_game_dll.write_stamp(gen, os.path.join(self.root, 'runtime'), objs)
        with open(path) as f:
            self.assertIn(f'"{self.stamp()}"', f.read())
        # unchanged: not rewritten (it would compile again)
        t = os.path.getmtime(path)
        os.utime(path, (t - 100, t - 100))
        build_game_dll.write_stamp(gen, os.path.join(self.root, 'runtime'), objs)
        self.assertEqual(os.path.getmtime(path), t - 100)


if __name__ == '__main__':
    unittest.main()
