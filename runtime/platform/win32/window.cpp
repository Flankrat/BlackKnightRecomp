// The game window on Windows: its own thread runs the message loop.
#include "../window.h"
#include "app_info.h"
#include "game.h"
#include "../../config.h"
#include "../../cpu/game_dll.h"
#include "../../log.h"
#include "../platform.h"

#include <atomic>
#include <thread>
#include <windows.h>


static HWND s_hwnd = nullptr;
// rendering inside the hub's window (Window_SetParent): the hub's window, and whether ours has
// the keyboard focus (a child window is never the foreground window itself)
static HWND s_parent = nullptr;
static std::atomic<bool> s_childFocus{ false };
static std::atomic<bool> s_resized{ false };
static bool s_fullscreen = false;   // window thread only
constexpr UINT WM_APP_FULLSCREEN = WM_APP + 1;   // wParam: 1 fullscreen, 0 windowed
constexpr UINT WM_APP_WINDOWSIZE = WM_APP + 2;   // wParam: width, lParam: height

// borderless fullscreen on the window's monitor, or back to the saved window rect
static void SetFullscreen(HWND hwnd, bool on)
{
    static RECT saved;
    if (s_parent)
    {
        // inside the hub: the hub's whole window goes fullscreen with the game in it (the hub
        // keeps g_config.fullscreen in step: hub_link.cpp "fullscreen-is")
        g_config.fullscreen = on;
        Platform_ParentSend(on ? "@@hub fullscreen 1" : "@@hub fullscreen 0");
        return;
    }
    if (on == s_fullscreen) return;
    s_fullscreen = on;
    if (on)
    {
        GetWindowRect(hwnd, &saved);
        HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{ sizeof(mi) };
        GetMonitorInfoW(mon, &mi);
        SetWindowLongW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED);
    }
    else
    {
        SetWindowLongW(hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowPos(hwnd, nullptr, saved.left, saved.top, saved.right - saved.left, saved.bottom - saved.top, SWP_FRAMECHANGED);
    }
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_CLOSE:
        // Closing the window quits. Saves are written to the host NAND as the game
        // issues them, so there is nothing to flush; terminate directly rather than
        // running DLL teardown while guest/GX/audio threads are mid-operation.
        LOG_INFO("window closed, exiting");
        { void Gamepad_StopRumble(); Gamepad_StopRumble(); }
        TerminateProcess(GetCurrentProcess(), 0);
        return 0;
    case WM_SIZE:
        s_resized = true;
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        if (s_parent)
        {
            // inside the hub the game's window gets no WM_ACTIVATEAPP: keyboard focus it is
            s_childFocus = msg == WM_SETFOCUS;
            if (g_config.pauseOnFocusLoss)
            {
                extern std::atomic<bool> g_pauseRequested;
                g_pauseRequested = msg == WM_KILLFOCUS;
            }
        }
        break;
    case WM_MOUSEACTIVATE:
        // a click on the game inside the hub gives it the keyboard
        if (s_parent) SetFocus(hwnd);
        break;
    case WM_ACTIVATEAPP:
        if (g_config.pauseOnFocusLoss)
        {
            extern std::atomic<bool> g_pauseRequested;
            g_pauseRequested = (wp == FALSE);
        }
        break;
    case WM_SETCURSOR:
        // the game draws its own Wii Remote pointer: no mouse cursor over its window
        if (LOWORD(lp) == HTCLIENT)
        {
            SetCursor(nullptr);
            return TRUE;
        }
        break;
    case WM_APP_FULLSCREEN:
        SetFullscreen(hwnd, wp != 0);
        return 0;
    case WM_APP_WINDOWSIZE:
        if (!s_fullscreen && !s_parent)   // (inside the hub, the hub sizes it)
        {
            RECT r{ 0, 0, (LONG)wp, (LONG)lp };
            AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
            SetWindowPos(hwnd, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);
        }
        return 0;
    case WM_KEYDOWN:
        // (F11 and F1, the fullscreen and settings hotkeys, are read by input/hotkeys.cpp,
        // so they can be bound to other keys or buttons; Alt+Enter stays)
        if (wp == VK_RETURN && (GetKeyState(VK_MENU) & 0x8000))
        {
            SetFullscreen(hwnd, s_parent ? !g_config.fullscreen : !s_fullscreen);
            if (!s_parent) g_config.fullscreen = s_fullscreen;
        }
        else if (wp == VK_F9 && (GetKeyState(VK_CONTROL) & 0x8000))
        {
            // Ctrl+F9: log every draw and EFB copy of the next frame (capture.txt + BMPs)
            extern uint32_t g_framesPresented, g_captureFrame;
            g_captureFrame = g_framesPresented + 2;
        }
        break;
    case WM_SYSKEYDOWN:
        if (wp == VK_RETURN) { SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, lp); return 0; }
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

