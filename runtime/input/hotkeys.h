// Hotkeys, as Dolphin's Hotkey Settings: program actions (fullscreen, stop, pause, a
// screenshot) bound to keys, buttons or combinations ("Pad 1:Back & Pad 1:Start") in
// the same mapping window as the controllers (Options > Hotkey Settings, mapping.h). Read by a
// small thread while a game runs, so they also work while the game is paused.
#pragma once

#include <filesystem>
#include <string>

struct ControllerKind;

// The hotkeys as a mapping kind (one "port"; always in use, the keyboard by default)
const ControllerKind& Hotkeys_Kind();

// Starts reading them for this game (its ID names its screenshots). Not while input is
// scripted (TAS): a key on the desk mustn't change a reproducible run.
void Hotkeys_Start(const std::string& gameId);

// A screenshot of the next frame (the hub's Emulation > Take Screenshot)
void Hotkeys_RequestScreenshot();

// The renderer, once per presented frame: whether a screenshot was asked for since the last
// one, and where it goes (<game folder>/screenshots/<game ID>_<date>_<time>.png)
bool Hotkeys_TakeScreenshot(std::filesystem::path& out);
