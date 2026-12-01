# Per-game files and adding another game

Everything that belongs to one game lives in `games/<game>/`. **One exe plays every game:**
CMake builds in every folder under `games/` that has a `game.json`, and the installed disc's
game ID picks the release, and with it the game, at run time. There is no default game.

- **Installs** go to `game/<game ID>/` (one folder per release), so several games can be
  installed side by side; the older `game/extracted/DATA` layout is still found. With more
  than one game installed the launcher shows a **Game** list, and remembers the last one
  played (`data =` in config.ini). "Install another game..." adds one.
- **Generated code**: `tools/build_generated.py` without `RECOMP_GAME` runs once per game
  that has installed data, writing `generated/<game>/` (each game's code in its own C++
  namespace, `ppc_<game>`), then the combined files: `generated/sources.cmake`,
  `generated/games.cpp` (every game's release tables) and `generated/game_addr_names.inc`
  (the union of every game's address names). The other `tools/` scripts work on one game and
  need `RECOMP_GAME=<game>`.
- **Addresses**: the runtime's `GA` enum is the union of all games' names. On selection,
  `runtime/region.cpp` lines up the game's own list (carried in its generated code) with it;
  a name the game doesn't have stays 0.
- **Program name**: `RECOMP_APP_NAME` / `RECOMP_APP_TITLE` (CMake cache variables, default
  `SonicRecomp` / `Sonic Recompiled`) name the exe, log, data folder and launcher window. The
  game window and overlay use the selected game's title.

| File | What it holds | Used by |
|---|---|---|
| `game.json` | Title, release names ("USA, Europe or Japan"), GameBanana id, motion profile (`sword` or empty), disc symbol file, HOME menu module, releases (game ID, name, generated-code namespace) | CMake (the game table, `game_registry.cpp`), `tools/game_config.py`, `tools/regions.py` |
| `game_addrs.txt` | Game addresses by name, written down for the reference (first) release | `tools/game_addrs.py` |
| `game_addrs.inc` | Generated: every address in every release | runtime (`game_addrs.h`, `region.cpp`, `tas.cpp`), recompiler |
| `sdk_names.txt` | SDK function names matched against Dolphin's signature database | `tools/build_generated.py` -> `tools/sigdb.py` |
| `hooks.json` | Recompiler probes (TAS telemetry) and instruction patches (e.g. the 60 FPS option) | `tools/recomp.py` |
| `releases.inc` | The releases' console settings and file manifests (`Releases[]`, in the game's namespace) | `game_registry.cpp` |
| `files_<id>.inc` | Generated: path, size and SHA-1 of every installed file of one release | `releases.inc` (`tools/gen_file_manifest.py` writes them) |
| `mod_regions.inc` | Region names a mod may give instead of a game ID | `game_registry.cpp` -> `runtime/mods/mods.cpp` |

## Adding a game (outline)

1. Copy `games/blackknight/` to `games/<game>/` and edit `game.json`: names, releases, and
   `symbol_file` (set it to `null` if the disc has no symbol table; analysis then names
   functions only through the signature match).
2. Install the disc (`out/bkr_install <image>` puts it in `game/<game ID>/`) and run
   `RECOMP_GAME=<game> python tools/build_generated.py` to analyse it.
3. Find the SDK functions the runtime overrides (the OS/WPAD/KPAD entries of
   `game_addrs.txt`) in the new `main.dol`, and the game's own addresses (frame-rate
   constant, probes, player pointers) by hand. Empty `hooks.json` until those are known.
4. Write `releases.inc` and run `tools/gen_file_manifest.py` on each release.
5. Build: the new folder is picked up automatically, next to the other games.

## Still Black Knight-specific (not yet per-game)

- `runtime/input/motion.cpp`: the sword swings only run for games whose `motion_profile` is
  `sword`; tilt and the pointer work for every game. A new profile means new code there.
- GameCube controllers: the SI ports report no controllers; a game that uses the GameCube
  pad (Zero Gravity) needs a PAD HLE like `runtime/input/wpad_hle.cpp`.
- `tools/tas/`: the TAS scripts are Black Knight's stages and missions.
- The `BKR_*` environment variables and CMake options keep their names (debugging aids).
- README, `.recomp.json` and the release workflow (which needs the upstream's private
  build-input repository) still describe Black Knight only. The local scripts in `tools/`
  use the new exe name.
