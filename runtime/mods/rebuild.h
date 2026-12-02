#pragma once
// The Mods tab's Rebuild: builds the game again with the code mods that are on, from the
// source and build folders this program was made from (app_info.h), and puts the new
// program in place of this one. tools/rebuild.py does the work, in a window of its own
// (Windows; on Linux in the background, logged to rebuild.log): it waits for this program
// to end, runs tools/build_generated.py --mod <each mod>, builds, copies the new program
// over this one, writes the outcome to rebuild_status.txt and starts the program again.
#include <filesystem>
#include <string>
#include <vector>

// Whether this program can be rebuilt on this PC: its source folder (with tools/rebuild.py)
// and build folder are here and Python is installed. Else false with why.
bool Rebuild_Available(std::string& why);

// Starts the rebuild of game (its recipe folder, GameInfo::id) with these mod folders, in
// load order (none: built without code mods). The caller ends the program right after. False
// with error if it can't start.
bool Rebuild_Start(const std::string& game, const std::vector<std::filesystem::path>& mods, std::string& error);

// The last rebuild's outcome, once (the status file is removed when read): "" when there is
// none; ok says whether it worked.
std::string Rebuild_TakeStatus(bool& ok);
