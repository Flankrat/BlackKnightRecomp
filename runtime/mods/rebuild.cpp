#include "rebuild.h"
#include "app_info.h"
#include "../log.h"
#include "../platform/platform.h"

#include <format>
#include <fstream>
#include <iterator>

#ifdef _WIN32
#include <process.h>   // _getpid
#define BKR_GETPID _getpid
#else
#include <unistd.h>
#define BKR_GETPID getpid
#endif

namespace fs = std::filesystem;

namespace
{
// CMake writes paths with '/': with the system's separators
fs::path FromUtf8(const char* s) { return fs::path(std::u8string((const char8_t*)s)).make_preferred(); }

std::string Utf8(const fs::path& p)
{
    auto u = p.u8string();
    return std::string(u.begin(), u.end());
}

// the Python that runs the build's tools
fs::path Python()
{
#ifdef _WIN32
    fs::path p = Platform_FindProgram("py");   // the Python launcher (py -3)
    return p.empty() ? Platform_FindProgram("python") : p;
#else
    return Platform_FindProgram("python3");
#endif
}

fs::path StatusFile() { return Platform_UserDir() / "rebuild_status.txt"; }
}   // namespace

bool Rebuild_Available(std::string& why)
{
    std::error_code ec;
    fs::path src = FromUtf8(AppInfo::kSourceDir), build = FromUtf8(AppInfo::kBuildDir);
    if (!fs::exists(src / "tools" / "rebuild.py", ec))
    {
        why = std::format("the source folder it was built from ({}) is not on this PC", AppInfo::kSourceDir);
        return false;
    }
    if (!fs::exists(build / "CMakeCache.txt", ec))
    {
        why = std::format("its build folder ({}) is gone", AppInfo::kBuildDir);
        return false;
    }
    if (Python().empty())
    {
        why = "Python is not installed (the build's tools need it)";
        return false;
    }
    return true;
}

bool Rebuild_Start(const std::string& game, const std::vector<fs::path>& mods, std::string& error)
{
    if (!Rebuild_Available(error)) return false;
    fs::path src = FromUtf8(AppInfo::kSourceDir), py = Python(), user = Platform_UserDir();
#ifdef _WIN32
    fs::path exe = Platform_ExeDir() / (std::string(AppInfo::kName) + ".exe");
#else
    fs::path exe = Platform_ExeDir() / AppInfo::kName;
#endif
    std::vector<std::string> args;
    if (py.stem() == "py") args.push_back("-3");
    args.insert(args.end(), { Utf8(src / "tools" / "rebuild.py"), "--game", game, "--build",
                              Utf8(FromUtf8(AppInfo::kBuildDir)), "--out", Utf8(FromUtf8(AppInfo::kOutDir)), "--exe",
                              Utf8(exe), "--pid", std::to_string(BKR_GETPID()),
                              "--status", Utf8(StatusFile()), "--log", Utf8(user / "rebuild.log") });
    for (auto& m : mods)
    {
        args.push_back("--mod");
        args.push_back(Utf8(m));
    }
    std::error_code ec;
    fs::remove(StatusFile(), ec);   // an older outcome
    LOG_INFO("rebuild: {} with {} code mod(s), from {}", game, mods.size(), AppInfo::kSourceDir);
    return Platform_StartProgram(py, args, src, user / "rebuild.log", error);
}

std::string Rebuild_TakeStatus(bool& ok)
{
    std::ifstream f(StatusFile(), std::ios::binary);
    if (!f) return {};
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    f.close();
    std::error_code ec;
    fs::remove(StatusFile(), ec);   // shown once
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    // "ok <message>" or "failed <message>"
    ok = text.rfind("ok ", 0) == 0;
    size_t space = text.find(' ');
    return space == std::string::npos ? text : text.substr(space + 1);
}
