# Per-game files and adding another game

Everything that belongs to one game lives in its recipe folder, `recipes/<console>/<game>/`
(`tools/recipes.py` lists them). `<game>` is the game's short name, used for `RECOMP_GAME`,
`RECOMP_GAMES`, `generated/<game>/` and the C++ namespaces, so it must be unique across
consoles; one recipe covers every release (region) of its game. The engine (recompiler, runtime,
launcher) is shared; the CMake cache variable `RECOMP_GAMES` decides what a build contains:

- **One game** (`-DRECOMP_GAMES=zerogravity`): that game's **standalone program**, the way it
  ships to players. The exe, log, data folder and launcher are named after the game
  (`app_name` / `app_title` in its recipe.json, e.g. `BlackKnightRecomp`), and the launcher has
  no game list and no "Install another game".
- **Empty (all games)**: every recipe (`recipes/<console>/<game>/recipe.json`) goes into one exe,
  **RecompArch**, and the installed disc's game ID picks the game at run time. Useful for
  testing the engine against several games. With more than one game installed the launcher
  shows a **Game** list and "Install another game...", and remembers the last game played
  (`data =` in config.ini). (With only one recipe, "all" is that one game
  and builds its standalone program.)
- `RECOMP_APP_NAME` / `RECOMP_APP_TITLE` override the program name either way.

There is no default single game. Details:

- **Installs** go to `game/<game ID>/` (one folder per release); the older
  `game/extracted/DATA` layout is still found.
- **Generated code**: `tools/build_generated.py` (without `RECOMP_GAME`: once per game that
  has installed data) writes each game's code to `generated/<game>/`, in its own C++
  namespace `ppc_<game>`. CMake joins the games the build contains: it includes their
  `generated/<game>/sources.cmake` and writes `games.cpp` (their release tables) and
  `game_addr_names.inc` (the union of every recipe's address names) into the build folder. The other
  `tools/` scripts work on one game and need `RECOMP_GAME=<game>`.
- **Addresses**: the runtime's `GA` enum is the union of every recipe's names (also games
  not built in, so shared runtime code that names one game's functions compiles in every
  standalone build). On
  selection, `runtime/region.cpp` lines up the game's own list (carried in its generated
  code) with it; a name the game doesn't have stays 0.

| File | What it holds | Used by |
|---|---|---|
| `recipe.json` | Title, console (`gc` or `wii`; the recipe lives in `recipes/<console>/`), core (`core_gc_wii`; recipes for cores this checkout doesn't have are skipped by CMake), standalone program name and title (`app_name`, `app_title`), release names ("USA, Europe or Japan"), GameBanana id, motion profile (`sword` or empty), disc symbol file, HOME menu module, releases (game ID, name, generated-code namespace), optional `gecko` (Gecko code files per game ID, see below) | CMake (the game table, `game_registry.cpp`), `tools/game_config.py`, `tools/regions.py` |
| `game_addrs.txt` | Game addresses by name, written down for the reference (first) release | `tools/game_addrs.py` |
| `game_addrs.inc` | Generated: every address in every release | runtime (`game_addrs.h`, `region.cpp`, `tas.cpp`), recompiler |
| `sdk_names.txt` | SDK function names matched against Dolphin's signature database | `tools/build_generated.py` -> `tools/sigdb.py` |
| `hooks.json` | Recompiler probes (TAS telemetry) and instruction patches (e.g. the 60 FPS option) | `tools/recomp.py` |
| `releases.inc` | The releases' console settings and file manifests (`Releases[]`, in the game's namespace) | `game_registry.cpp` |
| `files_<id>.inc` | Generated: path, size and SHA-1 of every installed file of one release | `releases.inc` (`tools/gen_file_manifest.py` writes them) |
| `mod_regions.inc` | Region names a mod may give instead of a game ID | `game_registry.cpp` -> `runtime/mods/mods.cpp` |

## The install, the staged main.dol and Gecko codes

