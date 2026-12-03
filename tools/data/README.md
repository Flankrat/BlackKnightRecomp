# tools/data

Data files the scripts read. The build kit next to the published program includes them
(`tools/stage_build_kit.py`).

## totaldb.dsy

Dolphin's signature database: hashes of the GameCube/Wii SDK's functions with their names.
`tools/sigdb.py` uses it to name a game's SDK functions. `tools/new_game.py` uses it to find
the addresses the runtime needs, including on a player's PC for an experimental game
(`--local`, which never downloads anything). It holds names and hashes only, no game code.

- Source: the Dolphin emulator, `Data/Sys/totaldb.dsy` at commit
  `b4b80e1be97781ceb5f7581abd854588252e867c` (unchanged there since November 2017):
  https://github.com/dolphin-emu/dolphin/blob/b4b80e1be97781ceb5f7581abd854588252e867c/Data/Sys/totaldb.dsy
- SHA-256: `09fb4a167946dbdfee5890c0f027e40b3eacbb6cc5ee9184adeb9d1a81c2c0aa`
- Licence: Dolphin is GPL-2.0-or-later, so this file is used here under GPL-2.0, this
  project's licence (`LICENSE`). Copyright the Dolphin Emulator Project.
