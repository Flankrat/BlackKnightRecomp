// Input devices for the controller mappings (devices.h).
#include "devices.h"
#include "gamepad.h"
#include "../platform/input.h"
#include "../platform/window.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <format>
#include <mutex>

namespace
{
// A PC controller's inputs: its buttons (PAD_* bits, XInput layout), then stick halves and
// triggers, read from PadState
struct PadButton { const char* name; uint16_t bit; };
const PadButton kPadButtons[] = {
    { "A", PAD_A }, { "B", PAD_B }, { "X", PAD_X }, { "Y", PAD_Y }, { "LB", PAD_LB }, { "RB", PAD_RB },
    { "Back", PAD_BACK }, { "Start", PAD_START }, { "LS", PAD_LTHUMB }, { "RS", PAD_RTHUMB },
    { "Up", PAD_DPAD_UP }, { "Down", PAD_DPAD_DOWN }, { "Left", PAD_DPAD_LEFT }, { "Right", PAD_DPAD_RIGHT },
    { "Home", PAD_HOME },
};
const char* const kPadAxes[] = { "Left X-", "Left X+", "Left Y-", "Left Y+", "Right X-", "Right X+",
                                 "Right Y-", "Right Y+", "LT", "RT" };

std::mutex s_mutex;
PadState s_pad[4];
bool s_padOn[4] = {};
std::atomic<bool> s_launcherFocused{ false };

// "Pad 3" -> 2, else -1
int PadSlot(const std::string& device)
{
    if (device.size() == 5 && device.compare(0, 4, "Pad ") == 0 && device[4] >= '1' && device[4] <= '4') return device[4] - '1';
    return -1;
}

float Axis(int16_t v, bool positive)
{
    float f = v / 32767.0f;
    return std::clamp(positive ? f : -f, 0.0f, 1.0f);
}

float PadValue(const PadState& p, const std::string& input)
{
    for (const PadButton& b : kPadButtons)
        if (input == b.name) return (p.buttons & b.bit) ? 1.0f : 0.0f;
    if (input == "Left X-") return Axis(p.lx, false);
    if (input == "Left X+") return Axis(p.lx, true);
    if (input == "Left Y-") return Axis(p.ly, false);
    if (input == "Left Y+") return Axis(p.ly, true);
    if (input == "Right X-") return Axis(p.rx, false);
    if (input == "Right X+") return Axis(p.rx, true);
    if (input == "Right Y-") return Axis(p.ry, false);
    if (input == "Right Y+") return Axis(p.ry, true);
    if (input == "LT") return p.lt / 255.0f;
    if (input == "RT") return p.rt / 255.0f;
    return 0.0f;
}

bool KeyboardActive() { return Window_Focused() || s_launcherFocused; }

// the keyboard's inputs: letters, digits and the named keys of config.ini [Keyboard]
const std::vector<std::string>& KeyNames()
{
    static std::vector<std::string> names = [] {
        std::vector<std::string> v;
        for (char c = 'A'; c <= 'Z'; c++) v.push_back(std::string(1, c));
        for (char c = '0'; c <= '9'; c++) v.push_back(std::string(1, c));
        for (int vk = 1; vk < 256; vk++)
        {
            std::string n = Gamepad_KeyName(vk);
            if (n != "NONE" && n.size() > 1) v.push_back(n);
        }
        return v;
    }();
    return names;
}

// detection: the values when every input had been let go, and whether that happened yet
bool s_detectArmed = false;
}   // namespace

void Devices_Update()
{
    std::lock_guard lk(s_mutex);
    for (int i = 0; i < 4; i++)
    {
        PadState st;
        s_padOn[i] = Pad_Read(i, st);
        s_pad[i] = s_padOn[i] ? st : PadState{};
    }
}

std::vector<std::string> Devices_List()
{
    std::vector<std::string> out;
    std::lock_guard lk(s_mutex);
    for (int i = 0; i < 4; i++)
        if (s_padOn[i]) out.push_back(std::format("Pad {}", i + 1));
    out.push_back("Keyboard");
    return out;
}

std::vector<std::string> Devices_Inputs(const std::string& device)
{
    std::vector<std::string> out;
    if (PadSlot(device) >= 0)
    {
        for (const PadButton& b : kPadButtons) out.push_back(b.name);
        for (const char* a : kPadAxes) out.push_back(a);
    }
    else if (device == "Keyboard")
        out = KeyNames();
    return out;
}

float Devices_Read(const std::string& device, const std::string& input)
{
    int slot = PadSlot(device);
    if (slot >= 0)
    {
        std::lock_guard lk(s_mutex);
        return s_padOn[slot] ? PadValue(s_pad[slot], input) : 0.0f;
    }
    if (device == "Keyboard" && KeyboardActive())
    {
        int vk = Gamepad_KeyCode(input);
        return vk && Key_Down(vk) ? 1.0f : 0.0f;
    }
    return 0.0f;
}

std::string Devices_Describe(const std::string& device)
{
    int slot = PadSlot(device);
    if (slot >= 0) return device + (Pad_PlayStation(slot) ? ": PlayStation controller" : ": controller");
    if (device == "Keyboard") return "Keyboard and mouse";
    return device;
}

void Devices_SetLauncherFocused(bool focused) { s_launcherFocused = focused; }

void Devices_DetectStart() { s_detectArmed = false; }

bool Devices_DetectPoll(std::string& device, std::string& input)
{
    Devices_Update();
    // the strongest input now (sticks resting a little off centre don't count: past halfway)
    std::string bestDev, bestIn;
    float best = 0.0f, any = 0.0f;
    for (const std::string& d : Devices_List())
        for (const std::string& in : Devices_Inputs(d))
        {
            float v = Devices_Read(d, in);
            any = std::max(any, v);
            if (v > best) { best = v; bestDev = d; bestIn = in; }
        }
    // first everything has to be let go (the button or click that started detecting)
    if (!s_detectArmed)
    {
        s_detectArmed = any < 0.3f;
        return false;
    }
    if (best < 0.5f) return false;
    device = bestDev;
    input = bestIn;
    return true;
}
