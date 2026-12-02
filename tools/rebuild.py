"""Builds a game again with its code mods and puts the new program in place of the running
one. The launcher's Mods tab starts this ("Rebuild with code mods", runtime/mods/rebuild.cpp)
in a window of its own (Linux: in the background, its output in rebuild.log).

  python tools/rebuild.py --game <recipe folder> --build <build folder> --out <its output folder>
         --exe <the program to replace> [--mod <mod folder>]... [--pid <launcher's process id>]
         [--status <file>] [--log <file>] [--no-start]
  python tools/rebuild.py --help

Steps:
 1. waits for the launcher (--pid) to end, so its program file can be replaced;
 2. tools/build_generated.py with RECOMP_GAME=<game> and --mod for each mod in load order
    (no --mod: the game without code mods);
 3. cmake --build <build folder> (Windows: in the Visual Studio x64 environment, found with
    vswhere, when the build uses Ninja and the compiler isn't on the PATH);
 4. copies <out>/<program> over --exe when that is another file (a dist/ folder's copy);
 5. writes "ok <message>" or "failed <message>" to --status (the launcher shows it once);
 6. starts --exe again (not with --no-start).
Everything printed also goes to --log. Exit code 0 when the build worked.
"""
import os
import shutil
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


class Output:
    """Prints to the window and appends to the log file."""

    def __init__(self, log):
        self.log = open(log, 'a', encoding='utf-8', errors='replace') if log else None

    def __call__(self, text=''):
        print(text, flush=True)
        if self.log:
            self.log.write(text + '\n')
            self.log.flush()


def options(argv):
    """(single-value options, mod folders, flags) from the command line."""
    single, mods, flags = {}, [], set()
    i = 1
    while i < len(argv):
        a = argv[i]
        if a == '--mod' and i + 1 < len(argv):
            mods.append(argv[i + 1])
            i += 2
        elif a in ('--no-start',):
            flags.add(a)
            i += 1
        elif a.startswith('--') and i + 1 < len(argv):
            single[a[2:]] = argv[i + 1]
            i += 2
        else:
            raise SystemExit(f'unknown argument {a} (see --help)')
    return single, mods, flags


def wait_for(pid, out, timeout=120):
    """Waits until process pid has ended (at most timeout seconds)."""
    if not pid:
        return
    out(f'waiting for the launcher (process {pid}) to close...')
    if os.name == 'nt':
        import ctypes
        k32 = ctypes.windll.kernel32
        h = k32.OpenProcess(0x00100000, False, pid)   # SYNCHRONIZE
        if h:
            k32.WaitForSingleObject(h, timeout * 1000)
            k32.CloseHandle(h)
        return
    end = time.time() + timeout
    while time.time() < end:
        try:
            os.kill(pid, 0)
        except OSError:
            return
        time.sleep(0.2)


def cache_value(build, key):
    """A value of the build folder's CMakeCache.txt ('' if not set)."""
    try:
        with open(os.path.join(build, 'CMakeCache.txt'), encoding='utf-8', errors='replace') as fp:
            for line in fp:
                name, _, value = line.rstrip('\n').partition('=')
                if name.split(':')[0] == key:
                    return value
    except OSError:
        pass
    return ''


def vs_environment(out):
    """The environment of Visual Studio's x64 developer prompt, or None if not found."""
    vswhere = os.path.join(os.environ.get('ProgramFiles(x86)', r'C:\Program Files (x86)'),
                           'Microsoft Visual Studio', 'Installer', 'vswhere.exe')
    if not os.path.exists(vswhere):
        return None
    found = subprocess.run([vswhere, '-latest', '-products', '*', '-requires',
                            'Microsoft.VisualStudio.Component.VC.Tools.x86.x64', '-property', 'installationPath'],
                           capture_output=True, text=True).stdout.strip()
    bat = os.path.join(found, 'VC', 'Auxiliary', 'Build', 'vcvars64.bat')
    if not found or not os.path.exists(bat):
        return None
    out(f'using {bat}')
    text = subprocess.run(f'call "{bat}" >nul && set', shell=True, capture_output=True, text=True).stdout
    env = {}
    for line in text.splitlines():
        name, sep, value = line.partition('=')
        if sep and name:
            env[name] = value
    return env or None


