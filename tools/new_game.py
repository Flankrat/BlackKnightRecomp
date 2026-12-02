"""Makes the recipe for a GameCube or Wii game from its installed disc.

  python tools/new_game.py game/<game ID> [--name SHORT] [--title "TITLE"] [--app-name NAME]
                           [--dsy totaldb.dsy] [--no-download] [--recipe-dir DIR] [--force]
  python tools/new_game.py --modules <game> <program log> [--folder files/rel]
  python tools/new_game.py --help

First install the disc (out/recomparch_install <image> game/<game ID>, or the launcher). This
then writes recipes/<console>/<SHORT>/:

  recipe.json      title (the disc banner's, or --title), console, standalone program name
                   (--app-name; default: the title in CamelCase + "Recomp"), the release, the
                   disc's symbol table if it has one (files/*.sel)
  releases.inc     the release with the console settings of its region (from the game ID)
  files_<id>.inc   the install's file list (tools/gen_file_manifest.py)
  sdk_names.txt    the SDK functions Dolphin's signature database names (tools/sigdb.py)
  game_addrs.txt   the SDK functions and the variable the runtime needs, found by comparing
                   with the games that already have a recipe (tools/sdk_find.py); each line
                   says how it was found
  hooks.json, mod_regions.inc   empty / the release's region names

It analyses main.dol first (tools/analyze.py -> out/<id>/functions.json) and names the SDK
functions with Dolphin's signature database: --dsy, BKR_TOTALDB or out/totaldb.dsy, which is
downloaded from Dolphin's repository the first time (--no-download: skip the names; the
comparison then has less to go on). SHORT is the recipe folder name (default: from the
title); it names generated/<SHORT>/ and RECOMP_GAME.

What is left for a person, printed at the end: lines marked "(check)" (a position match
without the same code), "????????" (a required one not found: tools/game_addrs.py stops
until it is filled in) and commented "possible" ones. Then:
  RECOMP_GAME=<SHORT> python tools/build_generated.py, and build -DRECOMP_GAMES=<SHORT>.

--modules: a game that links many code modules at one place (one .rel per area, as
Thousand-Year Door): after one run of the program, its log has "linked module id N at
<base>, bss <size>, sections ..." lines (the .bss address is among the sections); this
writes a "modules" entry for every .rel of the install's folder (default files/rel), linked
there, into the recipe (tools/modules.py --rel-entries does the linking). A game with one
module needs nothing: the program saves a memory dump by itself and
tools/build_generated.py makes the entry (docs/adding-a-game.md).

--recipe-dir writes the files to another folder (to compare with a recipe written by hand).
"""
import json
import os
import re
import struct
import subprocess
import sys
import urllib.request

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
from recipes import ROOT, recipe_dirs   # noqa: E402

DSY_URL = 'https://raw.githubusercontent.com/dolphin-emu/dolphin/master/Data/Sys/totaldb.dsy'
WII_MAGIC, GC_MAGIC = 0x5D1C9EA3, 0xC2339F3D
# region letter of the game ID -> (name, console settings: area, model, code, video, game,
# country), as in the hand-written recipes; a GameCube game doesn't read them
REGIONS = {
    'E': ('USA', ('USA', 'RVL-001(USA)', 'LU', 'NTSC', 'US', 0x31)),
    'J': ('Japan', ('JPN', 'RVL-001(JPN)', 'LJ', 'NTSC', 'JP', 0x01)),
    'K': ('Korea', ('KOR', 'RVL-001(KOR)', 'LKM', 'NTSC', 'KR', 0x88)),
}
EUROPE = ('Europe', ('EUR', 'RVL-001(EUR)', 'LEH', 'PAL', 'EU', 0x6E))   # P D F S I X Y ...
# names a mod's mod.ini may use instead of a game ID, per region
MOD_REGION_NAMES = {'USA': ('USA', 'US', 'NTSC-U'), 'Europe': ('EUROPE', 'EUR', 'EU', 'PAL'),
                    'Japan': ('JAPAN', 'JPN', 'JP', 'NTSC-J'), 'Korea': ('KOREA', 'KOR', 'KR')}


