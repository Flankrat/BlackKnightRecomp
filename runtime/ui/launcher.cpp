// Launcher shown on every start: game data status (install / repair from the disc image,
// full file check), settings, and Play. Its own small window and D3D11 device; both are
// gone before the game creates its window.
#include "settings_ui.h"
#include "app_info.h"
#include "game.h"
#include "ui_image.h"
#include "ui_shot.h"
#include "ui_console.h"
#include "../config.h"
#include "../external.h"
#include "../gecko/gecko.h"
#include "../install/verify.h"
#include "../log.h"
#include "../platform/platform.h"
#include "../platform/ui.h"
#include "../region.h"
#include "../cpu/game_build.h"
#include "../cpu/game_dll.h"
#include "../game_folder.h"
#include "mods_ui.h"

#include <imgui.h>
#include <imgui_impl_dx11.h>

#include <atomic>
#include <d3d11.h>
#include <dxgi.h>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <format>
#include <thread>

namespace fs = std::filesystem;

bool InstallUI_Run(const fs::path& dest, const std::string& foundImage, const std::string& damage, fs::path& installedTo,
                   bool newInstall);

namespace
{
// test aid: BKR_UI_SHOT_KEYS=<ImGui key names, comma-separated> (e.g. "DownArrow,Space" or
// "GamepadDpadDown,GamepadFaceDown") presses those keys one after the other before the
// screenshot (from BKR_UI_SHOT_KEYS_DELAY seconds, default 1), to check keyboard and
// controller navigation
void ShotKeys()
{
    static std::vector<ImGuiKey> keys;
    static uint64_t start = 0;
    if (!start)
    {
        const char* delay = getenv("BKR_UI_SHOT_KEYS_DELAY");
        start = Platform_TickMs() + (delay ? atoi(delay) : 1) * 1000ull;
        if (const char* list = getenv("BKR_UI_SHOT_KEYS"))
        {
            std::string name;
            for (const char* c = list;; c++)
            {
                if (*c && *c != ',') { name += *c; continue; }
                for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; k++)
                    if (name == ImGui::GetKeyName((ImGuiKey)k)) keys.push_back((ImGuiKey)k);
                name.clear();
                if (!*c) break;
            }
        }
    }
    ImGuiIO& io = ImGui::GetIO();
    if (keys.empty() || Platform_TickMs() < start) return;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    // one key every 200 ms, held for 50 ms
    static size_t next = 0;
    static bool down = false;
    static ULONGLONG at = 0;
    ULONGLONG now = Platform_TickMs();
    if (next >= keys.size() || now < at) return;
    io.AddKeyEvent(keys[next], !down);
    if (down) next++;
    at = now + (down ? 150 : 50);
    down = !down;
}

ID3D11Device* s_dev = nullptr;
ID3D11DeviceContext* s_ctx = nullptr;
IDXGISwapChain* s_swap = nullptr;
ID3D11RenderTargetView* s_rtv = nullptr;
bool s_quit = false;

void CreateRTV()
{
    ID3D11Texture2D* bb = nullptr;
    s_swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb);
    s_dev->CreateRenderTargetView(bb, nullptr, &s_rtv);
    bb->Release();
}

struct State
{
    fs::path gameDir;               // where installs go: gameDir/<game ID>/
    std::vector<fs::path> installs; // every installed game (Release_FindInstalls)
    fs::path data;                  // the chosen one (gameDir itself while nothing is installed)
    DataStatus status = DataStatus::Missing;
    std::string problem;
    std::string release;            // "USA (RENE8P)" once installed
    std::string releaseError;       // this build cannot play the installed release
    bool promptInstall = false;     // ask for the disc image after the window is shown
    std::thread verifyThread;
    VerifyProgress verify;
    std::atomic<bool> verifying{ false };
    std::string verifyResult;
    // the program holds no game code: it builds the game's code from the installed disc
    // (runtime/cpu/game_build.cpp) when it is missing, outdated or lacks this release
    bool canBuild = false;
    bool outdated = false;          // it plays, but was made from older scripts (GameDll_Outdated)
    GameBuildState build;
    std::string buildResult;        // why the last build failed
    // what the last build kept for quick rebuilds (a published program's folder only)
    const GameInfo* cacheGame = nullptr;
    uint64_t cacheBytes = 0;
};

