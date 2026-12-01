"""The game's releases the recompiler supports, and where their build inputs are.

The releases and file names come from the selected game's recipes/<console>/<game>/recipe.json
(tools/game_config.py, RECOMP_GAME). Build inputs of a release (game ID G):
  game/G/sys/main.dol, game/G/<symbol_file>, game/G/<home_menu_rso>
      (Black Knight: files/BLACKKNIGHT.sel, files/hbm_part.rso; both optional)
      an extracted disc (recomparch_install or DolphinTool "extract -g" output); game/extracted/DATA
      is used instead when it holds that release
  the release's "module" in recipe.json: a code module the game links at run time, linked
      and recompiled at build time from the install (tools/modules.py)
  out/G/mem2_dump.bin, out/G/mem1_dump.bin
      memory after the game linked a module that the recipe doesn't list yet (BKR_DUMPMEM2=1:
      tools/rso.py; BKR_DUMPMEM1=1: tools/rel_dump.py, which prints the recipe entry); optional
The install is the read-only base; tools/stage.py copies main.dol to out/G/staging/main.dol
with the enabled patches (Gecko codes) applied, and the recompiler reads that (Region.dol()).
Per-release intermediate files go to out/G/, the generated code to generated/ (one body for
the functions the releases share; each release's dispatch table in generated/<ns>/).
"""
import os

from game_config import CONFIG, ROOT


class Region:
    def __init__(self, game_id, name, ns, module=None):
        self.game_id = game_id   # disc game ID, e.g. RENE8P
        self.name = name         # USA, Europe, Japan
        self.ns = ns             # name in the generated code, generated/ subdirectory
        self._module = module    # recipe "module" entry (tools/modules.py), or None
        self.title_id = 0x00010000_00000000 | int.from_bytes(game_id[:4].encode(), 'big')

    def data_dir(self):
        """Extracted disc of this release, or None if it is not there."""
        own = os.path.join(ROOT, 'game', self.game_id)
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
        """The code module this release links at run time, as the recipe records it
        ({"file", "base", "bss", "code_hash"}, see tools/modules.py), or None."""
        return self._module

    def out(self, *name):
        return os.path.join(ROOT, 'out', self.game_id, *name)

    def __repr__(self):
        return self.game_id


# The first release in recipe.json is the reference release (runtime addresses are written down for it)
REGIONS = [Region(r['game_id'], r['name'], r['ns'], r.get('module')) for r in CONFIG['releases']]
REFERENCE = REGIONS[0]


def by_id(game_id):
    for r in REGIONS:
        if r.game_id == game_id:
            return r
    raise KeyError(game_id)
