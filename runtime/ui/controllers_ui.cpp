// Options > Controllers and the GameCube controller mapping window (controllers_ui.h).
#include "controllers_ui.h"
#include "../input/devices.h"
#include "../input/gc_mapping.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>
#include <string>

namespace
{
int s_mapPort = -1;                  // the port whose mapping window is open (-1: none)
int s_detect = -1;                   // the control waiting for "press an input" (-1: none)
bool s_detectAdd = false;            // ... added to its bindings instead of replacing them
double s_detectUntil = 0;            // when waiting gives up
char s_profileName[64] = {};         // the profile name box
bool s_allDevices = false;           // detect on every device, not only the controller's (Dolphin's "All Devices")

// Starts "press an input" for a control: on the controller's device, or every device
void StartDetect(const GcMapping& m, int control, bool add)
{
    s_detect = control;
    s_detectAdd = add;
    s_detectUntil = ImGui::GetTime() + 3.0;   // Dolphin's default input detection time
    Devices_DetectStart(s_allDevices ? Devices_List() : std::vector<std::string>{ m.device });
}

// A control's bindings as one line ("Pad 1:A | Keyboard:SPACE"), or a dash when unbound
std::string BindText(const GcMapping& m, GcControl c)
{
    std::string s;
    for (const std::string& b : m.bind[(int)c]) s += (s.empty() ? "" : " | ") + b;
    return s.empty() ? "-" : s;
}

// One control's row: its name, its bindings (click: press a new input; right-click: clear,
// add another), and a bar with its value now
void ControlRow(int port, GcMapping& m, GcControl c)
{
    ImGui::PushID((int)c);
    ImGui::TextUnformatted(GcControl_Name(c));
    ImGui::SameLine(ImGui::GetFontSize() * 5);
    bool waiting = s_detect == (int)c;
    std::string label = waiting ? std::format("Press an input... ({:.0f})", std::max(0.0, s_detectUntil - ImGui::GetTime())) : BindText(m, c);
    if (ImGui::Button((label + "###bind").c_str(), ImVec2(ImGui::GetFontSize() * 9, 0)) && !waiting)
        StartDetect(m, (int)c, false);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s\nClick, then press the button or move the stick for it (hold several together for a "
                          "combination).\nRight-click: add another input or clear.", BindText(m, c).c_str());
    if (ImGui::BeginPopupContextItem("bindmenu"))
    {
        if (ImGui::MenuItem("Add another input")) StartDetect(m, (int)c, true);
        if (ImGui::MenuItem("Clear"))
        {
            m.bind[(int)c].clear();
            GcMapping_Save(port);
        }
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    // how far it is pressed now
    float v = GcMapping_Value(m, c);
    ImGui::ProgressBar(v, ImVec2(ImGui::GetFontSize() * 3, ImGui::GetFontSize() * 0.6f), "");
    ImGui::PopID();
}

// A stick as the game would get it: a circle with the dead zone and a dot at the position
void StickView(const GcMapping& m, bool cStick)
{
    float x, y;
    GcMapping_Stick(m, cStick, x, y);
    float size = ImGui::GetFontSize() * 4;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 c(p.x + size * 0.5f, p.y + size * 0.5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float r = size * 0.45f;
    dl->AddCircleFilled(c, r, ImGui::GetColorU32(ImGuiCol_FrameBg), 32);
    dl->AddCircle(c, r * (cStick ? m.cDeadZone : m.mainDeadZone) / 100.0f, ImGui::GetColorU32(ImGuiCol_TextDisabled), 24);
    dl->AddCircleFilled(ImVec2(c.x + x * r, c.y - y * r), size * 0.06f, ImGui::GetColorU32(ImGuiCol_CheckMark), 12);
    ImGui::Dummy(ImVec2(size, size));
}

// A group of controls under its name
void Group(int port, GcMapping& m, const char* group)
{
    ImGui::SeparatorText(group);
    for (int i = 0; i < (int)GcControl::Count; i++)
        if (!strcmp(GcControl_Group((GcControl)i), group)) ControlRow(port, m, (GcControl)i);
}

// The mapping window of one port
void MappingWindow()
{
    if (s_mapPort < 0) return;
    int port = s_mapPort;
    GcMapping& m = GcMapping_Port(port);
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowBgAlpha(1.0f);
    bool open = true;
    std::string title = std::format("GameCube Controller {}###gcmap", port + 1);
    // sized to what it holds (no scroll bar), with rows a little tighter than elsewhere so the
    // whole controller fits on a small screen too (1280x800, Steam Deck)
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, 2.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 3.0f));
    bool shown = ImGui::Begin(title.c_str(), &open, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse |
                                                         ImGuiWindowFlags_AlwaysAutoResize);
    if (shown)
    {
        Devices_Update();
        // waiting for an input: what is pressed is the new binding; inputs held together
        // make a combination ("LB & A"). Inputs of the controller's own device are written
        // without it, others as "Device:Input", as Dolphin's expressions. Escape cancels.
        if (s_detect >= 0)
        {
            std::vector<DetectedInput> found;
            if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::GetTime() > s_detectUntil)
                s_detect = -1;
            else if (Devices_DetectPoll(found))
            {
                std::string alt;
                for (const DetectedInput& x : found)
                    alt += (alt.empty() ? "" : " & ") + (x.device == m.device ? x.input : x.device + ":" + x.input);
                auto& b = m.bind[s_detect];
                if (!s_detectAdd) b.clear();
                if (std::find(b.begin(), b.end(), alt) == b.end()) b.push_back(alt);
                m.custom = true;
                GcMapping_Save(port);
                s_detect = -1;
            }
        }
        // the controller's device, as Dolphin's "Device" box: bindings without a device name
        // are its inputs, and detecting listens to it (or to every device)
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Device");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
        if (ImGui::BeginCombo("##device", Devices_Describe(m.device).c_str()))
        {
            std::vector<std::string> list = Devices_List();
            if (std::find(list.begin(), list.end(), m.device) == list.end()) list.insert(list.begin(), m.device);   // (not connected now)
            for (const std::string& d : list)
                if (ImGui::Selectable(Devices_Describe(d).c_str(), d == m.device) && d != m.device)
                {
                    m.device = d;
                    GcMapping_Save(port);
                }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Button("Refresh")) Devices_Update();
        ImGui::SameLine();
        ImGui::Checkbox("All devices", &s_allDevices);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Detect inputs on every device, not only this controller's.");
        // the port: its own mapping or the built-in one
        bool custom = m.custom;
        if (ImGui::Checkbox("Use this mapping", &custom))
        {
            m.custom = custom;
            GcMapping_Save(port);
        }
        ImGui::SameLine();
        ImGui::TextDisabled(custom ? "(the game reads this controller through the mapping below)"
                                   : "(off: the built-in controls from the settings' Input tab)");
        ImGui::SameLine();
        if (ImGui::Button("Default"))
        {
            GcMapping d = GcMapping_Default(port, m.device);
            d.custom = m.custom;
            m = d;
            GcMapping_Save(port);
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The device's default layout: a controller as a GameCube controller, or Dolphin's keyboard keys.");
        ImGui::SameLine();
        if (ImGui::Button("Clear all"))
        {
            for (auto& b : m.bind) b.clear();
            GcMapping_Save(port);
        }
        // profiles: saved copies of a mapping
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
        ImGui::InputTextWithHint("##profile", "Profile name", s_profileName, sizeof(s_profileName));
        ImGui::SameLine();
        if (ImGui::Button("Save profile")) GcMapping_SaveProfile(port, s_profileName);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
        if (ImGui::BeginCombo("##load", "Load profile"))
        {
            for (const std::string& p : GcMapping_Profiles())
                if (ImGui::Selectable(p.c_str()))
                {
                    GcMapping_LoadProfile(port, p);
                    snprintf(s_profileName, sizeof(s_profileName), "%s", p.c_str());
                }
            ImGui::EndCombo();
        }
        ImGui::Separator();
        // the groups in two columns (buttons, D-pad and triggers; the two sticks), so the window
        // fits a small screen without scrolling
        if (ImGui::BeginTable("groups", 2, ImGuiTableFlags_SizingFixedFit))
        {
            ImGui::TableNextColumn();
            Group(port, m, "Buttons");
            Group(port, m, "D-Pad");
            Group(port, m, "Triggers");
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
            if (ImGui::SliderInt("L/R click at", &m.triggerClick, 50, 100, "%d%%")) GcMapping_Save(port);
            ImGui::TableNextColumn();
            Group(port, m, "Main Stick");
            StickView(m, false);
            ImGui::SameLine();
            ImGui::BeginGroup();
            ImGui::TextDisabled("Dead zone");
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
            if (ImGui::SliderInt("##deadmain", &m.mainDeadZone, 0, 50, "%d%%")) GcMapping_Save(port);
            ImGui::EndGroup();
            Group(port, m, "C-Stick");
            StickView(m, true);
            ImGui::SameLine();
            ImGui::BeginGroup();
            ImGui::TextDisabled("Dead zone");
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
            if (ImGui::SliderInt("##deadc", &m.cDeadZone, 0, 50, "%d%%")) GcMapping_Save(port);
            ImGui::EndGroup();
            ImGui::EndTable();
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    if (!open)
    {
        s_mapPort = -1;
        s_detect = -1;
    }
}
}   // namespace

void ControllersUI_Draw(bool* open)
{
    // test aid: BKR_UI_GCMAP=<port 1-4> opens that port's mapping window
    static bool once = [] {
        if (const char* v = getenv("BKR_UI_GCMAP")) s_mapPort = std::clamp(atoi(v), 1, 4) - 1;
        return true;
    }();
    (void)once;
    // the keyboard counts as a device while these windows are up (the launcher is in front)
    Devices_SetLauncherFocused(*open || s_mapPort >= 0);
    if (*open)
    {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowSize(ImVec2(vp->Size.x * 0.5f, 0), ImGuiCond_Appearing);
        ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.3f), ImGuiCond_Appearing,
                                ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowBgAlpha(1.0f);
        if (ImGui::Begin("Controllers", open, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse |
                                                  ImGuiWindowFlags_AlwaysAutoResize))
        {
            ImGui::SeparatorText("GameCube Controllers");
            for (int port = 0; port < 4; port++)
            {
                ImGui::PushID(port);
                const GcMapping& m = GcMapping_Port(port);
                ImGui::Text("Port %d", port + 1);
                ImGui::SameLine(ImGui::GetFontSize() * 4);
                ImGui::TextDisabled("%s", m.custom ? "Standard Controller (own mapping)" : "Standard Controller (built-in mapping)");
                ImGui::SameLine(ImGui::GetFontSize() * 20);
                if (ImGui::Button("Configure")) s_mapPort = port;
                ImGui::PopID();
            }
            ImGui::Spacing();
            ImGui::TextDisabled("What each player's controller is to a game (GameCube controller, Wii Remote, ...) "
                                "is set in the settings' Input tab.");
        }
        ImGui::End();
    }
    MappingWindow();
}
