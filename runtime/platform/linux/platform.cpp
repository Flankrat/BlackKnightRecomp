// Process, paths, time, threads and dialogs on Linux (POSIX; SDL3 for message boxes).
#include "../platform.h"
#include "app_info.h"
#include "../../log.h"
#include "../../crash_report.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <fcntl.h>
#include <mutex>
#include <pthread.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;

void Gamepad_StopRumble();
void Window_RunEventLoop();   // platform/linux/window.cpp

static std::vector<std::string> s_args;
static std::string s_sdlError;   // SDL_Init failed (logged once the log is open)

// ---------------------------------------------------------------- process
void Platform_Init(int argc, char** argv)
{
    s_args.assign(argv, argv + argc);
    // dxvk-native presents through SDL3 windows
    setenv("DXVK_WSI_DRIVER", "SDL3", 0);
    // SDL on the main thread: windows and their events stay here (Platform_RunGame)
    SDL_SetAppMetadata(AppInfo::kTitle, nullptr, AppInfo::kName);
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");   // controllers read while unfocused, as XInput
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) s_sdlError = SDL_GetError();
}

static void (*s_game)() = nullptr;

static void* GameThread(void*)
{
    s_game();
    Platform_ExitProcess(0);
}

void Platform_RunGame(void (*game)())
{
    // Guest code runs on a thread with a 256 MiB stack, as the main thread has on Windows
    // (the main guest thread uses the host stack). This thread pumps the window events.
    s_game = game;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 256u << 20);
    pthread_t t;
    if (pthread_create(&t, &attr, GameThread, nullptr) != 0) FATAL("cannot start the game thread");
    pthread_attr_destroy(&attr);
    Window_RunEventLoop();
    Platform_Terminate(0);
}

void Platform_LogHost()
{
    if (FILE* f = fopen("/etc/os-release", "r"))
    {
        char line[256];
        while (fgets(line, sizeof(line), f))
            if (!strncmp(line, "PRETTY_NAME=", 12))
            {
                std::string v = line + 12;
                v.erase(std::remove_if(v.begin(), v.end(), [](char c) { return c == '"' || c == '\n'; }), v.end());
                LOG_INFO("running on {}", v);
            }
        fclose(f);
    }
    if (const char* appimage = getenv("APPIMAGE")) LOG_INFO("AppImage: {}", appimage);
    if (!s_sdlError.empty()) LOG_ERROR("SDL_Init failed: {}", s_sdlError);
    LOG_INFO("SDL {}.{}.{}, video driver {}", SDL_VERSIONNUM_MAJOR(SDL_GetVersion()), SDL_VERSIONNUM_MINOR(SDL_GetVersion()),
             SDL_VERSIONNUM_MICRO(SDL_GetVersion()), SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "(none)");
}

// the program ending on purpose: no crash report for this session (crash_report.h)
void Platform_Terminate(int code)
{
    CrashReport_SessionEnd();
    fflush(stdout);
    _exit(code);
}

void Platform_ExitProcess(int code) { Platform_Terminate(code); }

void Platform_Restart(bool skipLauncher, bool)
{
    // Replace the process image (same PID): a child would outlive us, and an AppImage is
    // unmounted when its first process exits.
    std::vector<std::string> args = s_args;
    if (skipLauncher && std::find(args.begin(), args.end(), "--skip-launcher") == args.end()) args.push_back("--skip-launcher");
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    Gamepad_StopRumble();
    fflush(stdout);
    execv("/proc/self/exe", argv.data());
    LOG_WARN("restart failed ({})", strerror(errno));
    Platform_Terminate(0);
}