The installed disc (`game/<game ID>/`) is never changed by the tools; the runtime reads the
game's files from it. Before analysing a release, `tools/build_generated.py` runs
`tools/stage.py`, which copies `sys/main.dol` to `out/<game ID>/staging/main.dol` and bakes
the enabled Gecko codes into that copy; the recompiler reads the copy. With no codes it is
an exact copy, so the generated code is the same as before. A release is reanalysed when
its staged `main.dol` changes.

Code files (Dolphin game INI files, where only the codes under `[Gecko_Enabled]` count;
plain `$Name` lists; binary `.gct`) come from the recipe,
`"gecko": { "RS9E8P": ["gecko/widescreen.ini"] }` (paths relative to the recipe folder),
and from `--gecko RS9E8P=path/to/codes.ini` on the `build_generated.py` / `stage.py`
command line. Only writes into the game's code (`.text`: `00`/`02`/`04`/`06` writes and
`C6` branch writes outside if-blocks) are baked in. The others are listed in
`out/<game ID>/staging/staged.json` and printed, not baked in: writes into data memory,
conditionals and pointer codes have to run every frame, which the program does itself (see
"Gecko codes at run time" below), and `C0`/`C2` assembly needs the injected PowerPC
recompiled (not supported yet). `python tools/gecko.py <codes> --dol main.dol` shows how a
code file would be sorted without building anything. Tests:
`python -m unittest discover -s tools/tests`.

### Gecko codes at run time

The program loads `gecko/<game ID>.ini` (Dolphin game INI: only `[Gecko_Enabled]` codes),
`.txt` (plain list) or `.gct` next to the exe and runs the codes at the start of every frame
(`runtime/gecko/gecko_engine.cpp`, called from the VI), like a console's code handler. It
runs writes (`00`/`02`/`04`/`06`/`08`, base address or pointer), if-blocks (`20`-`2E`,
`30`-`3E`, `DE` pointer range check, `E0`/`E2`), and the plain base address / pointer codes
(`40`/`42`/`48`/`4A` without options, `58010000` pointer in pointer). Writes into the game's
own code are skipped (the recompiled code doesn't read its instructions from memory: bake
those in at build time); other code types turn off only that code. Everything skipped is
logged once in the program's log. Tests: `recomparch_gecko_test`.

## Adding a game (outline)

1. Copy `recipes/wii/blackknight/` to `recipes/<console>/<game>/` and edit `recipe.json`: names, releases, and
   `symbol_file` (set it to `null` if the disc has no symbol table; analysis then names
   functions only through the signature match).
2. Install the disc (`out/recomparch_install <image>` puts it in `game/<game ID>/`) and run
   `RECOMP_GAME=<game> python tools/build_generated.py` to analyse it.
3. Find the SDK functions the runtime overrides (the OS/WPAD/KPAD entries of
   `game_addrs.txt`) in the new `main.dol`, and the game's own addresses (frame-rate
   constant, probes, player pointers) by hand. Empty `hooks.json` until those are known.
4. Write `releases.inc` and run `tools/gen_file_manifest.py` on each release.
5. Build `-DRECOMP_GAMES=<game>` for its standalone program (or with all games).

## Still Black Knight-specific (not yet per-game)

- `runtime/input/motion.cpp`: the sword swings only run for games whose `motion_profile` is
  `sword`; tilt and the pointer work for every game. A new profile means new code there.
- GameCube controllers: the PAD library is replaced (`runtime/input/pad_hle.cpp`) for games
  whose `game_addrs.txt` lists `PADInit`/`PADRead`/...; the SI ports themselves still
  report no controllers, so a game that talks to SI directly would see none.
- `tools/tas/`: the TAS scripts are Black Knight's stages and missions.
- The `BKR_*` environment variables and CMake options keep their names (debugging aids).
- The README's detailed sections and `.recomp.json` still describe Black Knight only. (The
  release workflow, which needed the upstream's private build-input repository, was removed.)
