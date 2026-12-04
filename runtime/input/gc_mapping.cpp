// GameCube controller mappings (gc_mapping.h).
#include "gc_mapping.h"
#include "devices.h"
#include "pad_status.h"
#include "gamepad.h"
#include "../ui/overlay.h"
#include "../log.h"
#include "../platform/platform.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <mutex>

namespace fs = std::filesystem;

namespace
{
// each control: its name in the window, its key in the file, its group
struct ControlInfo { const char* name; const char* key; const char* group; };
const ControlInfo kControls[(int)GcControl::Count] = {
    { "A", "a", "Buttons" }, { "B", "b", "Buttons" }, { "X", "x", "Buttons" }, { "Y", "y", "Buttons" },
    { "Z", "z", "Buttons" }, { "Start", "start", "Buttons" },
    { "Up", "dpad_up", "D-Pad" }, { "Down", "dpad_down", "D-Pad" }, { "Left", "dpad_left", "D-Pad" },
    { "Right", "dpad_right", "D-Pad" },
    { "Up", "main_up", "Main Stick" }, { "Down", "main_down", "Main Stick" }, { "Left", "main_left", "Main Stick" },
    { "Right", "main_right", "Main Stick" },
    { "Up", "c_up", "C-Stick" }, { "Down", "c_down", "C-Stick" }, { "Left", "c_left", "C-Stick" },
    { "Right", "c_right", "C-Stick" },
    { "L", "l", "Triggers" }, { "R", "r", "Triggers" }, { "L-Analog", "l_analog", "Triggers" },
    { "R-Analog", "r_analog", "Triggers" },
};

std::mutex s_mutex;
GcMapping s_port[4];
bool s_loaded[4] = {};

fs::path PortFile(int port) { return Platform_UserDir() / "controllers" / std::format("GCPad{}.ini", port + 1); }
fs::path ProfileDir() { return Platform_UserDir() / "profiles" / "GCPad"; }

std::string Trim(std::string s)
{
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++;
    return s.substr(i);
}

// "Pad 1:A | Keyboard:SPACE" <-> the list
std::vector<std::string> SplitBinds(const std::string& v)
{
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= v.size())
    {
        size_t bar = v.find('|', start);
        std::string one = Trim(v.substr(start, bar == std::string::npos ? std::string::npos : bar - start));
        if (!one.empty()) out.push_back(one);
        if (bar == std::string::npos) break;
        start = bar + 1;
    }
    return out;
}

std::string JoinBinds(const std::vector<std::string>& b)
{
    std::string s;
    for (const std::string& one : b) s += (s.empty() ? "" : " | ") + one;
    return s;
}

std::string Text(const GcMapping& m, const char* title)
{
    std::string s = std::format("; {} (Options > Controllers). Each control: inputs of the device below\n"
                                "; (or Device:Input of another one: Pad 1-4, Keyboard), alternatives separated by |,\n"
                                "; inputs held together joined with &.\n", title);
    s += std::format("custom = {}\ndevice = {}\nmain_dead_zone = {}\nc_dead_zone = {}\ntrigger_click = {}\n",
                     m.custom ? "true" : "false", m.device, m.mainDeadZone, m.cDeadZone, m.triggerClick);
    for (int i = 0; i < (int)GcControl::Count; i++) s += std::format("{} = {}\n", kControls[i].key, JoinBinds(m.bind[i]));
    return s;
}

bool Parse(const fs::path& file, GcMapping& m)
{
    std::ifstream f(file);
    if (!f) return false;
    std::string line;
    while (std::getline(f, line))
    {
        line = Trim(line);
        if (line.empty() || line[0] == ';') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = Trim(line.substr(0, eq)), val = Trim(line.substr(eq + 1));
        if (key == "custom") m.custom = val == "true" || val == "1";
        else if (key == "device") m.device = val;
        else if (key == "main_dead_zone") m.mainDeadZone = std::clamp(atoi(val.c_str()), 0, 90);
        else if (key == "c_dead_zone") m.cDeadZone = std::clamp(atoi(val.c_str()), 0, 90);
        else if (key == "trigger_click") m.triggerClick = std::clamp(atoi(val.c_str()), 10, 100);
        else
            for (int i = 0; i < (int)GcControl::Count; i++)
                if (key == kControls[i].key) m.bind[i] = SplitBinds(val);
    }
    return true;
}

bool Write(const fs::path& file, const std::string& text)
{
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    fs::path tmp = file;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f << text;
        if (!f) return false;
    }
    fs::rename(tmp, file, ec);   // (replaces the old file)
    if (ec) LOG_WARN("controllers: cannot save {}: {}", file.string(), ec.message());
    return !ec;
}

