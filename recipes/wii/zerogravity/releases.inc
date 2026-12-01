// The releases of Sonic Riders: Zero Gravity (included in namespace game_zerogravity by the
// CMake-generated game_registry.cpp; TitleId, Info and the types come from there and
// releases.h). The order is the column order of game_addrs.inc: the reference release first.
// The file manifests are not known until the disc is dumped (tools/gen_file_manifest.py),
// so they are empty: the install checks then only look at sys/boot.bin's game ID.

//  game ID, name, title ID, then the system settings of a console of that region
//  (area, model, code, video, game, country), the file manifest and the game
const GameRelease Releases[] = {
    { "RS9E8P", "USA", TitleId("RS9E"), "USA", "RVL-001(USA)", "LU", "NTSC", "US", 0x31, nullptr, 0, &Info },
    { "RS9P8P", "Europe", TitleId("RS9P"), "EUR", "RVL-001(EUR)", "LEH", "PAL", "EU", 0x6E, nullptr, 0, &Info },
};
