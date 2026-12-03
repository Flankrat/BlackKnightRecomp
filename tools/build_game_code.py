#!/usr/bin/env python3
"""Builds a game's code on the player's PC: what the launcher's "Build the game's code" runs
(runtime/cpu/game_build.cpp) with the Python shipped next to the program.

  1. tools/build_generated.py (RECOMP_GAME=<game>): the C++ from the installed disc(s) in
     game/<id>/, into generated/<game>/
  2. tools/build_game_dll.py: compiles it into the library the program loads (--out)

Progress goes to --progress as one line, replaced as it changes:
  "<step> <steps> <done> <total> <what it is doing>"     (done/total 0 0: no count yet)
and the outcome to --status: "ok <message>" or "failed <message>" (written last; the
launcher reads it once the process has ended). Everything the steps print goes to this
program's output (the launcher sends it to a log). Exit code 0 when it worked.

Usage:
  python tools/build_game_code.py --game <recipe folder> --out <library path>
      [--progress <file>] [--status <file>] [--mod <mod folder>]... [--jobs N] [--work <folder>]
      [--new-game <install>]

--work: where the build's own files go (out/, generated/, objs/); the hub passes each game's
games/<game>/build/ so they stay in the game's folder. Default: next to the scripts.

--new-game: an experimental game (a disc without a recipe, runtime/install/local_games.h),
installed in games/<folder>/game/<ID>/. Its recipe is made first, as an extra first step, by
tools/new_game.py --local into games/<folder>/recipe/, unless it is there already; --game is
then its recipe name ("x" + the game ID's first four characters).
"""
import argparse
import os
import subprocess
import sys
import time

TOOLS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(TOOLS)


def replace_text(path, text):
    """Writes text to path all at once (a reader never sees half a line). A reader holding the
    file open on Windows can make the replace fail for a moment: then try again shortly."""
    if not path:
        return
    tmp = path + '.tmp'
    with open(tmp, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
    for _ in range(50):
        try:
            os.replace(tmp, path)
            return
        except PermissionError:
            time.sleep(0.02)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--game', required=True)
    ap.add_argument('--out', required=True, help='the library to write (.dll / .so)')
    ap.add_argument('--progress')
    ap.add_argument('--status')
    ap.add_argument('--mod', action='append', default=[], help='a code mod folder (tools/build_generated.py --mod)')
    ap.add_argument('--jobs', type=int)
    ap.add_argument('--work', help="the build's own files (out/, generated/, objs/): a hub game's folder, "
                                   'games/<game>/build (default: next to the scripts)')
    ap.add_argument('--new-game', metavar='INSTALL',
                    help="an experimental game's install, games/<folder>/game/<ID>: makes its recipe first "
                         '(tools/new_game.py --local) if it has none yet')
    a = ap.parse_args()
    t0 = time.time()
    # the steps below find the work folder through RECOMP_WORK (tools/recipes.py WORK)
    env = dict(os.environ)
    if a.work:
        os.makedirs(a.work, exist_ok=True)
        env['RECOMP_WORK'] = os.path.abspath(a.work)
    # an experimental game: the hub it is in (its games/ folder, RECOMP_HUB_GAMES), where its
    # recipe goes and the player's other built games are found (tools/recipes.py HUB_GAMES)
    make_recipe = False
    if a.new_game:
        install = os.path.abspath(a.new_game)
        env['RECOMP_HUB_GAMES'] = os.path.dirname(os.path.dirname(os.path.dirname(install)))
        make_recipe = not os.path.exists(os.path.join(os.path.dirname(os.path.dirname(install)), 'recipe',
                                                      'recipe.json'))
    steps = 3 if make_recipe else 2
    first = 2 if make_recipe else 1   # the step that reads the game's code

    def progress(step, done, total, text):
        replace_text(a.progress, f'{step} {steps} {done} {total} {text}\n')

    def fail(message):
        print(f'build_game_code: {message}', flush=True)
        replace_text(a.status, f'failed {message}\n')
        return 1

    # 0. an experimental game's recipe, from its installed disc (kept: a rebuild reuses it)
    if make_recipe:
        progress(1, 0, 0, "Working out the game's recipe")
        print(f'== {sys.executable} tools/new_game.py {install} --local', flush=True)
        r = subprocess.run([sys.executable, os.path.join(TOOLS, 'new_game.py'), install, '--local'], cwd=ROOT, env=env)
        if r.returncode:
            return fail("working out the game's recipe failed (see the log)")

    # 1. the C++ from the disc (no count to show: it reads and analyses the game first)
    progress(first, 0, 0, "Reading the game's code")
    print(f'== {sys.executable} tools/build_generated.py (RECOMP_GAME={a.game})', flush=True)
    args = [sys.executable, os.path.join(TOOLS, 'build_generated.py')]
    for m in a.mod:
        args += ['--mod', m]
    r = subprocess.run(args, cwd=ROOT, env={**env, 'RECOMP_GAME': a.game})
    if r.returncode:
        return fail("reading the game's code failed (see the log)")

    # 2. compile it, passing its progress on
    progress(first + 1, 0, 0, "Compiling the game's code")
    print(f'== tools/build_game_dll.py --game {a.game} --out {a.out}', flush=True)
    args = [sys.executable, os.path.join(TOOLS, 'build_game_dll.py'), '--game', a.game, '--out', a.out]
    if a.jobs:
        args += ['--jobs', str(a.jobs)]
    if a.work:
        args += ['--objs', os.path.join(os.path.abspath(a.work), 'objs')]   # (default: next to the library)
    p = subprocess.Popen(args, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                         encoding='utf-8', errors='replace')
    for line in p.stdout:
        parts = line.split()
        if len(parts) == 3 and parts[0] == 'progress':
            progress(first + 1, int(parts[1]), int(parts[2]), "Compiling the game's code")
        else:
            print(line, end='', flush=True)
    if p.wait():
        return fail("compiling the game's code failed (see the log)")

    replace_text(a.status, f"ok Built the game's code in {time.time() - t0:.0f} s\n")
    print(f'build_game_code: done in {time.time() - t0:.0f} s', flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