void Check(State& st)
{
    st.status = Install_QuickCheck(st.data, st.problem);
    st.release.clear();
    st.releaseError.clear();
    st.canBuild = false;
    st.outdated = false;
    st.cacheGame = nullptr;
    st.cacheBytes = 0;
    if (st.status == DataStatus::Ok)
    {
        std::string id = Release_InstalledId(st.data);
        const GameRelease* r = Release_Find(id);
        if (r) st.release = std::string(r->name) + " (" + id + ")";
        // the hub: the settings tab shows and changes this game's own settings
        if (r && r->gameInfo) GameFolder_UseSettings(*r->gameInfo);
        if (r && Game_IsExternal(r->gameInfo))
        {
            // another core's game: no recompiled code or mods here, Play starts its program
            Game_SetCurrent(r->gameInfo);
            if (!External_ProgramBuilt(*r->gameInfo))
                st.releaseError = "Its program is not built yet: " + External_ProgramPath(*r->gameInfo).string() + " is missing.";
        }
        else
        {
            Region_Select(id, st.releaseError);
            SettingsUI_SetRelease(id, st.data.string());
            // a known release this program can't play yet: building the game's code fixes it
            st.canBuild = r && !st.releaseError.empty();
            // it plays, but this program was made from newer scripts, recipes or headers
            st.outdated = r && st.releaseError.empty() && GameDll_Outdated(*r->gameInfo);
            st.cacheGame = r ? r->gameInfo : nullptr;
            st.cacheBytes = r ? GameBuild_CacheSize(*r->gameInfo) : 0;
        }
    }
    LOG_INFO("launcher: game data {} {}", st.data.string(),
             st.status == DataStatus::Ok ? "ok" : st.status == DataStatus::Missing ? "not installed" : "damaged: " + st.problem);
}

// Re-reads the installed games; keeps the chosen one if it is still there.
void Rescan(State& st)
{
    st.installs = GameFolder_FindInstalls(st.gameDir);
    if (std::find(st.installs.begin(), st.installs.end(), st.data) == st.installs.end())
        st.data = st.installs.empty() ? st.gameDir : st.installs[0];
    Check(st);
}

// Installs a game from a disc image (newInstall) or replaces the chosen one, then shows it.
void RunInstall(State& st, const std::string& isoPath, bool newInstall)
{
    fs::path installed;
    if (InstallUI_Run(newInstall ? st.gameDir : st.data, isoPath, st.status == DataStatus::Corrupt ? st.problem : "",
                      installed, newInstall))
        st.data = installed;
    Rescan(st);
}

void StartVerify(State& st)
{
    if (st.verifying) return;
    if (st.verifyThread.joinable()) st.verifyThread.join();
    st.verify.cancel = false;
    st.verifying = true;
    st.verifyResult.clear();
    st.verifyThread = std::thread([&st] {
        std::string problem;
        DataStatus r = Install_FullCheck(st.data, st.verify, problem);
        if (st.verify.cancel) st.verifyResult = "Check canceled.";
        else if (r == DataStatus::Ok) st.verifyResult = "All game files are intact.";
        else
        {
            st.verifyResult = "Damaged: " + problem;
            st.status = r;
            st.problem = problem;
        }
        st.verifying = false;
    });
}

// the game's code is being built (nothing else may change the install meanwhile)
bool Building(const State& st) { return st.build.running; }

// The running build, every frame whichever tab is showing. When it has worked the launcher
// starts again, which loads the new code.
void PollBuild(State& st)
{
    GameBuildState b = GameBuild_Poll();
    if (b.finished)
    {
        if (b.ok)
        {
            LOG_INFO("launcher: {}; starting again to load it", b.message);
            Platform_Restart(false, false);
        }
        st.buildResult = b.message;
    }
    st.build = b;
}