def run(*args, env=None):
    print('>', ' '.join(os.path.relpath(a, ROOT) if os.path.isabs(a) else a for a in args), flush=True)
    subprocess.check_call([sys.executable, *args], cwd=ROOT, env=env)


# ---------------------------------------------------------------- the disc
def read_disc(data):
    """(game ID, console, title) from an install's sys/boot.bin and the banner."""
    boot = open(os.path.join(data, 'sys', 'boot.bin'), 'rb').read(0x400)
    gid = boot[:6].decode('ascii')
    wii, gc = struct.unpack_from('>II', boot, 0x18)
    console = 'wii' if wii == WII_MAGIC else 'gc' if gc == GC_MAGIC else None
    if console is None:
        sys.exit(f'{data}: sys/boot.bin is not a GameCube or Wii disc header')
    title = boot[0x20:0x400].split(b'\0')[0].decode('shift_jis' if gid[3] == 'J' else 'latin1', 'replace').strip()
    bnr = os.path.join(data, 'files', 'opening.bnr')
    if os.path.exists(bnr):
        b = open(bnr, 'rb').read()
        try:
            if b[:4] in (b'BNR1', b'BNR2'):
                # GameCube banner: long name at 0x1860 (64 bytes); BNR2 holds one per language
                name = b[0x1860:0x18A0].split(b'\0')[0].decode('shift_jis' if gid[3] == 'J' else 'latin1').strip()
                title = name or title
            elif b[0x40:0x44] == b'IMET':
                # Wii banner: names in 10 languages, 84 bytes of UTF-16 each; English is the second
                lang = 0 if gid[3] == 'J' else 1
                name = b[0x5C + lang * 84:0x5C + (lang + 1) * 84].decode('utf-16-be').split('\0')[0].strip()
                title = name or title
        except UnicodeDecodeError:
            pass
    return gid, console, title


def short_name(title):
    """Recipe folder name from the title: lower-case letters and digits, at most 24."""
    s = re.sub(r'[^a-z0-9]', '', title.lower())
    return s[:24] or 'game'


def app_name(title):
    """Program name from the title: CamelCase letters and digits + "Recomp"."""
    words = re.findall(r'[A-Za-z0-9]+', title)
    return ''.join(w[:1].upper() + w[1:].lower() if w.isupper() and len(w) > 2 else w[:1].upper() + w[1:] for w in words) + 'Recomp'


def region_of(gid):
    return REGIONS.get(gid[3], EUROPE)


# ---------------------------------------------------------------- analysis
def find_dsy(args):
    if '--dsy' in args:
        return args[args.index('--dsy') + 1]
    env = os.environ.get('BKR_TOTALDB')
    if env and os.path.exists(env):
        return env
    path = os.path.join(ROOT, 'out', 'totaldb.dsy')
    if os.path.exists(path):
        return path
    if '--no-download' in args:
        return None
    print(f'downloading Dolphin\'s signature database ({DSY_URL}) to out/totaldb.dsy')
    try:
        os.makedirs(os.path.dirname(path), exist_ok=True)
        urllib.request.urlretrieve(DSY_URL, path)
        return path
    except OSError as e:
        print(f'  could not download it ({e}); going on without SDK names')
        return None


def analyse(data, gid, sel, dsy, out=None):
    """out/<id>/functions.json with the signature names (or in out, for a trial run with
    --recipe-dir: the build's own analysis of a game with a recipe is left alone)."""
    out = out or os.path.join(ROOT, 'out', gid)
    os.makedirs(out, exist_ok=True)
    funcs = os.path.join(out, 'functions.json')
    dol = os.path.join(data, 'sys', 'main.dol')
    run(os.path.join(TOOLS, 'analyze.py'), dol, sel or '-', funcs)
    if dsy:
        run(os.path.join(TOOLS, 'sigdb.py'), dol, funcs, dsy)
    return dol, funcs


