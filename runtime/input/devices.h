// The input devices that controller mappings read, as Dolphin's ControllerInterface: each PC
// controller in a player slot ("Pad 1" .. "Pad 4", platform/input.h), and the keyboard with
// the mouse buttons ("Keyboard"). Every device has named inputs, each read as 0..1: a button,
// one half of a stick axis ("Left X+", "Left X-"), a trigger. A mapping (input/gc_mapping.h)
// says which of them drive each button and stick of an emulated controller.
#pragma once

#include <string>
#include <vector>

// The devices connected now (the keyboard always)
std::vector<std::string> Devices_List();
// A device's inputs, in the order the mapping window lists them
std::vector<std::string> Devices_Inputs(const std::string& device);
// An input's value now, 0..1 (0 for a device or input that isn't there)
float Devices_Read(const std::string& device, const std::string& input);
// The device's name to show ("Pad 1: DualSense Wireless Controller")
std::string Devices_Describe(const std::string& device);

// Reads every device once (call before a batch of Devices_Read: each read then uses this
// snapshot rather than asking the controller again)
void Devices_Update();

// The keyboard counts only while one of our windows is in front: the game's
// (Window_Focused), or the launcher's while it shows the mapping window (set by the launcher)
void Devices_SetLauncherFocused(bool focused);

// Detecting an input for a binding (the mapping window's "press a button"): Start, then Poll
// every frame until it returns true with the first input pressed past halfway after every
// input had been let go (so the click or button that started it doesn't count)
void Devices_DetectStart();
bool Devices_DetectPoll(std::string& device, std::string& input);