def build_environment(build, out):
    """The environment to build in: this one, or Visual Studio's when the build needs it."""
    env = dict(os.environ)
    if os.name != 'nt' or 'Ninja' not in cache_value(build, 'CMAKE_GENERATOR'):
        return env
    compiler = cache_value(build, 'CMAKE_CXX_COMPILER')
    if compiler and os.path.isabs(compiler) and os.path.exists(compiler) and shutil.which('link'):
        return env
    if shutil.which('cl') and shutil.which('link'):
        return env
    return vs_environment(out) or env


def run(cmd, out, env=None, cwd=ROOT):
    """Runs cmd, its output line by line to out; its exit code."""
    out('> ' + ' '.join(f'"{c}"' if ' ' in c else c for c in cmd))
    p = subprocess.Popen(cmd, cwd=cwd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         text=True, encoding='utf-8', errors='replace')
    for line in p.stdout:
        out(line.rstrip('\n'))
    return p.wait()


def start(exe, out):
    """Starts the program again, on its own."""
    out(f'starting {exe}')
    if os.name == 'nt':
        flags = 0x00000008 | 0x00000200   # DETACHED_PROCESS, CREATE_NEW_PROCESS_GROUP
        subprocess.Popen([exe], cwd=os.path.dirname(exe), creationflags=flags, close_fds=True)
    else:
        subprocess.Popen([exe], cwd=os.path.dirname(exe), start_new_session=True,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def rebuild(single, mods, out):
    """Steps 2-4; (ok, message)."""
    game, build, exe = single['game'], single['build'], single['exe']
    env = dict(os.environ, RECOMP_GAME=game)
    names = ', '.join(os.path.basename(os.path.normpath(m)) for m in mods) or 'none'
    out(f'== generating {game} with code mods: {names}')
    cmd = [sys.executable, os.path.join(ROOT, 'tools', 'build_generated.py')]
    for m in mods:
        cmd += ['--mod', m]
    if run(cmd, out, env):
        return False, 'The rebuild failed while generating the code (see rebuild.log).'
    out('== building')
    benv = build_environment(build, out)
    cmake = shutil.which('cmake', path=benv.get('PATH') or benv.get('Path'))
    if not cmake:
        return False, 'The rebuild failed: CMake was not found (see the README\'s build setup).'
    if run([cmake, '--build', build], out, benv):
        return False, 'The rebuild failed while compiling (see rebuild.log).'
    new = os.path.join(single.get('out') or os.path.join(ROOT, 'out'), os.path.basename(exe))
    if not os.path.exists(new):
        return False, f'The rebuild finished, but {new} is not there.'
    if os.path.normcase(os.path.abspath(new)) != os.path.normcase(os.path.abspath(exe)):
        out(f'== copying {new} to {exe}')
        for attempt in range(20):   # the old program may take a moment to let go of its file
            try:
                shutil.copy2(new, exe)
                break
            except OSError as e:
                if attempt == 19:
                    return False, f'The rebuild worked, but {exe} could not be replaced ({e}).'
                time.sleep(0.5)
    count = len(mods)
    return True, f'Rebuilt with {count} code mod{"" if count == 1 else "s"}' + (f': {names}.' if mods else '.')


def main(argv):
    if len(argv) < 2 or '-h' in argv or '--help' in argv:
        print(__doc__)
        return 0 if len(argv) > 1 else 1
    single, mods, flags = options(argv)
    for need in ('game', 'build', 'exe'):
        if need not in single:
            raise SystemExit(f'--{need} is needed (see --help)')
    out = Output(single.get('log'))
    out(f'==== rebuild {time.strftime("%Y-%m-%d %H:%M:%S")}')
    wait_for(int(single.get('pid', '0') or 0), out)
    try:
        ok, message = rebuild(single, mods, out)
    except Exception as e:   # anything unexpected still ends in a status for the launcher
        ok, message = False, f'The rebuild failed: {e} (see rebuild.log).'
    out(message)
    if single.get('status'):
        with open(single['status'], 'w', encoding='utf-8') as fp:
            fp.write(('ok ' if ok else 'failed ') + message + '\n')
    if '--no-start' not in flags:
        start(single['exe'], out)   # the old program too after a failure: it still works
    # started by the launcher in a window of its own: keep a failure readable
    if 'pid' in single and os.name == 'nt':
        if not ok and sys.stdin and sys.stdin.isatty():
            input('Press Enter to close this window.')
        else:
            time.sleep(3)
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main(sys.argv))