// The game's code isn't built on this PC (or not for this release, or for another version of
// the program): build it here from the installed disc, with a progress bar.
void DrawBuild(State& st)
{
    const ImVec4 amber(0.95f, 0.75f, 0.30f, 1), red(0.90f, 0.40f, 0.30f, 1);
    const GameBuildState& b = st.build;
    const GameRelease* rel = Release_Find(Release_InstalledId(st.data));
    float width = ImGui::GetFontSize() * 24;
    ImGui::PushTextWrapPos(0);
    if (b.running)
    {
        std::string label = std::format("Step {} of {}: {}", b.step, b.steps, b.text);
        if (b.total) label += std::format(" ({} / {})", b.done, b.total);
        ImGui::TextUnformatted(label.c_str());
        // no count while it reads the game: a moving bar shows it is working
        float frac = b.total ? (float)b.done / b.total : -1.0f * (float)ImGui::GetTime();
        ImGui::ProgressBar(frac, ImVec2(width, 0), b.total ? nullptr : "");
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) GameBuild_Cancel();
        ImGui::TextDisabled("This takes a few minutes. The game can be played as soon as it is done.");
    }
    else if (st.outdated)
    {
        // it plays as it is; the newer build has this version's fixes to the game's code
        ImGui::TextColored(amber, "The game's code was built by an older version of this program.");
        ImGui::TextWrapped("The game still plays, but building its code again gives you this version's fixes "
                           "(a few minutes, from your installed disc; nothing is downloaded).");
    }
    else
    {
        ImGui::TextColored(amber, "The game's code needs to be built on this PC first.");
        ImGui::TextWrapped("It is made from your own installed disc, once (a few minutes; again only after "
                           "an update, or when another version of the game is installed). Nothing is downloaded.");
        ImGui::TextDisabled("(%s)", st.releaseError.c_str());
    }
    if (!b.running)
    {
        std::string why;
        bool can = rel && GameBuild_Available(why);
        ImGui::BeginDisabled(!can || st.verifying);
        // test aid: BKR_UI_BUILD=1 starts the build as if the button was clicked (once)
        static bool autoBuild = getenv("BKR_UI_BUILD") != nullptr;
        bool start = can && autoBuild;
        autoBuild = false;
        const char* label = st.outdated ? "Build it again" : "Build the game's code";
        if (ImGui::Button(label, ImVec2(width * 0.6f, ImGui::GetFontSize() * 2.0f)) || start)
        {
            std::string error;
            // with the code mods that are on, so a build never drops them
            if (GameBuild_Start(*rel->gameInfo, error, ModsUI_CodeMods())) st.buildResult.clear();
            else st.buildResult = error;
        }
        ImGui::EndDisabled();
        if (!can && !why.empty()) ImGui::TextColored(red, "It can't be built here: %s.", why.c_str());
        if (!st.buildResult.empty())
        {
            ImGui::TextColored(red, "The build didn't work: %s", st.buildResult.c_str());
            if (rel) ImGui::TextDisabled("Its log: %s", GameBuild_Log(*rel->gameInfo).string().c_str());
        }
    }
    ImGui::PopTextWrapPos();
}

