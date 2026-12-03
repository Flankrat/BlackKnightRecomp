#pragma once
// The launcher's "Build the game's code" (PPC_HOST_DLL builds): runs tools/build_game_code.py
// with the Python shipped next to the program (the build kit, tools/stage_build_kit.py), which
// makes the game's code from the installed disc and compiles it into the library
// runtime/cpu/game_dll.cpp loads. Watched from the launcher's frame loop.
#include "../game.h"

#include <cstdint>
#include <filesystem>
#include <string>

struct GameBuildState
{
    bool running = false;
    int step = 0, steps = 2;          // 1: reading the game's code, 2: compiling it
    uint32_t done = 0, total = 0;     // files compiled (0 0 while there is no count)
    std::string text;                 // what it is doing
    bool finished = false;            // it just ended (once; then ok and message say how)
    bool ok = false;
    std::string message;
};

// Whether this program can build the game's code here: its kit (Python and the scripts) is
// next to it, or, for a development build, the source folder it was built from with a Python
// on the PATH. why says what's missing.
bool GameBuild_Available(std::string& why);
// Starts building the game's code (the library GameDll_Path names).
bool GameBuild_Start(const GameInfo& game, std::string& error);
// The build's state; call it every frame while it runs.
GameBuildState GameBuild_Poll();
// Stops it (and the compilers it started).
void GameBuild_Cancel();
// The build's log (its scripts' output)
std::filesystem::path GameBuild_Log(const GameInfo& game);