# ---------------------------------------------------------------- recipe files
def write(path, text):
    with open(path, 'w', encoding='utf-8', newline='\n') as fp:
        fp.write(text)
    print('wrote', os.path.relpath(path, ROOT))


def recipe_json(title, console, app, gid, sel):
    rname = region_of(gid)[0]
    cfg = {
        '_comment': f'{title} ({"Wii" if console == "wii" else "GameCube"}). Made by tools/new_game.py from the {rname} disc ({gid}). See docs/adding-a-game.md.',
        'title': title,
        'console': console,
        'core': 'core_gc_wii',
        'app_name': app,
        'app_title': f'{title} - Recompiled',
        'release_names': rname,
        'gamebanana_id': 0,
        'motion_profile': '',
        'symbol_file': sel,
        'home_menu_rso': None,
        'releases': [{'game_id': gid, 'name': rname, 'ns': gid.lower()}],
    }
    return json.dumps(cfg, indent=4, ensure_ascii=False) + '\n'


def releases_inc(title, short, gid):
    rname, (area, model, code, video, game, country) = region_of(gid)
    return f'''// The releases of {title} (included in namespace game_{short} by the CMake-generated
// game_registry.cpp; TitleId, Info and the types come from there and releases.h). The order is
// the column order of game_addrs.inc: the reference release first. Made by tools/new_game.py.

// every installed file of each release (tools/gen_file_manifest.py)
namespace
{{
constexpr KnownFile kFiles{gid}[] = {{
#include "files_{gid.lower()}.inc"
}};
}}   // namespace

//  game ID, name, title ID, then the system settings of a console of that region
//  (area, model, code, video, game, country; a GameCube game doesn't read them), the file
//  manifest and the game
const GameRelease Releases[] = {{
    {{ "{gid}", "{rname}", TitleId("{gid[:4]}"), "{area}", "{model}", "{code}", "{video}", "{game}", 0x{country:02X},
      kFiles{gid}, std::size(kFiles{gid}), &Info }},
}};
'''


def mod_regions_inc(gid):
    rname = region_of(gid)[0]
    pairs = ', '.join(f'{{ "{n}", "{gid}" }}' for n in MOD_REGION_NAMES.get(rname, (rname.upper(),)))
    return (f'// Region names a mod\'s mod.ini may give instead of a game ID (runtime/mods/mods.cpp,\n'
            f'// ReleaseMatches): {{ name, game ID }}. Names are matched upper-case.\n{pairs},\n')


def hooks_json(title):
    return json.dumps({'_comment': f'Recompiler probes and patches for {title} (tools/recomp.py); none until the addresses are known.',
                       'probes': {}, 'patches': {}}, indent=4) + '\n'


def sdk_names_txt(gid, funcs):
    rows = sorted((f['start'], f['sig'].split()[0]) for f in json.load(open(funcs)) if f.get('sig'))
    head = (f'# SDK function names for main.dol of {gid}, found by matching against Dolphin\'s signature\n'
            f'# database (tools/sigdb.py, run by tools/new_game.py). Format: address name\n')
    return head + ''.join(f'{a:08X} {n}\n' for a, n in rows)


def game_addrs_txt(title, gid, rows, refs):
    import sdk_find
    lines = sdk_find.format_rows(rows)
    checks = sum('(check)' in l and not l.startswith('#') for l in lines)
    missing = sum('????????' in l for l in lines)
    head = [
        f'# {title}: game addresses for the runtime (tools/game_addrs.py writes game_addrs.inc).',
        f'# Written down for the reference release, {gid}.',
        '# Format: name  func|data|code  address  [how it was found]',
        '#',
        f'# Found by tools/new_game.py (tools/sdk_find.py) by comparing with {", ".join(refs)}:',
        '# "signature" = named by Dolphin\'s signature database, "same code" = the same instructions',
        '# as in that game, "position" = the same place among neighbours both games have.',
        f'# Still to look at: {checks} marked "(check)", {missing} not found (????????).' if checks or missing
        else '# Nothing left to check.',
        '# Game-specific addresses (frame-rate constant, probes for TAS scripts) are added by hand.',
        '',
    ]
    return '\n'.join(head + lines) + '\n', checks, missing


