"""Tests for experimental games' recipes made on a player's PC (tools/recipes.py
local_recipe_dirs, tools/new_game.py --local, tools/code_stamp.py): a made-up hub with one.

  python -m unittest discover -s tools/tests      (from the repo root)
"""
import importlib
import json
import os
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import recipes   # noqa: E402


class LocalRecipeTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)
        # a hub's games/ with an experimental game (recipe made) and a game without one yet
        self.games = os.path.join(self.dir, 'games')
        self.recipe = os.path.join(self.games, 'ChibiRobo', 'recipe')
        os.makedirs(self.recipe)
        with open(os.path.join(self.recipe, 'recipe.json'), 'w', encoding='utf-8') as f:
            json.dump({'title': 'Chibi-Robo!', 'console': 'gc', 'core': 'core_gc_wii', 'app_name': 'ChibiRoboRecomp',
                       'short': 'xggte', 'experimental': True,
                       'releases': [{'game_id': 'GGTE01', 'name': 'USA', 'ns': 'ggte01'}]}, f)
        with open(os.path.join(self.recipe, 'game_addrs.txt'), 'w', encoding='utf-8') as f:
            f.write('OSReport func 80163E54\n')
        os.makedirs(os.path.join(self.games, 'Other', 'game', 'GXXE01'))
        os.environ['RECOMP_HUB_GAMES'] = self.games
        self.addCleanup(os.environ.pop, 'RECOMP_HUB_GAMES')
        importlib.reload(recipes)
        self.addCleanup(importlib.reload, recipes)

    def test_found_by_its_short_name(self):
        self.assertEqual(recipes.local_recipe_dirs(), {'xggte': self.recipe})
        self.assertEqual(recipes.recipe_dir('xggte'), self.recipe)
        self.assertTrue(recipes.is_local('xggte'))
        self.assertFalse(recipes.is_local('brawl'))

    def test_not_built_into_the_program(self):
        # all_games() is what CMake builds in: the checkout's recipes only
        self.assertNotIn('xggte', recipes.all_games())
        self.assertIn('brawl', recipes.all_games())

    def test_half_written_recipe_is_skipped(self):
        bad = os.path.join(self.games, 'Broken', 'recipe')
        os.makedirs(bad)
        with open(os.path.join(bad, 'recipe.json'), 'w', encoding='utf-8') as f:
            f.write('{"short": ')
        self.assertEqual(list(recipes.local_recipe_dirs()), ['xggte'])

    def test_stamp_follows_the_recipe(self):
        import code_stamp
        before = code_stamp.gen_part('xggte')
        with open(os.path.join(self.recipe, 'game_addrs.txt'), 'a', encoding='utf-8') as f:
            f.write('OSPanic func 80163F00\n')
        self.assertNotEqual(code_stamp.gen_part('xggte'), before)
        with self.assertRaises(KeyError):
            code_stamp.gen_part('nosuchgame')

    def test_new_game_local_recipe_json(self):
        import new_game
        cfg = json.loads(new_game.recipe_json('Chibi-Robo!', 'gc', 'ChibiRoboRecomp', 'GGTE01', None, 'xggte'))
        self.assertEqual(cfg['short'], 'xggte')
        self.assertTrue(cfg['experimental'])
        self.assertEqual(cfg['releases'][0]['game_id'], 'GGTE01')
        # a recipe for the repository has neither
        cfg = json.loads(new_game.recipe_json('Chibi-Robo!', 'gc', 'ChibiRoboRecomp', 'GGTE01', None))
        self.assertNotIn('short', cfg)
        self.assertNotIn('experimental', cfg)


if __name__ == '__main__':
    unittest.main()
