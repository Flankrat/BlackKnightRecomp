// Controllers on Android (platform/input.h): the app reads them (Android's InputDevice
// gamepads, and its on-screen controls) and gives their state to NativeLibrary.setPad; the
// game's input code (input/gamepad.cpp) reads it here as on the other platforms.
#include "android.h"
#include "../input.h"

#include <mutex>

namespace
{
std::mutex s_lock;
PadState s_pads[4];
bool s_connected[4] = {};
}   // namespace

void Android_SetPad(int index, bool connected, uint16_t buttons, int16_t lx, int16_t ly, int16_t rx, int16_t ry, uint8_t lt,
                    uint8_t rt)
{
    if (index < 0 || index >= 4) return;
    std::lock_guard lk(s_lock);
    s_connected[index] = connected;
    s_pads[index] = { buttons, lx, ly, rx, ry, lt, rt };
}

bool Pad_Read(int index, PadState& out)
{
    if (index < 0 || index >= 4) return false;
    std::lock_guard lk(s_lock);
    out = s_pads[index];
    return s_connected[index];
}

void Pad_SetRumble(int, uint16_t, uint16_t) {}    // (the app's vibration: later)
bool Pad_PlayStation(int) { return false; }
bool Key_Down(int) { return false; }               // (keyboards: through the app, later)