bool Platform_ExecProgram(const fs::path& exe, const std::vector<std::string>& args, const fs::path& workDir,
                          std::string& error)
{
    std::string path = exe.string();
    std::vector<std::string> all = { path };
    all.insert(all.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (auto& a : all) argv.push_back(a.data());
    argv.push_back(nullptr);
    if (chdir(workDir.c_str()) != 0)
    {
        error = "cannot enter " + workDir.string() + ": " + strerror(errno);
        return false;
    }
    Gamepad_StopRumble();
    fflush(stdout);
    execv(path.c_str(), argv.data());
    error = "cannot start " + path + ": " + strerror(errno);
    return false;
}

bool Platform_StartProgram(const fs::path& exe, const std::vector<std::string>& args, const fs::path& workDir,
                           const fs::path& log, std::string& error)
{
    fs::path full = exe.has_parent_path() ? exe : Platform_FindProgram(exe.string());
    if (full.empty())
    {
        error = exe.string() + " is not on the PATH";
        return false;
    }
    // everything the child needs, made before fork (only async-signal-safe calls after it)
    std::string path = full.string(), dir = workDir.string(), logPath = log.string();
    std::vector<std::string> all = { path };
    all.insert(all.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (auto& a : all) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = fork();
    if (pid < 0)
    {
        error = std::string("cannot start ") + path + ": " + strerror(errno);
        return false;
    }
    if (pid == 0)
    {
        setsid();   // its own session: it outlives this program
        int fd = open(logPath.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
        int null = open("/dev/null", O_RDONLY);
        if (null >= 0) dup2(null, 0);
        if (fd >= 0)
        {
            dup2(fd, 1);
            dup2(fd, 2);
        }
        if (chdir(dir.c_str()) != 0) _exit(127);
        execv(path.c_str(), argv.data());
        _exit(127);
    }
    return true;
}

struct PlatformChild
{
    pid_t pid;   // also its process group (setsid): stopping the group stops what it started
};

PlatformChild* Platform_StartChild(const fs::path& exe, const std::vector<std::string>& args, const fs::path& workDir,
                                   const fs::path& log, std::string& error)
{
    // everything the child needs, made before fork (only async-signal-safe calls after it)
    std::string path = exe.string(), dir = workDir.string(), logPath = log.string();
    std::vector<std::string> all = { path };
    all.insert(all.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (auto& a : all) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = fork();
    if (pid < 0)
    {
        error = std::string("cannot start ") + path + ": " + strerror(errno);
        return nullptr;
    }
    if (pid == 0)
    {
        setsid();   // its own process group, so Platform_ChildStop reaches its children too
        int fd = open(logPath.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
        int null = open("/dev/null", O_RDONLY);
        if (null >= 0) dup2(null, 0);
        if (fd >= 0)
        {
            dup2(fd, 1);
            dup2(fd, 2);
        }
        if (chdir(dir.c_str()) != 0) _exit(127);
        execv(path.c_str(), argv.data());
        _exit(127);
    }
    return new PlatformChild{ pid };
}

bool Platform_ChildDone(PlatformChild* child, int& exitCode)
{
    int st = 0;
    pid_t r = waitpid(child->pid, &st, WNOHANG);
    if (r == 0) return false;   // still running
    exitCode = r < 0 ? 1 : WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
    delete child;
    return true;
}

void Platform_ChildStop(PlatformChild* child) { kill(-child->pid, SIGTERM); }

fs::path Platform_FindProgram(const std::string& name)
{
    const char* env = getenv("PATH");
    std::string paths = env ? env : "/usr/bin:/bin";
    for (size_t at = 0; at <= paths.size();)
    {
        size_t end = paths.find(':', at);
        if (end == std::string::npos) end = paths.size();
        fs::path p = fs::path(paths.substr(at, end - at)) / name;
        if (end > at && access(p.c_str(), X_OK) == 0) return p;
        at = end + 1;
    }
    return {};
}

// ---------------------------------------------------------------- paths and files
fs::path Platform_ExeDir()
{
    static fs::path dir = [] {
        std::error_code ec;
        fs::path exe = fs::read_symlink("/proc/self/exe", ec);
        return ec ? fs::current_path() : exe.parent_path();
    }();
    return dir;
}

static fs::path XdgDir(const char* var, const char* fallback)
{
    const char* v = getenv(var);
    if (v && *v == '/') return v;
    const char* home = getenv("HOME");
    return fs::path(home ? home : "/tmp") / fallback;
}

fs::path Platform_UserDir()
{
    static fs::path dir = [] {
        fs::path exe = Platform_ExeDir();
        if (!getenv("APPIMAGE") && access(exe.c_str(), W_OK) == 0) return exe;
        fs::path d = XdgDir("XDG_DATA_HOME", ".local/share") / AppInfo::kName;
        std::error_code ec;
        fs::create_directories(d, ec);
        return d;
    }();
    return dir;
}

fs::path Platform_DolphinTextureDir()
{
    const char* home = getenv("HOME");
    fs::path candidates[] = {
        XdgDir("XDG_DATA_HOME", ".local/share") / "dolphin-emu" / "Load" / "Textures",
        fs::path(home ? home : "") / ".dolphin-emu" / "Load" / "Textures",
        fs::path(home ? home : "") / ".var" / "app" / "org.DolphinEmu.dolphin-emu" / "data" / "dolphin-emu" / "Load" / "Textures",
    };
    std::error_code ec;
    for (auto& c : candidates)
        if (fs::is_directory(c, ec)) return c;
    return candidates[0];
}

bool Platform_ReplaceFile(const std::string& from, const std::string& to) { return rename(from.c_str(), to.c_str()) == 0; }

std::string Platform_UiFont()
{
    static const char* const kFonts[] = {
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",   // Debian, Ubuntu
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",            // Arch, SteamOS
        "/usr/share/fonts/google-noto/NotoSans-Regular.ttf",     // Fedora
        "/usr/share/fonts/google-noto-vf/NotoSans[wght].ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/liberation-sans/LiberationSans-Regular.ttf",
    };
    for (const char* f : kFonts)
        if (access(f, R_OK) == 0) return f;
    return {};
}

std::vector<std::string> Platform_UiFallbackFonts()
{
    // the first Noto CJK collection found (all four scripts), then symbols
    static const char* const kCjk[] = {
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",                 // Debian, Ubuntu
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",                      // Arch, SteamOS
        "/usr/share/fonts/google-noto-sans-cjk-vf-fonts/NotoSansCJK-VF.ttc",      // Fedora
        "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
    };
    static const char* const kSymbols[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu/DejaVuSans.ttf",
    };
    std::vector<std::string> fonts;
    auto first = [&](const auto& list) {
        for (const char* f : list)
            if (access(f, R_OK) == 0)
            {
                fonts.push_back(f);
                return;
            }
    };
    first(kCjk);
    first(kSymbols);
    return fonts;
}

std::string Platform_Utf8(const wchar_t* s)
{
    std::string out;
    for (; *s; s++)
    {
        uint32_t c = (uint32_t)*s;
        if (c < 0x80) out += (char)c;
        else if (c < 0x800) { out += (char)(0xC0 | c >> 6); out += (char)(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { out += (char)(0xE0 | c >> 12); out += (char)(0x80 | (c >> 6 & 0x3F)); out += (char)(0x80 | (c & 0x3F)); }
        else { out += (char)(0xF0 | c >> 18); out += (char)(0x80 | (c >> 12 & 0x3F)); out += (char)(0x80 | (c >> 6 & 0x3F)); out += (char)(0x80 | (c & 0x3F)); }
    }
    return out;
}

// ---------------------------------------------------------------- time
static uint64_t NowNs()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

uint64_t Platform_TickMs() { return NowNs() / 1000000; }
uint64_t Platform_PerfCounter() { return NowNs(); }
uint64_t Platform_PerfFrequency() { return 1000000000ull; }

void Platform_SleepMs(uint32_t ms)
{
    timespec ts{ (time_t)(ms / 1000), (long)(ms % 1000) * 1000000 };
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {}
}

// ---------------------------------------------------------------- threads
void Thread_SetName(const char* name)
{
    char n[16];
    snprintf(n, sizeof(n), "%s", name);
    pthread_setname_np(pthread_self(), n);
}

void Thread_SetPriority(ThreadPriority p)
{
    // raising priority needs privileges (fails quietly without them)
    setpriority(PRIO_PROCESS, (id_t)gettid(), p == ThreadPriority::TimeCritical ? -10 : 5);
}

namespace
{
struct Event
{
    std::mutex m;
    std::condition_variable cv;
    bool set = false;
};
}   // namespace

PlatformEvent::PlatformEvent() : impl(new Event()) {}
PlatformEvent::~PlatformEvent() { delete (Event*)impl; }

void PlatformEvent::Set()
{
    Event* e = (Event*)impl;
    {
        std::lock_guard lk(e->m);
        e->set = true;
    }
    e->cv.notify_one();
}

static void WaitNs(Event* e, uint64_t ns, bool infinite)
{
    std::unique_lock lk(e->m);
    if (infinite) e->cv.wait(lk, [&] { return e->set; });
    else e->cv.wait_for(lk, std::chrono::nanoseconds(ns), [&] { return e->set; });
    e->set = false;
}

void PlatformEvent::Wait(uint32_t ms) { WaitNs((Event*)impl, (uint64_t)ms * 1000000, ms == 0xFFFFFFFFu); }

void Platform_TimerThreadSetup()
{
    Thread_SetPriority(ThreadPriority::TimeCritical);
    prctl(PR_SET_TIMERSLACK, 1, 0, 0, 0);   // wake up on time (the default slack is 50 us)
}

void Platform_TimerWait(PlatformEvent& wake, uint64_t hns)
{
    // at most a second at a time (no deadline at all shows up as a huge value)
    WaitNs((Event*)wake.impl, std::clamp<uint64_t>(hns, 10, 10000000) * 100, false);
}

// ---------------------------------------------------------------- memory
void* Platform_AllocPages(size_t bytes)
{
    void* p = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return p == MAP_FAILED ? nullptr : p;
}

// ---------------------------------------------------------------- dialogs
MsgResult Platform_MessageBox(const std::string& title, const std::string& text, MsgButtons buttons, MsgIcon icon)
{
    std::vector<SDL_MessageBoxButtonData> b;
    auto add = [&](MsgResult r, const char* label, SDL_MessageBoxButtonFlags flags) { b.push_back({ flags, (int)r, label }); };
    switch (buttons)
    {
    case MsgButtons::Ok: add(MsgResult::Ok, "OK", SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT); break;
    case MsgButtons::OkCancel:
        add(MsgResult::Ok, "OK", SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT);
        add(MsgResult::Cancel, "Cancel", SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT);
        break;
    case MsgButtons::YesNoCancel:
        add(MsgResult::Yes, "Yes", SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT);
        add(MsgResult::No, "No", 0);
        add(MsgResult::Cancel, "Cancel", SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT);
        break;
    }
    SDL_MessageBoxData d{};
    d.flags = icon == MsgIcon::Error ? SDL_MESSAGEBOX_ERROR : icon == MsgIcon::Question ? SDL_MESSAGEBOX_WARNING : SDL_MESSAGEBOX_INFORMATION;
    d.title = title.c_str();
    d.message = text.c_str();
    d.numbuttons = (int)b.size();
    d.buttons = b.data();
    int pressed = (int)MsgResult::Cancel;
    if (!SDL_ShowMessageBox(&d, &pressed))
    {
        LOG_WARN("cannot show a message box ({}): {}", SDL_GetError(), text);
        return buttons == MsgButtons::Ok ? MsgResult::Ok : MsgResult::Cancel;
    }
    return pressed < 0 ? MsgResult::Cancel : (MsgResult)pressed;
}

void Platform_ErrorBox(const std::string& title, const std::string& text)
{
    if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title.c_str(), text.c_str(), nullptr))
        fprintf(stderr, "%s: %s\n", title.c_str(), text.c_str());
}
