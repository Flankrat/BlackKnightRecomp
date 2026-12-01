#pragma once
// Gecko codes in the running game (gecko.cpp): loaded from gecko/<game ID>.ini, .txt or
// .gct next to the program, run at the start of every frame.
#include <string>

// Loads the codes for the installed release (dataDir: its install, for main.dol's code
// sections). Without code files nothing runs.
void Gecko_Init(const std::string& gameId, const std::string& dataDir);
// Runs every enabled code once; called by the VI at the start of each frame.
void Gecko_RunFrame();
