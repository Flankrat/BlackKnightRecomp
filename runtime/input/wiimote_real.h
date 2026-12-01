#pragma once
// Real Wii Remotes, for players whose controller type is "Real Wii Remote" (config.ini
// controllerN = realwiiremote). Paired over the PC's Bluetooth or through a Mayflash
// DolphinBar (mode 4), a remote is a HID device the engine opens and sets up like a Wii:
// LEDs, IR camera, Nunchuk, continuous reports. The Wii Remote replacement
// (wpad_hle.cpp) then hands the game its samples instead of emulated ones.
// The n-th player set to Real Wii Remote gets the n-th remote found.
#include <cstdint>

enum class RealExt { None, Nunchuk, Other };

bool WiimoteReal_IsConnected(int chan);       // ready and assigned to this player
RealExt WiimoteReal_Extension(int chan);
// Fills a WPADStatus (+ Nunchuk fields) at guest address st, accelerations in counts of
// `gravityUnit` per 1 g (what WPADGetAccGravityUnit reports).
void WiimoteReal_FillStatus(int chan, uint32_t st, int gravityUnit);
void WiimoteReal_SetRumble(int chan, bool on);
int WiimoteReal_Count();                       // remotes connected and set up
