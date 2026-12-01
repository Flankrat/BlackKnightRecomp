// The releases of Sonic Riders: Zero Gravity (included in namespace game_zerogravity by the
// CMake-generated game_registry.cpp; TitleId, Info and the types come from there and
// releases.h). The order is the column order of game_addrs.inc: the reference release first.
// USA only for now: the European release (RS9P8P; "EUR", "RVL-001(EUR)", "LEH", "PAL", "EU",
// 0x6E) comes back when a European disc is dumped and its file manifest made.

// every installed file of each release (tools/gen_file_manifest.py)
namespace
{
constexpr KnownFile kFilesRS9E8P[] = {
#include "files_rs9e8p.inc"
};
}   // namespace

//  game ID, name, title ID, then the system settings of a console of that region
//  (area, model, code, video, game, country), the file manifest and the game
const GameRelease Releases[] = {
    { "RS9E8P", "USA", TitleId("RS9E"), "USA", "RVL-001(USA)", "LU", "NTSC", "US", 0x31,
      kFilesRS9E8P, std::size(kFilesRS9E8P), &Info },
};
