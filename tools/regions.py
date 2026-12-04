"""The game's releases the recompiler supports, and where their build inputs are.

The releases and file names come from the selected game's recipes/<console>/<game>/recipe.json
(tools/game_config.py, RECOMP_GAME). Build inputs of a release (game ID G):
  game/G/sys/main.dol, game/G/<symbol_file>, game/G/<home_menu_rso>
      (Black Knight: files/BLACKKNIGHT.sel, files/hbm_part.rso; both optional)
      an extracted disc (recomparch_install or DolphinTool "extract -g" output); game/extracted/DATA
      is used instead when it holds that release
  the release's "module" in recipe.json: a code module the game links at run time, linked
      and recompiled at build time from the install (tools/modules.py); or "modules": several
      that take turns at the same place (one .rel per area), each recompiled on its own
  out/G/mem2_dump.bin, out/G/mem1_dump.bin (or out/module_dump/G/, where the program saves
      them by itself the first time it runs such code without a recompiled module)
      memory after the game linked a module that the recipe doesn't list yet (tools/rso.py,
      tools/rel_dump.py: they write the entry to out/G/module.json, used like the recipe's);
      optional
The install is the read-only base; tools/stage.py copies main.dol to out/G/staging/main.dol
with the enabled patches (Gecko codes) applied, and the recompiler reads that (Region.dol()).
Per-release intermediate files go to out/G/, the generated code to generated/ (one body for
the functions the releases share; each release's dispatch table in generated/<ns>/).
"""
import json
import os

from game_config import CONFIG, ROOT
from recipes import HUB_GAMES, WORK   # noqa: E402  (out/ and generated/: the checkout, or a hub game's build folder)


def game_folder():
    """The game's own folder in the hub, games/<app_name without "Recomp">/ (runtime/
    game_folder.h), where a player's hub installs it: game/<ID>/ inside it."""
    app = CONFIG.get('app_name', '')
    return os.path.join(HUB_GAMES, app[:-len('Recomp')] if app.endswith('Recomp') else app)


def install_roots():
    """Where installed releases are looked for: the hub's game folder, then the flat game/
    folder (a source checkout, a standalone program)."""
    return [os.path.join(game_folder(), 'game'), os.path.join(ROOT, 'game')]


def new_install_root():
    """Where a new install of this game goes (tools/mod_release.py): the hub's game folder
    when the program folder is laid out that way (games/ exists), else game/."""
    return install_roots()[0] if os.path.isdir(HUB_GAMES) else install_roots()[1]


class Region:
    def __init__(self, game_id, name, ns, module=None, modules=None, base=None, launcher=None,
                 main_entries=None):
        self.game_id = game_id   # disc game ID, e.g. RENE8P
        self.name = name         # USA, Europe, Japan
        self.ns = ns             # name in the generated code, generated/ subdirectory
        self._module = module    # recipe "module" entry (tools/modules.py), or None
        self._modules = modules or []   # recipe "modules" entries (each with a "name")
        # a mod release on top of another release's disc (Project+ on RSBE01): that disc's
        # game ID, and what the mod's launcher does (tools/stage.py launcher_codes)
        self.base = base
        self.launcher = launcher
        # recipe "main_entries": main.dol addresses this release's code lists jump to in the
        # middle of a function, made function starts like the program's "main" lines in
        # recomp_discovered.txt (that file is local, so a fresh checkout needs them here)
        self.main_entries = [int(a, 16) for a in main_entries or []]
        self.title_id = 0x00010000_00000000 | int.from_bytes(game_id[:4].encode(), 'big')

    def data_dir(self):
        """Extracted disc of this release, or None if it is not there."""
        for root in install_roots():
            own = os.path.join(root, self.game_id)
            if os.path.exists(os.path.join(own, 'sys', 'main.dol')):
                return own
        ext = os.path.join(ROOT, 'game', 'extracted', 'DATA')
        boot = os.path.join(ext, 'sys', 'boot.bin')
        if os.path.exists(boot) and open(boot, 'rb').read(6).decode('ascii', 'replace') == self.game_id:
            return ext
        return None

    def base_dol(self):
        """The installed main.dol: read-only, never changed by the tools (the runtime reads it)."""
        return os.path.join(self.data_dir(), 'sys', 'main.dol')

    def dol(self):
        """The main.dol the recompiler reads: the staged copy with the enabled patches
        (out/<id>/staging/main.dol, tools/stage.py), or the installed one before staging."""
        staged = self.out('staging', 'main.dol')
        return staged if os.path.exists(staged) else self.base_dol()

    def sel(self):
        """The disc's symbol table (recipe.json symbol_file), or None if the game has none."""
        rel = CONFIG.get('symbol_file')
        return os.path.join(self.data_dir(), *rel.split('/')) if rel else None

    def rso(self):
        """The HOME menu module (recipe.json home_menu_rso), or None if the game has none."""
        rel = CONFIG.get('home_menu_rso')
        return os.path.join(self.data_dir(), *rel.split('/')) if rel else None

    def module(self):
        """The code module this release links at run time ({"file", "base", "bss",
        "code_hash"}, see tools/modules.py): the recipe's entry, else the one worked out
        here from a memory dump (out/<id>/module.json, tools/rel_dump.py / rso.py), or None."""
        if self._module:
            return self._module
        local = self.out('module.json')
        if os.path.exists(local):
            with open(local, encoding='utf-8') as fp:
                return json.load(fp)
        return None

    def recipe_modules(self):
        """The recipe's "modules" entries only (see modules())."""
        return self._modules

    def modules(self):
        """The modules this release links one at a time at the same place (recipe "modules":
        entries like "module"'s, each with a "name"), recompiled each on its own
        (tools/modules.py writes them to out/<id>/modules/<name>/); [] if none. Then the
        modules code mods change (tools/stage.py, staged.json "mod_modules": "<name>~<mod>",
        linked at the same place as the one they change), so the original and the modded
        one both run recompiled."""
        staged = self.out('staging', 'staged.json')
        extra = []
        if os.path.exists(staged):
            with open(staged, encoding='utf-8') as fp:
                extra = json.load(fp).get('mod_modules', [])
        return self._modules + extra

    def dump(self, name):
        """A memory dump (mem1_dump.bin / mem2_dump.bin) of this release: out/<id>/ (taken by
        hand), or out/module_dump/<id>/ or the hub's module_dump/<id>/ (saved by the program
        itself when it ran code it loads at run time that wasn't recompiled,
        runtime/cpu/cpu.cpp); None if none."""
        # (and the hub's own module_dump/, next to the program the player plays: where the
        # program saves it, runtime/cpu/cpu.cpp SaveModuleDump)
        for path in (self.out(name), os.path.join(ROOT, 'out', 'module_dump', self.game_id, name),
                     os.path.join(os.path.dirname(HUB_GAMES), 'module_dump', self.game_id, name)):
            if os.path.exists(path):
                return path
        return None

    def out(self, *name):
        return os.path.join(WORK, 'out', self.game_id, *name)

    def __repr__(self):
        return self.game_id