struct WindowParams { int width, height; bool fullscreen; std::atomic<int> ready{ 0 }; };

static void WindowThread(WindowParams* p)
{
    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    // the game's own icon (made from its banner when its code was built, next to its
    // library; the program holds no game picture), else RecompArch's (resource 1,
    // data/icons/recomparch.rc), else the stock one
    std::filesystem::path icon = GameDll_IconPath(".ico");
    if (!icon.empty())
        wc.hIcon = (HICON)LoadImageW(nullptr, icon.c_str(), IMAGE_ICON, 0, 0, LR_LOADFROMFILE | LR_DEFAULTSIZE);
    if (!wc.hIcon) wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
    if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = AppInfo::kNameW;
    RegisterClassW(&wc);
    RECT r{ 0, 0, p->width, p->height };
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    // the game's title once a release is selected (it is before the game window opens)
    std::wstring title = AppInfo::kTitleW;
    if (const GameInfo* g = Game_Current())
    {
        std::string t = std::string(g->title) + " - Recompiled";
        title.assign(MultiByteToWideChar(CP_UTF8, 0, t.data(), (int)t.size(), nullptr, 0), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, t.data(), (int)t.size(), title.data(), (int)title.size());
    }
    if (s_parent)
    {
        // a child of the hub's window, filling it until the hub places it (where its game list
        // is); our input queue is joined with the hub's, as for any child window
        RECT pr{};
        GetClientRect(s_parent, &pr);
        s_hwnd = CreateWindowW(AppInfo::kNameW, title.c_str(), WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0, pr.right, pr.bottom,
                               s_parent, nullptr, wc.hInstance, nullptr);
        if (s_hwnd) SetFocus(s_hwnd);
        if (s_hwnd && p->fullscreen) SetFullscreen(s_hwnd, true);   // (asks the hub)
    }
    else
    {
        s_hwnd = CreateWindowW(AppInfo::kNameW, title.c_str(), WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT,
                               r.right - r.left, r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
        if (s_hwnd && p->fullscreen) SetFullscreen(s_hwnd, true);
    }
    p->ready = s_hwnd ? 1 : -1;
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

bool Window_Create(int width, int height, bool fullscreen)
{
    static WindowParams p;
    p.width = width;
    p.height = height;
    p.fullscreen = fullscreen;
    std::thread(WindowThread, &p).detach();
    while (p.ready == 0) Sleep(1);
    if (p.ready < 0)
    {
        LOG_ERROR("CreateWindow failed ({})", GetLastError());
        return false;
    }
    return true;
}

void* Window_Handle() { return s_hwnd; }

void Window_ClientSize(int& width, int& height)
{
    RECT rc;
    GetClientRect(s_hwnd, &rc);
    width = rc.right - rc.left;
    height = rc.bottom - rc.top;
}

bool Window_TakeResized() { return s_resized.exchange(false); }

void Window_SetFullscreen(bool on) { if (s_hwnd) PostMessageW(s_hwnd, WM_APP_FULLSCREEN, on ? 1 : 0, 0); }
void Window_SetSize(int w, int h) { if (s_hwnd) PostMessageW(s_hwnd, WM_APP_WINDOWSIZE, (WPARAM)w, (LPARAM)h); }

void Window_SetParent(void* parent) { s_parent = (HWND)parent; }

bool Window_Focused()
{
    if (s_parent) return s_childFocus && GetForegroundWindow() == GetAncestor(s_hwnd, GA_ROOT);
    return GetForegroundWindow() == s_hwnd;
}

bool Window_Cursor(int& x, int& y)
{
    POINT pt;
    if (!GetCursorPos(&pt)) return false;
    x = pt.x;
    y = pt.y;
    return true;
}

bool Window_CursorInClient(int x, int y, float& u, float& v)
{
    POINT pt{ x, y };
    RECT rc;
    if (ScreenToClient(s_hwnd, &pt) && GetClientRect(s_hwnd, &rc) && rc.right > 0 && rc.bottom > 0 && pt.x >= 0 && pt.y >= 0 &&
        pt.x < rc.right && pt.y < rc.bottom)
    {
        u = (float)pt.x / rc.right;
        v = (float)pt.y / rc.bottom;
        return true;
    }
    return false;
}
