#pragma once
// Experimental games: GameCube and Wii games without a recipe built into this exe.
//
// The hub plays any GameCube or Wii disc the player installs. A disc whose release isn't
// built in (install/releases.h) is installed into a game folder of its own like the others,
// games/<folder>/game/<game ID>/, and found there each start: this file makes a GameInfo and
// a GameRelease for it from the disc's header, so the launcher lists it and Release_Find
// finds it. Building its code (the launcher's "Build", tools/build_game_code.py --new-game)
// first makes its recipe on the player's PC, games/<folder>/recipe/ (tools/new_game.py
// --local), then builds it like any game's. Nobody has checked such a recipe, so the game
// may not run or may crash: the launcher calls it experimental, and its crash reports carry
// the recipe so the player can send it to us ("Report this game").
#include <cstddef>
#include <filesystem>
#include <string>

struct GameInfo;
struct GameRelease;

// What a disc's header says (sys/boot.bin of an installed game)
struct DiscHeader
{
    std::string gameId;    // RMCE01
    std::string console;   // "gc" or "wii"
    std::string title;     // the header's game name, UTF-8
};
// Reads an installed game's sys/boot.bin; false if there is none or it isn't a GameCube or
// Wii disc header
bool LocalGames_ReadHeader(const std::filesystem::path& data, DiscHeader& out);

// The recipe name an experimental game gets (tools/new_game.py --local uses the same): "x"
// and its game ID's first four characters, lower-case ("xrmce"); its code library is
// game_code/<name>.dll
std::string LocalGames_RecipeName(const std::string& gameId);
// The folder a new install of an experimental game goes in, games/<folder>/: its title in
// CamelCase ("MarioKartWii"); with the game ID's first four characters added when that
// folder already holds another game ("MarioKartWii_RMCP")
std::string LocalGames_FolderFor(const DiscHeader& disc);

// The experimental games installed in the hub, in folder order. Found the first time any of
// these (or Game_Count, Release_Count, Release_Find) is used; LocalGames_Rescan finds the
// ones installed since. Entries are never removed while the program runs, so pointers to
// them stay valid.
size_t LocalGames_Count();
const GameInfo* LocalGames_Game(size_t i);
const GameRelease* LocalGames_Release(size_t i);
void LocalGames_Rescan();
// Where the hub's games/ folder is (the program sets it at start: Platform_UserDir). Without
// it there are no experimental games (the tools that share this code, a one-game program).
void LocalGames_SetHubDir(const std::filesystem::path& dir);
// Its recipe, made on this PC: games/<folder>/recipe/ (may not exist yet)
std::filesystem::path LocalGames_RecipeDir(const GameInfo& game);