// a profile's file name: the name with characters a file name can't have left out
fs::path ProfileFile(const std::string& name)
{
    std::string safe;
    for (char c : name)
        if (!strchr("\\/:*?\"<>|", c)) safe += c;
    return ProfileDir() / (Trim(safe) + ".ini");
}

// a stick's two axes from its four directions, with a round dead zone (as Dolphin's)
void StickXY(const GcMapping& m, GcControl up, GcControl down, GcControl left, GcControl right, int deadZone, float& x,
             float& y)
{
    x = GcMapping_Value(m, right) - GcMapping_Value(m, left);
    y = GcMapping_Value(m, up) - GcMapping_Value(m, down);
    float mag = std::sqrt(x * x + y * y);
    float dz = deadZone / 100.0f;
    if (mag <= dz || mag == 0.0f)
    {
        x = y = 0.0f;
        return;
    }
    // what is past the dead zone, stretched back to the full range, at most a full circle
    float scale = std::min(1.0f, (mag - dz) / (1.0f - dz)) / mag;
    x *= scale;
    y *= scale;
}
}   // namespace

const char* GcControl_Name(GcControl c) { return kControls[(int)c].name; }
const char* GcControl_Group(GcControl c) { return kControls[(int)c].group; }

GcMapping GcMapping_Default(int port, const std::string& device)
{
    GcMapping m;
    m.device = device.empty() ? std::format("Pad {}", port + 1) : device;
    auto set = [&](GcControl c, const char* input) { m.bind[(int)c] = { input }; };
    if (m.device == "Keyboard")
    {
        // Dolphin's keyboard defaults for a GameCube controller (GCPadEmu LoadDefaults)
        set(GcControl::A, "X");
        set(GcControl::B, "Z");
        set(GcControl::X, "C");
        set(GcControl::Y, "S");
        set(GcControl::Z, "D");
        set(GcControl::Start, "ENTER");
        set(GcControl::Up, "T");
        set(GcControl::Down, "G");
        set(GcControl::Left, "F");
        set(GcControl::Right, "H");
        set(GcControl::MainUp, "UP");
        set(GcControl::MainDown, "DOWN");
        set(GcControl::MainLeft, "LEFT");
        set(GcControl::MainRight, "RIGHT");
        set(GcControl::CUp, "I");
        set(GcControl::CDown, "K");
        set(GcControl::CLeft, "J");
        set(GcControl::CRight, "L");
        set(GcControl::L, "Q");
        set(GcControl::R, "W");
        return m;
    }
    set(GcControl::A, "A");
    set(GcControl::B, "B");
    set(GcControl::X, "X");
    set(GcControl::Y, "Y");
    set(GcControl::Z, "RB");
    set(GcControl::Start, "Start");
    set(GcControl::Up, "Up");
    set(GcControl::Down, "Down");
    set(GcControl::Left, "Left");
    set(GcControl::Right, "Right");
    set(GcControl::MainUp, "Left Y+");
    set(GcControl::MainDown, "Left Y-");
    set(GcControl::MainLeft, "Left X-");
    set(GcControl::MainRight, "Left X+");
    set(GcControl::CUp, "Right Y+");
    set(GcControl::CDown, "Right Y-");
    set(GcControl::CLeft, "Right X-");
    set(GcControl::CRight, "Right X+");
    set(GcControl::LAnalog, "LT");
    set(GcControl::RAnalog, "RT");
    // (digital L/R: the analog triggers pressed past trigger_click, as the built-in mapping)
    return m;
}

GcMapping& GcMapping_Port(int port)
{
    port &= 3;
    std::lock_guard lk(s_mutex);
    if (!s_loaded[port])
    {
        s_loaded[port] = true;
        GcMapping m = GcMapping_Default(port);
        Parse(PortFile(port), m);
        if (m.device.empty()) m.device = std::format("Pad {}", port + 1);   // (a file without a device line)
        LOG_INFO("controllers: GameCube controller {} {}", port + 1, m.custom ? "has its own mapping" : "uses the built-in mapping");
        s_port[port] = m;
    }
    return s_port[port];
}

bool GcMapping_Save(int port)
{
    port &= 3;
    GcMapping& m = GcMapping_Port(port);
    return Write(PortFile(port), Text(m, std::format("GameCube controller {} mapping", port + 1).c_str()));
}

std::vector<std::string> GcMapping_Profiles()
{
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(ProfileDir(), ec))
        if (e.path().extension() == ".ini") out.push_back(e.path().stem().string());
    std::sort(out.begin(), out.end());
    return out;
}

bool GcMapping_SaveProfile(int port, const std::string& name)
{
    if (Trim(name).empty()) return false;
    return Write(ProfileFile(name), Text(GcMapping_Port(port), ("GameCube controller profile \"" + name + "\"").c_str()));
}

