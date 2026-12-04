// In-game notices (overlay.h).
#include "overlay.h"
#include "settings_ui.h"
#include "../cpu/discovered.h"
#include "../gx/video.h"
#include "../platform/platform.h"
#include "../platform/ui.h"
#include "../tas/tas.h"

#include <imgui.h>
#include <imgui_impl_dx11.h>

#include <algorithm>
#include <atomic>
#include <string>

namespace
{
std::atomic<bool> s_ready{ false };
// the interpreter notice (render thread only)
constexpr uint64_t kNoticeMs = 8000;
std::string s_notice;
uint64_t s_noticeUntil = 0;
}   // namespace

void Overlay_Init(void* window, ID3D11Device* device, ID3D11DeviceContext* ctx)
{
    if (Tas_Active()) return;   // scripted runs drive the game; no notices over their screenshots
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;   // nothing to remember between runs
    std::string font = Platform_UiFont();
    if (!font.empty()) io.Fonts->AddFontFromFileTTF(font.c_str(), 18.0f);
    SettingsUI_AddFallbackFonts();
    SettingsUI_ApplyStyle();
    UiBackend_Init(window);
    ImGui_ImplDX11_Init(device, ctx);
    s_ready = true;
}

bool Overlay_Ready() { return s_ready; }

void Overlay_Render(float w, float h)
{
    if (!s_ready) return;
    // the interpreter notice (cpu/discovered.h): shown for a while, then fades
    uint64_t now = Platform_TickMs();
    std::string notice;
    if (Discovered_TakeNotice(notice))
    {
        s_notice = std::move(notice);
        s_noticeUntil = now + kNoticeMs;
    }
    // Display > Show frame rate (Dolphin's "Show FPS"): the frames the player saw over the last
    // second (gx/renderer.cpp g_framesShown: one per VI field at most, what the screen shows)
    extern uint32_t g_framesShown;
    static uint64_t fpsSince = now;
    static uint32_t fpsFrames = g_framesShown;
    static float fps = 0;
    if (now - fpsSince >= 1000)
    {
        fps = (g_framesShown - fpsFrames) * 1000.0f / (float)(now - fpsSince);
        fpsSince = now;
        fpsFrames = g_framesShown;
    }
    bool showFps = g_videoConfig.showFps;
    bool showNotice = now < s_noticeUntil;
    if (!showFps && !showNotice) return;

    ImGui_ImplDX11_NewFrame();
    UiBackend_NewFrame();
    ImGui::GetIO().DisplaySize = ImVec2(w, h);   // the bound target
    // scale with the window: designed for 720p
    float scale = std::max(0.75f, h / 720.0f);
    ImGui::GetStyle().FontScaleMain = scale;
    ImGui::NewFrame();

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImGuiWindowFlags quiet = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoFocusOnAppearing |
                                   ImGuiWindowFlags_NoNav | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;
    float top = vp->Pos.y + 12 * scale;
    if (showFps)
    {
        // top left, as Dolphin's (the notice goes below it)
        ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + 12 * scale, top), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.5f);
        if (ImGui::Begin("###fps", nullptr, quiet)) ImGui::Text("FPS: %.0f", fps);
        top += ImGui::GetWindowHeight() + 6 * scale;
        ImGui::End();
    }
    if (!showNotice)
    {
        ImGui::Render();
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        return;
    }
    // top left, takes no input or focus; the last second fades out
    float alpha = std::min(1.0f, (s_noticeUntil - now) / 1000.0f);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + 12 * scale, top), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.8f * alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0f, 0.7f, 0.2f, 0.9f));   // amber
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 2.0f);
    if (ImGui::Begin("###interpNotice", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                                                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                                                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
    {
        ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "Interpreter fallback");
        ImGui::TextUnformatted(s_notice.c_str());
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    ImGui::Render();
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
}