def make_recipe(args):
    data = os.path.abspath(args[0])
    if not os.path.exists(os.path.join(data, 'sys', 'main.dol')):
        sys.exit(f'{args[0]}: no sys/main.dol (install the disc first: out/recomparch_install <image> game/<game ID>)')
    gid, console, title = read_disc(data)
    title = args[args.index('--title') + 1] if '--title' in args else title
    short = args[args.index('--name') + 1] if '--name' in args else short_name(title)
    app = args[args.index('--app-name') + 1] if '--app-name' in args else app_name(title)
    print(f'{gid}: {title} ({"Wii" if console == "wii" else "GameCube"}), recipe "{short}", program {app}')

    # one recipe per game: a release of a game that has one is added to it instead
    for game, d in recipe_dirs().items():
        cfg = json.load(open(os.path.join(d, 'recipe.json'), encoding='utf-8'))
        if any(r.get('game_id') == gid for r in cfg.get('releases', [])) and '--recipe-dir' not in args:
            sys.exit(f'{gid} is already in the recipe {game} ({os.path.relpath(d, ROOT)})')
        if game == short and '--recipe-dir' not in args and '--force' not in args:
            sys.exit(f'a recipe named {short} exists ({os.path.relpath(d, ROOT)}): give another --name')
    rdir = os.path.abspath(args[args.index('--recipe-dir') + 1]) if '--recipe-dir' in args \
        else os.path.join(ROOT, 'recipes', console, short)
    os.makedirs(rdir, exist_ok=True)

    # the disc's symbol table, if it has one (Black Knight: files/BLACKKNIGHT.sel)
    sels = [f for f in os.listdir(os.path.join(data, 'files')) if f.lower().endswith('.sel')] \
        if os.path.isdir(os.path.join(data, 'files')) else []
    sel = f'files/{sels[0]}' if len(sels) == 1 else None

    dol, funcs = analyse(data, gid, os.path.join(data, *sel.split('/')) if sel else None, find_dsy(args),
                         os.path.join(rdir, 'analysis') if '--recipe-dir' in args else None)

    import sdk_find
    refs = sdk_find.load_references([short])
    refs = [r for r in refs if json.load(open(os.path.join(recipe_dirs()[r[0]], 'recipe.json')))['releases'][0]['game_id'] != gid]
    if not refs:
        print('WARNING: no other game with a recipe is analysed here (out/<id>/functions.json): '
              'nothing to compare with, only signature names are used')
    rows = sdk_find.find_all(sdk_find.Game(gid, dol, funcs), refs, console)

    write(os.path.join(rdir, 'recipe.json'), recipe_json(title, console, app, gid, sel))
    write(os.path.join(rdir, 'releases.inc'), releases_inc(title, short, gid))
    write(os.path.join(rdir, 'mod_regions.inc'), mod_regions_inc(gid))
    write(os.path.join(rdir, 'hooks.json'), hooks_json(title))
    write(os.path.join(rdir, 'sdk_names.txt'), sdk_names_txt(gid, funcs))
    text, checks, missing = game_addrs_txt(title, gid, rows, [g for g, _, _ in refs])
    write(os.path.join(rdir, 'game_addrs.txt'), text)
    # the file list: tools/gen_file_manifest.py writes into the selected game's recipe folder
    if '--recipe-dir' not in args:
        run(os.path.join(TOOLS, 'gen_file_manifest.py'), data, env={**os.environ, 'RECOMP_GAME': short})

    print()
    print(f'{len([r for r in rows if r[2] is not None and r[4]])} addresses found, {checks} to check, {missing} not found.')
    for line in text.splitlines():
        if not line.startswith('#') and ('(check)' in line or '????????' in line):
            print('  ' + line[:110])
    print(f'Next: RECOMP_GAME={short} python tools/build_generated.py, then build with -DRECOMP_GAMES={short}.')
    print('If the log then shows "interpreting non-recompiled code", the game links code modules: see')
    print('docs/adding-a-game.md, "Code modules" (many at one place: tools/new_game.py --modules).')


