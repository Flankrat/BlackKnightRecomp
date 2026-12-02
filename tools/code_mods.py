"""Code mods: the parts of a mod folder that change the game's code, so they only work when
the game is built with them.

  python tools/code_mods.py MOD_FOLDER [MOD_FOLDER ...]
      prints what each mod has and whether it is an asset, code or hybrid mod
  python tools/code_mods.py --help

A mod folder (mods/<name>/) can hold, besides replacement game files:
  main.dol (or sys/main.dol)        a whole replacement main.dol
  *.bps                             patches; a BPS patch says (by CRC32) which file it is
                                    for, so it is applied to the release's main.dol it fits
  main.dol.ips                      an IPS patch for main.dol (IPS has no check, so the name
                                    says what it is for)
  *.xdelta / *.vcdiff / other .ips  found and reported: not supported yet
  gecko/*.gct|.txt|.ini, *.gct      Gecko codes (an .ini named for a game ID only counts for
                                    that release); like --gecko on the build
  hooks/*.cpp                       C++ hooks (RECOMP_HOOK_BEFORE / _AFTER / _REPLACE, see
                                    runtime/cpu/recomp_hooks.h), compiled into the program
An optional mod.json can name them instead (paths relative to the mod folder):
  {"title": ..., "author": ..., "version": ..., "description": ..., "releases": [game IDs],
   "code": {"dol": "main.dol", "patches": [...], "gecko": [...], "hooks": [...]}}
When mod.json has "code", only what it names counts. runtime/mods/mods.cpp sorts mods the
same way for the Mods tab ([Asset], [Code], [Hybrid]).

The build takes code mods with --mod <folder> (tools/build_generated.py, tools/stage.py),
in load order: the first mod's patches and main.dol come first.
"""
import hashlib
import json
import os
import sys

PATCH_EXTS = ('.bps', '.ips', '.xdelta', '.vcdiff', '.ups', '.ppf')
GECKO_EXTS = ('.gct', '.txt', '.ini')
DOC_EXTS = ('.txt', '.md', '.pdf', '.png', '.jpg', '.jpeg', '.url')   # at the mod's top level: about the mod


