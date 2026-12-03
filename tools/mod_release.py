"""Sets up a mod release that runs on top of another release's disc, like Project+ (the USA
Brawl disc plus Project+'s SD card files).

  RECOMP_GAME=<game> python tools/mod_release.py <release ID> <mod files: .zip or folder> [--base <install folder>]
  python tools/mod_release.py --help

Example: RECOMP_GAME=brawl python tools/mod_release.py RSBEPP "Project+.v3.2.1.Wii.zip"

The recipe's release entry says which disc ("base": a game ID) and where the mod's files
go ("launcher": the paths under the install, e.g. sd/Project+/RSBE01.GCT). This makes
game/<release ID>/:
  - the base release's installed disc files (game/<base>/ unless --base), as hard links
    (no second copy on disk) where the drive allows, copies otherwise;
  - sd/: the mod's SD card files (from the .zip or folder: the folder that holds the
    launcher's code list, e.g. the one with Project+/RSBE01.GCT, becomes sd/);
  - recomparch_release.txt with the release ID (runtime/install/releases.cpp: the folder is
    that release, not the disc's own).
Then tools/build_generated.py builds it like any release (the SD card image sd.raw is made
from sd/ by tools/sd_image.py). Running it again replaces sd/ with the given files (an
update of the mod) and keeps the rest.
"""
import os
import shutil
import sys
import zipfile

if __name__ == '__main__' and (len(sys.argv) < 3 or '-h' in sys.argv or '--help' in sys.argv):
    print(__doc__)
    sys.exit(0)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from game_config import ROOT      # noqa: E402
from regions import by_id, new_install_root  # noqa: E402


def link_tree(src, dst):
    """dst gets src's files as hard links (copies when the drive can't link)."""
    n = 0
    for folder, _, names in os.walk(src):
        rel = os.path.relpath(folder, src)
        out = os.path.join(dst, rel) if rel != '.' else dst
        os.makedirs(out, exist_ok=True)
        for name in names:
            s, d = os.path.join(folder, name), os.path.join(out, name)
            # the program's notes about that install aren't the disc's (and a link would share them)
            if os.path.exists(d) or name.startswith('recomp_discovered') or name == 'recomparch_release.txt':
                continue
            try:
                os.link(s, d)
            except OSError:
                shutil.copy2(s, d)
            n += 1
    return n


def sd_root_in(names, marker):
    """The path prefix in a list of zip/folder paths under which marker (e.g.
    Project+/RSBE01.GCT) is: that folder is the SD card's root."""
    marker = marker.lower()
    for n in names:
        p = n.replace('\\', '/')
        if p.lower().endswith('/' + marker) or p.lower() == marker:
            return p[:len(p) - len(marker)]
    return None


def main(argv):
    rid, src = argv[0], argv[1]
    base_dir = argv[argv.index('--base') + 1] if '--base' in argv else None
    region = by_id(rid)
    if not region.base or not region.launcher:
        print(f'{rid} is not a mod release in the recipe (no "base" and "launcher")')
        return 1
    # the base disc's install (the hub's game folder or game/), and the mod release next to it
    base_dir = base_dir or by_id(region.base).data_dir() or os.path.join(new_install_root(), region.base)
    if not os.path.exists(os.path.join(base_dir, 'sys', 'main.dol')):
        print(f'{base_dir}: no installed disc of {region.base} (install it first)')
        return 1
    dest = os.path.join(new_install_root(), rid)
    # the launcher's code list, relative to the SD card (paths in the recipe start with sd/)
    marker = region.launcher['codes'].split('/', 1)[1]
    n = link_tree(base_dir, dest)
    print(f'{dest}: {n} disc files from {base_dir}')
    sd = os.path.join(dest, 'sd')
    if os.path.isdir(sd):
        # an update: the old files go (the image is remade from the new ones)
        old = sd + '.old'
        shutil.rmtree(old, ignore_errors=True)
        os.replace(sd, old)
    if zipfile.is_zipfile(src):
        with zipfile.ZipFile(src) as z:
            prefix = sd_root_in(z.namelist(), marker)
            if prefix is None:
                print(f'{src}: no {marker} inside')
                return 1
            count = 0
            for info in z.infolist():
                name = info.filename.replace('\\', '/')
                if not name.startswith(prefix) or name.endswith('/'):
                    continue
                out = os.path.join(sd, *name[len(prefix):].split('/'))
                os.makedirs(os.path.dirname(out), exist_ok=True)
                with z.open(info) as fi, open(out, 'wb') as fo:
                    shutil.copyfileobj(fi, fo, 1 << 20)
                count += 1
    else:
        files = [os.path.relpath(os.path.join(d, f), src) for d, _, fs in os.walk(src) for f in fs]
        prefix = sd_root_in(files, marker)
        if prefix is None:
            print(f'{src}: no {marker} inside')
            return 1
        count = link_tree(os.path.join(src, prefix) if prefix else src, sd)
    print(f'{sd}: {count} SD card files')
    with open(os.path.join(dest, 'recomparch_release.txt'), 'w') as fp:
        fp.write(rid + '\n')
    if os.path.isdir(sd + '.old'):
        print(f'the previous SD card files are in {sd}.old (delete it when the new ones work)')
    print(f"done: pick {rid}'s install in the launcher and build the game's code there "
          '(or tools/build_game_code.py --game <game> --out <library>)')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