void DrawHome(State& st, bool& play, const std::string& isoPath)
{
    ImGui::Spacing();
    // several games installed: pick the one to play (nothing is preselected by the build).
    // A standalone build (one game) has no list; its releases share one install.
    if (kGameCount > 1 && st.installs.size() > 1)
    {
        auto label = [](const fs::path& p) {
            const GameRelease* r = Release_Find(Release_InstalledId(p));
            return r ? std::string(r->gameInfo->title) + " - " + r->name : p.filename().string();
        };
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 24);
        if (ImGui::BeginCombo("Game", label(st.data).c_str()))
        {
            for (auto& p : st.installs)
                if (ImGui::Selectable(label(p).c_str(), p == st.data) && p != st.data && !st.verifying && !Building(st))
                {
                    st.data = p;
                    st.verifyResult.clear();
                    Check(st);
                }
            ImGui::EndCombo();
        }
        ImGui::Spacing();
    }
    const ImVec4 green(0.45f, 0.80f, 0.40f, 1), red(0.90f, 0.40f, 0.30f, 1);
    switch (st.status)
    {
    case DataStatus::Ok: ImGui::TextColored(green, "Game data installed: %s", st.release.c_str()); break;
    case DataStatus::Missing: ImGui::TextColored(red, "Game data not installed"); break;
    case DataStatus::Corrupt: ImGui::TextColored(red, "Game data damaged: %s", st.problem.c_str()); break;
    }
    if (st.canBuild || st.outdated) DrawBuild(st);
    else if (!st.releaseError.empty()) ImGui::TextColored(red, "%s", st.releaseError.c_str());
    // the files the last build kept (about 1 GB for Brawl): a rebuild (code mods, an update)
    // takes seconds with them, a few minutes without; the player may want the space back
    if (st.cacheGame && st.cacheBytes >= (256ull << 20) && !Building(st))
    {
        ImGui::TextDisabled("%.1f GB of build files kept so rebuilding the game's code is quick.",
                            st.cacheBytes / 1073741824.0);
        ImGui::SameLine();
        static std::string clearError;
        if (ImGui::SmallButton("Remove them"))
        {
            clearError.clear();
            if (GameBuild_ClearCache(*st.cacheGame, clearError)) st.cacheBytes = 0;
        }
        if (!clearError.empty()) ImGui::TextColored(red, "They couldn't all be removed: %s", clearError.c_str());
    }
    ImGui::TextDisabled("%s", st.data.string().c_str());
    const GameInfo* cur = Game_Current();
    bool external = st.status == DataStatus::Ok && UiExternal();
    if (external)
    {
        ImGui::TextDisabled(UiXbox360() ? "Runs in its own program (%s), started with the settings from here."
                                        : "Runs in its own program (%s).",
                            cur->program);
    }
    else if (st.status == DataStatus::Ok)
    {
        // mods load on top of the installed files; the file checks only look at the latter
        std::vector<std::string> mods = SettingsUI_ActiveMods();
        std::string list;
        for (auto& m : mods) list += (list.empty() ? "" : ", ") + m;
        if (mods.empty()) ImGui::TextDisabled("Mods: none (see the Mods tab)");
        else ImGui::TextWrapped("Mods active (%d): %s", (int)mods.size(), list.c_str());
        // a game with versions (presets: Melee's Original or Slippi): which one Play starts
        if (st.releaseError.empty() && GameOptions_PresetCount())
        {
            ImGui::Spacing();
            SettingsUI_DrawVersionPicker();
        }
        // this release ran code it loads at run time in the interpreter (no module recompiled
        // in this build, cpu.cpp SaveModuleDump): tell the person how to make it fast
        std::string id = Release_InstalledId(st.data);
        if (st.releaseError.empty() && Region_Code().rsoTextBegin == 0 &&
            fs::exists(Platform_UserDir() / "module_dump" / id / "pending.txt"))
        {
            const ImVec4 amber(0.95f, 0.75f, 0.30f, 1);
            ImGui::Spacing();
            ImGui::PushTextWrapPos(0);
            ImGui::TextColored(amber, "Some of this release's code isn't recompiled in this build yet (it is loaded while "
                                      "the game runs), so parts of the game may run slower.");
            ImGui::TextWrapped("What's needed to fix it was saved to module_dump/%s. Rebuild the program "
                               "(tools/build_generated.py, then build) and it is used automatically. The build also writes "
                               "out/%s/module.json (addresses only, no game data): sharing it with the project adds "
                               "this release for everyone.", id.c_str(), id.c_str());
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::Spacing();

    bool ready = st.status == DataStatus::Ok && st.releaseError.empty() && !st.verifying;
    ImGui::BeginDisabled(!ready);
    if (ImGui::Button("  Play  ", ImVec2(ImGui::GetFontSize() * 10, ImGui::GetFontSize() * 2.4f))) play = true;
    ImGui::EndDisabled();
    if (ready && !ImGui::IsAnyItemActive() && ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere(-1);

    ImGui::Spacing();
    ImGui::SeparatorText("Game data");
    ImGui::BeginDisabled(st.verifying || Building(st));
    if (ImGui::Button(st.status == DataStatus::Missing ? "Install from disc image..." : "Reinstall from disc image..."))
        RunInstall(st, isoPath, st.status == DataStatus::Missing);
    if (st.status != DataStatus::Missing && kGameCount > 1)   // only where several games can be played
    {
        ImGui::SameLine();
        if (ImGui::Button("Install another game...")) RunInstall(st, isoPath, true);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(st.status == DataStatus::Missing);
    if (ImGui::Button("Check all game files")) StartVerify(st);
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    if (st.verifying)
    {
        uint64_t total = st.verify.total ? st.verify.total.load() : 1;
        ImGui::ProgressBar((float)((double)st.verify.done / total), ImVec2(ImGui::GetFontSize() * 20, 0), "Checking...");
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) st.verify.cancel = true;
    }
    else if (!st.verifyResult.empty())
        ImGui::TextWrapped("%s", st.verifyResult.c_str());
    // the disc image formats of the consoles this build has games for (WBFS is Wii only)
    std::string formats = AppInfo::kHasWii ? "ISO, RVZ, WIA, WBFS" : AppInfo::kHasGameCube ? "ISO, RVZ, WIA" : "ISO";
    if constexpr (AppInfo::kHasXbox360 || AppInfo::kHasXbox)
        ImGui::TextDisabled("Install reads your own disc image (%s; Xbox games: ISO or the game folder's default.%s); "
                            "it is not needed afterwards.",
                            formats.c_str(), AppInfo::kHasXbox360 && AppInfo::kHasXbox ? "xex / default.xbe"
                                             : AppInfo::kHasXbox360               ? "xex"
                                                                                  : "xbe");
    else
        ImGui::TextDisabled("Install reads your own disc image (%s); it is not needed afterwards.", formats.c_str());
    if (!external) ImGui::TextDisabled("The checks look at the installed files only; mods are loaded on top of them.");

    ImGui::Spacing();
    ImGui::SeparatorText("Controls");
    if (external && UiXbox360())
        ImGui::TextDisabled("In game: F4 opens the game's own settings (controls, more graphics options).");
    else if (external)
        ImGui::TextDisabled("Controllers work like an Xbox controller.");
    else if (UiWii())
        ImGui::TextDisabled("In game: View (Back) or F1 opens the settings. View + Start is the Wii HOME button.");
    else
        ImGui::TextDisabled("In game: View (Back) or F1 opens the settings.");
}
}   // namespace

// Returns true to start the game, with dataDir set to the installed data.
bool Launcher_Run(std::string& dataDir, const std::string& isoPath, const fs::path& installDest)
{
    // room for the mod browser (within the screen)
    HWND hwnd = (HWND)UiWindow_Create(AppInfo::kTitle, 1060, 740);
    if (!hwnd)
    {
        LOG_WARN("launcher: no window, starting the game directly");
        return true;
    }
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd,
                                             &s_swap, &s_dev, nullptr, &s_ctx)))
    {
        LOG_WARN("launcher: no D3D11 device, starting the game directly");
        UiWindow_Destroy();
        return true;
    }
    CreateRTV();
    UiWindow_Show();

    IMGUI_CHECKVERSION();
    ImGuiContext* imgui = ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    std::string font = Platform_UiFont();
    if (!font.empty()) io.Fonts->AddFontFromFileTTF(font.c_str(), 18.0f);
    SettingsUI_AddFallbackFonts();
    SettingsUI_ApplyStyle();
    UiBackend_Init(hwnd);
    ImGui_ImplDX11_Init(s_dev, s_ctx);
    UiImage_SetDevice(s_dev);

    State st;
    st.gameDir = installDest;
    st.data = dataDir.empty() ? installDest : fs::path(dataDir);   // --data / last game played, if any
    Rescan(st);
    // test aid: BKR_UI_SHOT=<file.bmp> saves the launcher (BKR_UI_SHOT_TAB=settings or mods:
    // that tab) and quits, without asking for a disc image; BKR_UI_SHOT_WAIT=<seconds>
    // waits that long first (downloads in the Mods tab)
    const char* shot = getenv("BKR_UI_SHOT");
    const char* shotWait = getenv("BKR_UI_SHOT_WAIT");
    ULONGLONG shotAt = Platform_TickMs() + (shotWait ? atoi(shotWait) : 0) * 1000ull;
    const char* shotTab = getenv("BKR_UI_SHOT_TAB");
    st.promptInstall = st.status != DataStatus::Ok && !shot;

    bool play = false;
    s_quit = false;
    int frames = 0;
    while (!s_quit && !play)
    {
        uint32_t resizeW, resizeH;
        if (!UiWindow_Pump(resizeW, resizeH)) s_quit = true;
        if (s_quit) break;
        if (resizeW)
        {
            if (s_rtv) { s_rtv->Release(); s_rtv = nullptr; }
            s_swap->ResizeBuffers(0, resizeW, resizeH, DXGI_FORMAT_UNKNOWN, 0);
            CreateRTV();
        }
        // first start, deleted or damaged data: ask for the disc image once the window is up
        if (st.promptInstall && frames++ > 2)
        {
            st.promptInstall = false;
            RunInstall(st, isoPath, st.status == DataStatus::Missing);
        }

        PollBuild(st);
        ImGui_ImplDX11_NewFrame();
        UiBackend_NewFrame();
        if (shot) ShotKeys();
        if (shot)
        {
            // screenshots run minimized (no client area): lay out for the back buffer
            DXGI_SWAP_CHAIN_DESC d;
            s_swap->GetDesc(&d);
            io.DisplaySize = ImVec2((float)d.BufferDesc.Width, (float)d.BufferDesc.Height);
        }
        ImGui::NewFrame();
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->Pos);
        ImGui::SetNextWindowSize(vp->Size);
        ImGui::Begin("launcher", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.6f);
        ImGui::TextColored(ImGui::GetStyleColorVec4(ImGuiCol_CheckMark), "%s", Game_Current() ? Game_Current()->title : AppInfo::kTitle);
        ImGui::PopFont();
        ImGui::TextDisabled("Recompiled for PC");
        float bottom = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
        ImGui::BeginChild("tabs", ImVec2(0, -bottom), ImGuiChildFlags_NavFlattened);
        if (ImGui::BeginTabBar("launcherTabs"))
        {
            static int selected = 0;
            // mods: GameCube and Wii games only (another core's program has no mods yet)
            bool mods = UiGcWii() && !UiExternal();
            if (!mods && selected == 2) selected = 0;
            int pick = SettingsUI_PadTab(selected, mods ? 3 : 2, true);
            if (SettingsUI_TabItem("Play", 0, pick))
            {
                selected = 0;
                DrawHome(st, play, isoPath);
                ImGui::EndTabItem();
            }
            if (SettingsUI_TabItem("Settings", 1, pick, frames < 2 && shotTab && !strcmp(shotTab, "settings")))
            {
                selected = 1;
                SettingsUI_Draw(SettingsHost::Launcher);
                ImGui::EndTabItem();
            }
            if (mods && SettingsUI_TabItem("Mods", 2, pick, frames < 2 && shotTab && !strcmp(shotTab, "mods")))
            {
                selected = 2;
                SettingsUI_DrawMods(SettingsHost::Launcher);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        ImGui::EndChild();
        if (ImGui::Button("Quit")) s_quit = true;
        SettingsUI_DrawVersion();
        ImGui::End();

        ImGui::Render();
        const float clear[4] = { 0.06f, 0.06f, 0.05f, 1 };
        s_ctx->OMSetRenderTargets(1, &s_rtv, nullptr);
        s_ctx->ClearRenderTargetView(s_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        if (shot && ++frames > 5 && Platform_TickMs() >= shotAt)
        {
            UI_SaveBoundTarget(s_dev, s_ctx, shot);
            s_quit = true;
        }
        s_swap->Present(1, 0);
    }

    st.verify.cancel = true;
    if (st.verifyThread.joinable()) st.verifyThread.join();
    UiImage_SetDevice(nullptr);
    ImGui_ImplDX11_Shutdown();
    UiBackend_Shutdown();
    ImGui::DestroyContext(imgui);
    if (s_rtv) s_rtv->Release();
    s_swap->Release();
    s_ctx->Release();
    s_dev->Release();
    s_rtv = nullptr;
    UiWindow_Destroy();
    if (play)
    {
        dataDir = st.data.string();
        // remember the game for the next start (the launcher still offers the others)
        if (GameFolder_PerGame())
            GameFolder_RememberLast(dataDir);   // the hub's own config.ini (not the game's)
        else if (g_config.dataDir != dataDir)
        {
            g_config.dataDir = dataDir;
            Config_Save();
        }
    }
    LOG_INFO("launcher: {}", play ? "play" : "quit");
    return play;
}
