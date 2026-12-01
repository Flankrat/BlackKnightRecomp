// The releases of Super Paper Mario (included in namespace game_superpapermario by the
// CMake-generated game_registry.cpp; TitleId, Info and the types come from there and
// releases.h). The order is the column order of game_addrs.inc: the reference release first.
// USA only for now. The file manifest (tools/gen_file_manifest.py) comes once the disc is
// installed; until then the installer takes any R8PE01 disc and checks nothing.

//  game ID, name, title ID, then the system settings of a console of that region
//  (area, model, code, video, game, country), the file manifest and the game
const GameRelease Releases[] = {
    { "R8PE01", "USA", TitleId("R8PE"), "USA", "RVL-001(USA)", "LU", "NTSC", "US", 0x31,
      nullptr, 0, &Info },
};
