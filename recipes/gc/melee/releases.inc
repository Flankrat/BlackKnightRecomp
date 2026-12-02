// The releases of Super Smash Bros. Melee (included in namespace game_melee by the CMake-generated
// game_registry.cpp; TitleId, Info and the types come from there and releases.h). The order is
// the column order of game_addrs.inc: the reference release first. Made by tools/new_game.py.

// every installed file of each release (tools/gen_file_manifest.py)
namespace
{
constexpr KnownFile kFilesGALE01[] = {
#include "files_gale01.inc"
};
}   // namespace

//  game ID, name, title ID, then the system settings of a console of that region
//  (area, model, code, video, game, country; a GameCube game doesn't read them), the file
//  manifest and the game
const GameRelease Releases[] = {
    { "GALE01", "USA", TitleId("GALE"), "USA", "RVL-001(USA)", "LU", "NTSC", "US", 0x31,
      kFilesGALE01, std::size(kFilesGALE01), &Info },
};
