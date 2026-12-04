// GameCube controller mappings, as Dolphin's "Standard Controller" configuration: for each of
// the four ports, which device inputs (devices.h) drive each GameCube button, stick and
// trigger. A port without its own mapping keeps the built-in one (input/pad_status.cpp with
// the [Input] / [Keyboard] bindings), so nothing changes until the player maps a port.
// Kept in <hub>/controllers/GCPad<N>.ini; named profiles in <hub>/profiles/GCPad/<name>.ini.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

// The GameCube controller's controls, by group, in the mapping window's order
enum class GcControl : int
{
    A, B, X, Y, Z, Start,                               // Buttons
    Up, Down, Left, Right,                              // D-Pad
    MainUp, MainDown, MainLeft, MainRight,              // Main Stick
    CUp, CDown, CLeft, CRight,                          // C-Stick
    L, R, LAnalog, RAnalog,                             // Triggers
    Count
};

struct GcMapping
{
    bool custom = false;                                // this port uses this mapping
    std::vector<std::string> bind[(int)GcControl::Count];   // "Device:Input" each, any of them drives it
    int mainDeadZone = 15, cDeadZone = 15;              // percent of the stick's travel
    int triggerClick = 90;                              // analog L/R past this percent also press L/R
};

const char* GcControl_Name(GcControl c);    // "A", "Up", "L-Analog", ...
const char* GcControl_Group(GcControl c);   // "Buttons", "D-Pad", "Main Stick", "C-Stick", "Triggers"

// A port's mapping (port 0-3), loaded from its file the first time
GcMapping& GcMapping_Port(int port);
// Saves a port's mapping to its file
bool GcMapping_Save(int port);
// The default mapping for a port: its own PC controller ("Pad <port+1>") laid out as the
// built-in one (A/B/X/Y, Start, RB = Z, sticks, triggers, D-pad), keyboard unbound
GcMapping GcMapping_Default(int port);

// Profiles: saved copies of a mapping, by name
std::vector<std::string> GcMapping_Profiles();
bool GcMapping_SaveProfile(int port, const std::string& name);
bool GcMapping_LoadProfile(int port, const std::string& name);

// The live value of one control (0..1) and the sticks as the game would get them (-1..1)
float GcMapping_Value(const GcMapping& m, GcControl c);
void GcMapping_Stick(const GcMapping& m, bool cStick, float& x, float& y);

// A port that has its own mapping: fills its PADStatus (12 bytes, pad_status.h) from it and
// returns true; false: the built-in mapping applies
bool GcMapping_Fill(int port, uint8_t out[12]);
// What the game's controller reads use (PADRead, the serial interface): GcMapping_Fill, except
// while input is scripted (TAS, input scripts: the built-in mapping, reproducible) or the
// settings overlay has the controller
bool GcMapping_Override(int port, uint8_t out[12]);
// Whether a controller is plugged into the port: a mapped port always is (as Dolphin's
// Standard Controller; it may be played on the keyboard), else when its PC controller is there
bool GcMapping_PortConnected(int port);