class Executable(Region):
    """Another program on a release's disc, run in main.dol's place (Zelda: Collector's
    Edition's games, each a DOL inside a .tgc file that the menu's exec loader starts;
    runtime/cpu/cpu.cpp). Recompiled like a release of its own, named
    "<release game ID>~<name>" (the runtime finds the file by that name in the install:
    files/**/<name>.tgc or .dol), with its own column of game addresses
    (tools/game_addrs.py finds its SDK functions with tools/sdk_find.py). Recipe release
    entry "executables": ["zlj_f", ...] or [{"name": ..., "file": "files/zlj_f.tgc"}]."""

    def __init__(self, parent, name, file=None):
        super().__init__(f'{parent.game_id}~{name}', f'{parent.name} {name}',
                         f'{parent.ns}_{"".join(c if c.isalnum() else "_" for c in name.lower())}')
        self.parent = parent
        self.exec_name = name
        self.exec_file = file   # path in the install; found by name when None

    def data_dir(self):
        return self.parent.data_dir()

    def source_file(self):
        """The executable in the install: the recipe's file, else files/**/<name>.tgc|.dol."""
        root = self.data_dir()
        if not root:
            return None
        if self.exec_file:
            return os.path.join(root, *self.exec_file.split('/'))
        for d, _, names in os.walk(os.path.join(root, 'files')):
            for n in names:
                if os.path.splitext(n)[0] == self.exec_name and n.lower().endswith(('.tgc', '.dol')):
                    return os.path.join(d, n)
        return None

    def base_dol(self):
        """The executable's DOL, extracted (from a .tgc: tools/tgc.py) to out/<id>/exec/main.dol."""
        import tgc
        src = self.source_file()
        if not src:
            raise FileNotFoundError(f'{self.game_id}: no {self.exec_name}.tgc or .dol in the install')
        out = self.out('exec', 'main.dol')
        data = tgc.dol_of(src)
        if not os.path.exists(out) or open(out, 'rb').read() != data:
            os.makedirs(os.path.dirname(out), exist_ok=True)
            with open(out, 'wb') as fp:
                fp.write(data)
        return out

    def sel(self):
        return None

    def rso(self):
        return None

    def module(self):
        return None

    def dump(self, name):
        return None


def _executables(parent, entries):
    return [Executable(parent, e) if isinstance(e, str) else Executable(parent, e['name'], e.get('file'))
            for e in entries or []]


# The first release in recipe.json is the reference release (runtime addresses are written down for it).
# A release's other programs (recipe "executables") follow it.
REGIONS = []
for _r in CONFIG['releases']:
    _region = Region(_r['game_id'], _r['name'], _r['ns'], _r.get('module'), _r.get('modules'), _r.get('base'),
                     _r.get('launcher'), _r.get('main_entries'))
    REGIONS += [_region] + _executables(_region, _r.get('executables'))
REFERENCE = REGIONS[0]


def by_id(game_id):
    for r in REGIONS:
        if r.game_id == game_id:
            return r
    raise KeyError(game_id)
