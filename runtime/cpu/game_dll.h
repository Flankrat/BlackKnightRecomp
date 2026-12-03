#pragma once
// The game's recompiled code as a library of its own (PPC_HOST_DLL builds): built on the
// player's PC from their own disc (tools/build_game_dll.py), so the published program holds
// no game code. Region_Select loads it when a release of its game is picked.
#include "ppc_context.h"
#include "../game.h"

#include <filesystem>
#include <string>

// Where the game's library is: <user dir>/game_code/<game id>.dll (.so on Linux)
std::filesystem::path GameDll_Path(const GameInfo& game);
// Loads it (once; again only for another game) and returns its releases' code tables
// (null-terminated); nullptr with a message if it is missing or unusable.
const PPCRegionCode* const* GameDll_Load(const GameInfo& game, std::string& error);
