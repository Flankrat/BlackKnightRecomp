#pragma once
// Real Wii Remotes, for players whose controller type is "Real Wii Remote" (config.ini
// controllerN = realwiiremote). Connected from Options > Controllers (Pair Up / Refresh /
// Continuous Scanning, platform/bluetooth.h), paired in the system's Bluetooth settings or
// through a Mayflash DolphinBar (mode 4), a remote is a HID device the engine opens and sets
// up like a Wii:
// LEDs, IR camera, Nunchuk, continuous reports. The Wii Remote replacement
// (wpad_hle.cpp) then hands the game its samples instead of emulated ones.
// The n-th player set to Real Wii Remote gets the n-th remote found.
#include <cstdint>
#include <string>

enum class RealExt { None, Nunchuk, Classic, Other };

bool WiimoteReal_IsConnected(int chan);       // ready and assigned to this player
RealExt WiimoteReal_Extension(int chan);
// Fills a WPADStatus (+ Nunchuk fields) at guest address st, accelerations in counts of
// `gravityUnit` per 1 g (what WPADGetAccGravityUnit reports).
void WiimoteReal_FillStatus(int chan, uint32_t st, int gravityUnit);
void WiimoteReal_SetRumble(int chan, bool on);
int WiimoteReal_Count();                       // remotes connected and set up
// The remote of a player set to Real Wii Remote: battery in percent, -1 when none is connected
int WiimoteReal_Battery(int chan);

// The hub: it never opens remotes itself (the game it plays does; one program at a time may
// drive a remote), and shows what that game reports about them (hub_link.h)
void WiimoteReal_SetHubMode();
void WiimoteReal_SetReported(int chan, int battery, int ext);   // battery -1: none connected

// Connecting remotes over Bluetooth from the program, as Dolphin's buttons: a scan on a worker
// thread (no-op while one runs). pair: Pair Up (pairs for good where possible), else Refresh.
void WiimoteReal_Scan(bool pair);
bool WiimoteReal_Scanning();
std::string WiimoteReal_ScanMessage();         // what the last scan did ("" before the first)
