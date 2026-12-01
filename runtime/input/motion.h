#pragma once
#include <cstdint>

// Synthesises Wii Remote + Nunchuk samples from the host gamepad.
void Motion_Step(int chan, float dt);
void Motion_FillStatus(int chan, uint32_t guestStatus, bool connected);
int Motion_GravityUnit(uint32_t type);
// The game is played with the remote held sideways and no Nunchuk (motion profile "sideways").
bool Motion_Sideways();
