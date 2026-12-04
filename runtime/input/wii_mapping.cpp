// Wii Remote mappings (wii_mapping.h): the remote's controls, its defaults, and what a
// mapped remote does.
#include "wii_mapping.h"
#include "mapping.h"
#include "devices.h"

namespace
{
// WPAD button bits (as motion.cpp)
enum : uint16_t
{
    WPB_LEFT = 0x0001, WPB_RIGHT = 0x0002, WPB_DOWN = 0x0004, WPB_UP = 0x0008, WPB_PLUS = 0x0010,
    WPB_TWO = 0x0100, WPB_ONE = 0x0200, WPB_B = 0x0400, WPB_A = 0x0800, WPB_MINUS = 0x1000,
    WPB_Z = 0x2000, WPB_C = 0x4000, WPB_HOME = 0x8000,
};

// A PC controller laid out as the built-in controls (motion.cpp: A B, RB = Z, LB = C, Start +,
// Back -, stick clicks 1 / 2, left stick = Nunchuk, right stick = pointer and tilt, Y shakes
// the Nunchuk); the keyboard as Dolphin's keyboard defaults for an emulated Wii Remote
// (clicks for A / B, 1 2, Q -, E +, Enter Home, arrows, WASD Nunchuk stick, Ctrl C, Shift Z)
void Defaults(Mapping& m, int)
{
    const ControllerKind& k = Wiimote_Kind();
    auto set = [&](const char* key, const char* input) { m.bind[Mapping_Control(k, key)] = { input }; };
    if (m.device == "Keyboard")
    {
        set("a", "MOUSE1");
        set("b", "MOUSE2");
        set("one", "1");
        set("two", "2");
        set("minus", "Q");
        set("plus", "E");
        set("home", "ENTER");
        set("dpad_up", "UP");
        set("dpad_down", "DOWN");
        set("dpad_left", "LEFT");
        set("dpad_right", "RIGHT");
        set("shake", "MOUSE3");
        set("nun_up", "W");
        set("nun_down", "S");
        set("nun_left", "A");
        set("nun_right", "D");
        set("nun_c", "LCTRL");
        set("nun_z", "LSHIFT");
        return;
    }
    set("a", "A");
    set("b", "B");
    set("one", "LS");
    set("two", "RS");
    set("minus", "Back");
    set("plus", "Start");
    set("home", "Home");
    set("dpad_up", "Up");
    set("dpad_down", "Down");
    set("dpad_left", "Left");
    set("dpad_right", "Right");
    set("point_up", "Right Y+");
    set("point_down", "Right Y-");
    set("point_left", "Right X-");
    set("point_right", "Right X+");
    set("tilt_forward", "Right Y-");
    set("tilt_backward", "Right Y+");
    set("tilt_left", "Right X-");
    set("tilt_right", "Right X+");
    set("swing_left", "X");
    set("swing_forward", "RT");
    set("swing_backward", "LT");
    set("nun_up", "Left Y+");
    set("nun_down", "Left Y-");
    set("nun_left", "Left X-");
    set("nun_right", "Left X+");
    set("nun_c", "LB");
    set("nun_z", "RB");
    set("nun_shake", "Y");
}
}   // namespace

const ControllerKind& Wiimote_Kind()
{
    static const ControllerKind k = {
        "Wiimote",
        "Wii Remote",
        {
            { "A", "a", "Buttons" }, { "B", "b", "Buttons" }, { "1", "one", "Buttons" }, { "2", "two", "Buttons" },
            { "-", "minus", "Buttons" }, { "+", "plus", "Buttons" }, { "Home", "home", "Buttons" },
            { "Up", "dpad_up", "D-Pad" }, { "Down", "dpad_down", "D-Pad" }, { "Left", "dpad_left", "D-Pad" },
            { "Right", "dpad_right", "D-Pad" },
            { "Up", "point_up", "Point" }, { "Down", "point_down", "Point" }, { "Left", "point_left", "Point" },
            { "Right", "point_right", "Point" },
            { "Forward", "tilt_forward", "Tilt" }, { "Backward", "tilt_backward", "Tilt" }, { "Left", "tilt_left", "Tilt" },
            { "Right", "tilt_right", "Tilt" },
            { "Up", "swing_up", "Swing" }, { "Down", "swing_down", "Swing" }, { "Left", "swing_left", "Swing" },
            { "Right", "swing_right", "Swing" }, { "Forward", "swing_forward", "Swing" },
            { "Backward", "swing_backward", "Swing" },
            { "Shake", "shake", "Shake" },
            { "Up", "nun_up", "Nunchuk Stick" }, { "Down", "nun_down", "Nunchuk Stick" },
            { "Left", "nun_left", "Nunchuk Stick" }, { "Right", "nun_right", "Nunchuk Stick" },
            { "C", "nun_c", "Nunchuk" }, { "Z", "nun_z", "Nunchuk" }, { "Shake", "nun_shake", "Nunchuk" },
        },
        {
            { "point_speed", "Speed", 100, 20, 300, "Point", "%d%%" },
            { "tilt_max", "Most tilt", 85, 10, 90, "Tilt", "%d deg" },
            { "nun_dead_zone", "Dead zone", 15, 0, 50, "Nunchuk Stick", "%d%%" },
            // what is plugged into the remote (classic_mapping.h WiiExtChoice); Auto: a Nunchuk,
            // or nothing in games played with the remote held sideways
            { "extension", "Extension", 0, 0, 3, "", "", "Auto (by game)\0Nunchuk\0Classic Controller\0None\0\0" },
        },
        { { "Buttons", "D-Pad", "Shake" }, { "Point", "Tilt" }, { "Swing", "Nunchuk Stick", "Nunchuk" } },
        Defaults,
    };
    return k;
}

bool WiiMapping_Read(int chan, WiiMapped& out)
{
    const ControllerKind& k = Wiimote_Kind();
    const Mapping& m = Mapping_InUse(k, chan);
    if (!m.custom || !Mapping_InputActive()) return false;
    Devices_Update();
    out = WiiMapped{};
    struct Btn { const char* key; uint16_t bit; };
    static const Btn kButtons[] = {
        { "a", WPB_A }, { "b", WPB_B }, { "one", WPB_ONE }, { "two", WPB_TWO }, { "minus", WPB_MINUS },
        { "plus", WPB_PLUS }, { "home", WPB_HOME }, { "dpad_up", WPB_UP }, { "dpad_down", WPB_DOWN },
        { "dpad_left", WPB_LEFT }, { "dpad_right", WPB_RIGHT }, { "nun_c", WPB_C }, { "nun_z", WPB_Z },
    };
    for (const Btn& b : kButtons)
        if (Mapping_Value(k, m, b.key) > 0.5f) out.buttons |= b.bit;
    auto v = [&](const char* key) { return Mapping_Value(k, m, key); };
    Mapping_Stick(k, m, "Nunchuk Stick", Mapping_Setting(k, m, "nun_dead_zone"), out.nunX, out.nunY);
    Mapping_Stick(k, m, "Point", 10, out.pointX, out.pointY);
    out.tiltX = v("tilt_right") - v("tilt_left");
    out.tiltY = v("tilt_forward") - v("tilt_backward");
    out.swingX = v("swing_right") - v("swing_left");
    out.swingY = v("swing_forward") - v("swing_backward");
    out.swingZ = v("swing_up") - v("swing_down");
    out.shake = v("shake") > 0.5f;
    out.nunShake = v("nun_shake") > 0.5f;
    out.pointSpeed = Mapping_Setting(k, m, "point_speed");
    out.tiltMax = Mapping_Setting(k, m, "tilt_max");
    return true;
}