# ---------------------------------------------------------------- modules from the log
def modules_from_log(args):
    """recipe "modules" for every .rel of a folder, at the place the log says the game links them."""
    game, log = args[0], args[1]
    folder = args[args.index('--folder') + 1] if '--folder' in args else 'files/rel'
    d = recipe_dirs().get(game)
    if d is None:
        sys.exit(f'no recipe {game}')
    places = {}
    raw = open(log, 'rb').read()
    # the program writes UTF-8; a log saved again by PowerShell 5 is UTF-16
    text = raw.decode('utf-16') if raw[:2] in (b'\xff\xfe', b'\xfe\xff') else raw.decode('utf-8', 'replace')
    for ln in text.splitlines():
        # runtime/cpu/cpu.cpp: "linked module id N at <header>, bss <size>, sections i:<addr>+<size>[x] ..."
        # The module is loaded at its header; once linked, the .bss section's entry holds the
        # address of the .bss (the non-code section of the .bss's size)
        m = re.search(r'linked module id (\d+) at ([0-9a-fA-F]+), bss ([0-9a-fA-F]+), sections(.*)', ln)
        if not m:
            continue
        base, bss_size = int(m.group(2), 16), int(m.group(3), 16)
        bss = [int(a, 16) for a, size, x in re.findall(r'\d+:([0-9a-fA-F]+)\+([0-9a-fA-F]+)(x?)', m.group(4))
               if not x and int(size, 16) == bss_size and bss_size]
        if bss:
            places.setdefault((base, bss[-1]), set()).add(int(m.group(1)))
    if not places:
        sys.exit(f'{log}: no "linked module id ... at ..., bss ..." lines (run the game until it loads a module)')
    if len(places) > 1:
        print('the game links modules at more than one place: ' +
              ', '.join(f'{b:08X}/{s:08X} (ids {sorted(i)})' for (b, s), i in places.items()))
    (base, bss), ids = max(places.items(), key=lambda kv: len(kv[1]))
    path = os.path.join(d, 'recipe.json')
    cfg = json.load(open(path, encoding='utf-8'))
    rel = cfg['releases'][0]
    out = subprocess.check_output([sys.executable, os.path.join(TOOLS, 'modules.py'), '--rel-entries', rel['game_id'],
                                   f'{base:08X}', f'{bss:08X}', folder], cwd=ROOT, env={**os.environ, 'RECOMP_GAME': game},
                                  text=True)
    entries = json.loads('[' + out + ']')
    rel.pop('module', None)
    rel['modules'] = entries
    text = json.dumps(cfg, indent=4, ensure_ascii=False) + '\n'
    write(path, text)
    print(f'{len(entries)} modules at {base:08X} (.bss {bss:08X}); the log saw ids {sorted(ids)}. '
          f'Next: RECOMP_GAME={game} python tools/build_generated.py')


def main():
    args = sys.argv[1:]
    if not args or args[0] in ('-h', '--help'):
        print(__doc__)
    elif args[0] == '--modules':
        if len(args) < 3:
            sys.exit('usage: tools/new_game.py --modules <game> <program log> [--folder files/rel]')
        modules_from_log(args[1:])
    else:
        make_recipe(args)


if __name__ == '__main__':
    main()