bool GcMapping_LoadProfile(int port, const std::string& name)
{
    GcMapping m = GcMapping_Default(port);
    m.custom = true;
    if (!Parse(ProfileFile(name), m)) return false;
    m.custom = true;   // (loading a profile into a port is mapping that port)
    GcMapping_Port(port) = m;
    return GcMapping_Save(port);
}

// One input of a binding: "Input" on the controller's device, or "Device:Input"
static float InputValue(const GcMapping& m, const std::string& one)
{
    size_t colon = one.find(':');
    if (colon == std::string::npos) return Devices_Read(m.device, one);
    return Devices_Read(Trim(one.substr(0, colon)), Trim(one.substr(colon + 1)));
}

float GcMapping_Value(const GcMapping& m, GcControl c)
{
    // the strongest alternative; a combination ("LB & A") counts as its weakest input
    float v = 0.0f;
    for (const std::string& alt : m.bind[(int)c])
    {
        float combo = 1.0f;
        size_t start = 0;
        while (true)
        {
            size_t amp = alt.find('&', start);
            combo = std::min(combo, InputValue(m, Trim(alt.substr(start, amp == std::string::npos ? std::string::npos : amp - start))));
            if (amp == std::string::npos) break;
            start = amp + 1;
        }
        v = std::max(v, combo);
    }
    return v;
}

void GcMapping_Stick(const GcMapping& m, bool cStick, float& x, float& y)
{
    if (cStick) StickXY(m, GcControl::CUp, GcControl::CDown, GcControl::CLeft, GcControl::CRight, m.cDeadZone, x, y);
    else StickXY(m, GcControl::MainUp, GcControl::MainDown, GcControl::MainLeft, GcControl::MainRight, m.mainDeadZone, x, y);
}

bool GcMapping_Fill(int port, uint8_t out[12])
{
    const GcMapping& m = GcMapping_Port(port);
    if (!m.custom) return false;
    Devices_Update();
    struct Btn { GcControl c; uint16_t bit; };
    static const Btn kButtons[] = {
        { GcControl::A, GCPAD_A }, { GcControl::B, GCPAD_B }, { GcControl::X, GCPAD_X }, { GcControl::Y, GCPAD_Y },
        { GcControl::Z, GCPAD_Z }, { GcControl::Start, GCPAD_START }, { GcControl::Up, GCPAD_UP },
        { GcControl::Down, GCPAD_DOWN }, { GcControl::Left, GCPAD_LEFT }, { GcControl::Right, GCPAD_RIGHT },
        { GcControl::L, GCPAD_L }, { GcControl::R, GCPAD_R },
    };
    uint16_t buttons = 0;
    for (const Btn& b : kButtons)
        if (GcMapping_Value(m, b.c) > 0.5f) buttons |= b.bit;
    float l = GcMapping_Value(m, GcControl::LAnalog), r = GcMapping_Value(m, GcControl::RAnalog);
    // a digital L/R press is the trigger at the end of its travel; an analog one clicks there too
    if (buttons & GCPAD_L) l = 1.0f;
    if (buttons & GCPAD_R) r = 1.0f;
    if (l * 100.0f >= m.triggerClick) buttons |= GCPAD_L;
    if (r * 100.0f >= m.triggerClick) buttons |= GCPAD_R;
    float mx, my, cx, cy;
    GcMapping_Stick(m, false, mx, my);
    GcMapping_Stick(m, true, cx, cy);
    auto stick = [](float v) { return (uint8_t)(int8_t)std::clamp((int)std::lround(v * 100.0f), -128, 127); };
    auto trig = [](float v) { return (uint8_t)std::clamp((int)std::lround(v * 255.0f), 0, 255); };
    std::memset(out, 0, PADST_SIZE);
    out[PADST_BUTTON] = (uint8_t)(buttons >> 8);
    out[PADST_BUTTON + 1] = (uint8_t)buttons;
    out[PADST_STICK_X] = stick(mx);
    out[PADST_STICK_Y] = stick(my);
    out[PADST_SUBSTICK_X] = stick(cx);
    out[PADST_SUBSTICK_Y] = stick(cy);
    out[PADST_TRIGGER_L] = trig(l);
    out[PADST_TRIGGER_R] = trig(r);
    out[PADST_ANALOG_A] = (buttons & GCPAD_A) ? 0xFF : 0;
    out[PADST_ANALOG_B] = (buttons & GCPAD_B) ? 0xFF : 0;
    out[PADST_ERR] = (uint8_t)GCPAD_ERR_NONE;
    return true;
}

bool GcMapping_Override(int port, uint8_t out[12])
{
    if (Gamepad_Scripted() || Overlay_IsOpen()) return false;
    return GcMapping_Fill(port, out);
}

bool GcMapping_PortConnected(int port)
{
    return GcMapping_Port(port).custom || Gamepad_IsConnected(port);
}
