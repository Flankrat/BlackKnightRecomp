#pragma once
// The game's recompiled code as a library of its own: built on the player's PC from their
// own disc (tools/build_game_dll.py; the launcher runs it, game_build.h), so the program
// holds no game code. Region_Select loads it when a release of its game is picked.
#include "ppc_context.h"
#include "../game.h"

#include <filesystem>
#include <string>

// Where the game's library is: <user dir>/game_code/<game id>.dll (.so on Linux)
std::filesystem::path GameDll_Path(const GameInfo& game);
// Loads it (once; again only for another game) and returns its releases' code tables
// (null-terminated); nullptr with a message if it is missing or unusable.
const PPCRegionCode* const* GameDll_Load(const GameInfo& game, std::string& error);
// Whether this game's loaded library was made from other build scripts, recipes or runtime
// headers than this program (tools/code_stamp.py): it still runs, and the launcher offers to
// build it again. False when it isn't loaded or this program was built without stamps.
bool GameDll_Outdated(const GameInfo& game);
// The call counters of the library in use (PPC_CALL_COUNTS of them), or nullptr when it
// wasn't built with tools/build_game_dll.py --call-counts (the TAS "calls" command)
uint32_t* GameDll_CallCounts();
// The game's own icon next to its library (game_code/<game>.ico or .png, ext ".ico"/".png",
// made from the disc when its code was built), for the game being played or a one-game
// program's game; empty when there is none
std::filesystem::path GameDll_IconPath(const char* ext);
