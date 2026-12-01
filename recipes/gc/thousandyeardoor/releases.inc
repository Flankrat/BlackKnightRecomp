// The releases of Paper Mario: The Thousand-Year Door (included in namespace
// game_thousandyeardoor by the CMake-generated game_registry.cpp; TitleId, Info and the types
// come from there and releases.h). The order is the column order of game_addrs.inc: the
// reference release first. USA only for now. The file manifest (tools/gen_file_manifest.py)
// comes once the disc is installed; until then the installer takes any G8ME01 disc.

//  game ID, name, title ID, then the system settings of a console of that region
//  (area, model, code, video, game, country; a GameCube game doesn't read them), the file
//  manifest and the game
const GameRelease Releases[] = {
    { "G8ME01", "USA", TitleId("G8ME"), "USA", "RVL-001(USA)", "LU", "NTSC", "US", 0x31,
      nullptr, 0, &Info },
};
