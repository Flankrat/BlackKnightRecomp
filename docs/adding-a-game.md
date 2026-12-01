# Per-game files and adding another game

Everything that belongs to one game lives in `games/<game>/`. The build picks the game with
`RECOMP_GAME` (CMake cache variable, `-DRECOMP_GAME=<game>`; the `tools/` scripts read the
environment variable of the same name). The default is `blackknight`.

| File | What it holds | Used by |
|---|---|---|
| `game.json` | Title, project/exe name, window title, GameBanana id, install size, disc symbol file, HOME menu module, releases (game ID, name, generated-code namespace) | CMake (makes `game_info.h`), `tools/game_config.py`, `tools/regions.py` |
| `game_addrs.txt` | Game addresses by name, written down for the reference (first) release | `tools/game_addrs.py` |
| `game_addrs.inc` | Generated: every address in every release | runtime (`game_addrs.h`, `region.cpp`, `tas.cpp`), recompiler |
| `sdk_names.txt` | SDK function names matched against Dolphin's signature database | `tools/build_generated.py` -> `tools/sigdb.py` |
| `hooks.json` | Recompiler probes (TAS telemetry) and instruction patches (e.g. the 60 FPS option) | `tools/recomp.py` |
| `releases.inc` | The releases' console settings and file manifests, `kReleaseNames` | `runtime/install/releases.cpp` |
| `files_<id>.inc` | Generated: path, size and SHA-1 of every installed file of one release | `releases.inc` (`tools/gen_file_manifest.py` writes them) |
| `mod_regions.inc` | Region names a mod may give instead of a game ID | `runtime/mods/mods.cpp` |

## Adding a game (outline)

1. Copy `games/blackknight/` to `games/<game>/` and edit `game.json`: names, releases, and
   `symbol_file` (set it to `null` if the disc has no symbol table; analysis then names
   functions only through the signature match).
2. Install the disc and run `RECOMP_GAME=<game> python tools/build_generated.py` to analyse it.
3. Find the SDK functions the runtime overrides (the OS/WPAD/KPAD entries of
   `game_addrs.txt`) in the new `main.dol`, and the game's own addresses (frame-rate
   constant, probes, player pointers) by hand. Empty `hooks.json` until those are known.
4. Write `releases.inc` and run `tools/gen_file_manifest.py` on each release.
5. Configure with `-DRECOMP_GAME=<game>` and build.

## Still Black Knight-specific (not yet per-game)

- `runtime/input/motion.cpp`: turns controller input into Wii Remote motion for the sword
  swings. Another game needs its own motion profile, or none.
- `tools/tas/`: the TAS scripts are Black Knight's stages and missions.
- `region.cpp` and `releases.h` expect exactly three releases (the three columns of
  `game_addrs.inc`).
- The `BKR_*` environment variables and CMake options keep their names (debugging aids).
- README, `.recomp.json`, the release workflow and the packaging scripts describe Black Knight.