class CodeMod:
    def __init__(self, folder):
        self.dir = os.path.abspath(folder)
        self.name = os.path.basename(self.dir.rstrip('/\\'))
        self.title = self.name
        self.releases = []        # game IDs it is for (empty: every release)
        self.dol = None           # replacement main.dol
        self.patches = []         # patch files for main.dol
        self.gecko = []           # Gecko code files: (path, game ID it is for or None)
        self.hooks = []           # C++ hook files
        self.unsupported = []     # (path, why)
        self.asset_files = 0      # other files (replacement game files, mod.ini, ...)
        self._scan()

    # ------------------------------------------------------------ finding the parts
    def _scan(self):
        manifest = os.path.join(self.dir, 'mod.json')
        code = None
        if os.path.exists(manifest):
            with open(manifest, encoding='utf-8') as fp:
                m = json.load(fp)
            self.title = m.get('title', self.title)
            self.releases = [r.upper() for r in m.get('releases', [])]
            code = m.get('code')
        if code is not None:
            # mod.json names the code parts itself
            if code.get('dol'):
                self.dol = self._path(code['dol'])
            for p in code.get('patches', []):
                self._patch(self._path(p))
            for p in code.get('gecko', []):
                self._gecko(self._path(p))
            self.hooks += [self._path(p) for p in code.get('hooks', [])]
            for p in [self.dol] + self.patches + [g for g, _ in self.gecko] + self.hooks:
                if p and not os.path.exists(p):
                    sys.exit(f'{self.name}: mod.json names {os.path.relpath(p, self.dir)}, which is not there')
        for root, dirs, files in os.walk(self.dir):
            dirs.sort()
            rel_root = os.path.relpath(root, self.dir).replace('\\', '/')
            for f in sorted(files):
                path = os.path.join(root, f)
                low = f.lower()
                ext = os.path.splitext(low)[1]
                # the mod's own description, read-me and preview pictures aren't game files
                about = rel_root == '.' and (low in ('mod.ini', 'mod.json') or ext in DOC_EXTS)
                if code is not None:
                    if path not in self._named() and not about:
                        self.asset_files += 1
                    continue
                if low == 'main.dol' and rel_root in ('.', 'sys'):
                    self.dol = path
                elif ext in PATCH_EXTS and rel_root in ('.', 'patches'):
                    self._patch(path)
                elif rel_root == 'gecko' and ext in GECKO_EXTS or (rel_root == '.' and ext == '.gct'):
                    self._gecko(path)
                elif rel_root == 'hooks' and ext == '.cpp':
                    self.hooks.append(path)
                elif not about:
                    self.asset_files += 1

    def _path(self, p):
        return os.path.join(self.dir, *p.split('/'))

    def _named(self):
        return {self.dol, *self.patches, *[g for g, _ in self.gecko], *self.hooks}

    def _patch(self, path):
        low = os.path.basename(path).lower()
        if low.endswith('.bps') or low == 'main.dol.ips':
            self.patches.append(path)
        elif low.endswith('.ips'):
            self.unsupported.append((path, 'an IPS patch has no check of what it is for: name it main.dol.ips'))
        else:
            self.unsupported.append((path, f'{os.path.splitext(low)[1]} patches are not supported yet (BPS and IPS are)'))

    def _gecko(self, path):
        stem = os.path.splitext(os.path.basename(path))[0].upper()
        game_id = stem if len(stem) == 6 and stem.isalnum() else None   # Dolphin's <game ID>.ini
        self.gecko.append((path, game_id))

    # ------------------------------------------------------------ what it is
    def has_code(self):
        return bool(self.dol or self.patches or self.gecko or self.hooks)

    def kind(self):
        """'asset', 'code' or 'hybrid' (the Mods tab's badges)."""
        if not self.has_code():
            return 'asset'
        return 'hybrid' if self.asset_files else 'code'

    def for_release(self, game_id):
        return not self.releases or game_id.upper() in self.releases

    def gecko_for(self, game_id):
        return [p for p, gid in self.gecko if gid is None or gid == game_id.upper()]

    def fingerprint(self):
        """SHA-1 over the code parts' names and contents: what the program checks to tell
        whether it was built with this mod as it is now."""
        # by the path inside the mod, '/'-separated, UTF-8 bytes: the program computes the
        # same (runtime/mods/code_mods.cpp)
        h = hashlib.sha1()
        rels = sorted((os.path.relpath(p, self.dir).replace('\\', '/').encode(), p) for p in self._named() if p)
        for rel, p in rels:
            h.update(rel + b'\0')
            with open(p, 'rb') as fp:
                h.update(fp.read())
        return h.hexdigest()


def main(argv):
    if not argv or '-h' in argv or '--help' in argv:
        print(__doc__)
        return 0
    for folder in argv:
        m = CodeMod(folder)
        print(f'{m.name}: {m.kind()} mod' + (f' (releases {", ".join(m.releases)})' if m.releases else ''))
        if m.dol:
            print(f'  replaces main.dol: {os.path.relpath(m.dol, m.dir)}')
        for p in m.patches:
            print(f'  patch: {os.path.relpath(p, m.dir)}')
        for p, gid in m.gecko:
            print(f'  Gecko codes: {os.path.relpath(p, m.dir)}' + (f' ({gid} only)' if gid else ''))
        for p in m.hooks:
            print(f'  C++ hooks: {os.path.relpath(p, m.dir)}')
        for p, why in m.unsupported:
            print(f'  not used: {os.path.relpath(p, m.dir)}: {why}')
        if m.has_code():
            print(f'  fingerprint {m.fingerprint()}')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
