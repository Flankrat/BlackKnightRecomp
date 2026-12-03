// The launcher's "Build the game's code" (game_build.h).
#include "game_build.h"
#include "game_dll.h"
#include "app_info.h"
#include "../log.h"
#include "../platform/platform.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <sstream>
#include <vector>

namespace fs = std::filesystem;

namespace
{
// the running build
PlatformChild* s_child = nullptr;
fs::path s_progress, s_status;
bool s_canceled = false;
GameBuildState s_state;
uint64_t s_nextRead = 0;

std::string Utf8(const fs::path& p)
{
    auto u = p.u8string();
    return std::string(u.begin(), u.end());
}

// Where the scripts and the Python to run them are: the kit next to the program (what's
// published), else the source folder the program was built from (a development build).
bool FindKit(fs::path& root, fs::path& python, std::vector<std::string>& pyArgs)
{
    std::error_code ec;
    fs::path exeDir = Platform_ExeDir();
#ifdef _WIN32
    fs::path kitPython = exeDir / "python" / "python.exe";
#else
    fs::path kitPython = exeDir / "python" / "bin" / "python3";
#endif
    pyArgs.clear();
    if (fs::exists(kitPython, ec) && fs::exists(exeDir / "tools" / "build_game_code.py", ec))
    {
        root = exeDir;
        python = kitPython;
        return true;
    }
    root = fs::path(std::u8string((const char8_t*)AppInfo::kSourceDir)).make_preferred();
    if (!fs::exists(root / "tools" / "build_game_code.py", ec)) return false;
#ifdef _WIN32
    python = Platform_FindProgram("py");   // the Python launcher: py -3
    if (!python.empty()) pyArgs.push_back("-3");
    else python = Platform_FindProgram("python");
#else
    python = Platform_FindProgram("python3");
#endif
    return !python.empty();
}

std::string ReadAll(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    return f ? std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()) : std::string();
}

// "<step> <steps> <done> <total> <text>" (tools/build_game_code.py)
void ReadProgress()
{
    std::string line = ReadAll(s_progress);
    if (line.empty()) return;   // not written yet, or being replaced
    std::istringstream in(line);
    int step = 0, steps = 0;
    uint32_t done = 0, total = 0;
    if (!(in >> step >> steps >> done >> total)) return;
    std::string text;
    std::getline(in >> std::ws, text);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    s_state.step = step;
    s_state.steps = steps;
    s_state.done = done;
    s_state.total = total;
    s_state.text = text;
}
}   // namespace

fs::path GameBuild_Log(const GameInfo& game)
{
    return GameDll_Path(game).parent_path() / (std::string(game.id) + "-build.log");
}

bool GameBuild_Available(std::string& why)
{
    fs::path root, python;
    std::vector<std::string> pyArgs;
    if (FindKit(root, python, pyArgs)) return true;
    why = "the tools that build it aren't next to this program (python/ and tools/ are missing)";
    return false;
}

bool GameBuild_Start(const GameInfo& game, std::string& error, const std::vector<fs::path>& mods)
{
    if (s_child)
    {
        error = "it is already being built";
        return false;
    }
    fs::path root, python;
    std::vector<std::string> args;
    if (!FindKit(root, python, args))
    {
        GameBuild_Available(error);
        return false;
    }
    fs::path out = GameDll_Path(game), dir = out.parent_path(), log = GameBuild_Log(game);
    std::error_code ec;
    fs::create_directories(dir, ec);
    s_progress = dir / (std::string(game.id) + "-build.progress");
    s_status = dir / (std::string(game.id) + "-build.status");
    fs::remove(s_progress, ec);
    fs::remove(s_status, ec);
    fs::remove(log, ec);   // this build's output only
    args.insert(args.end(), { Utf8(root / "tools" / "build_game_code.py"), "--game", game.id, "--out", Utf8(out),
                              "--progress", Utf8(s_progress), "--status", Utf8(s_status) });
    for (const fs::path& m : mods) args.insert(args.end(), { "--mod", Utf8(m) });
    s_child = Platform_StartChild(python, args, root, log, error);
    if (!s_child) return false;
    LOG_INFO("game code: building {} with {} code mod(s), with {} (log {})", game.id, mods.size(),
             python.string(), log.string());
    s_canceled = false;
    s_state = GameBuildState{};
    s_state.running = true;
    s_state.step = 1;
    s_state.text = "Starting";
    return true;
}

GameBuildState GameBuild_Poll()
{
    GameBuildState st = s_state;
    s_state.finished = false;   // "finished" is reported once
    if (!s_child) return st;
    uint64_t now = Platform_TickMs();
    if (now >= s_nextRead)   // a few times a second is plenty
    {
        s_nextRead = now + 200;
        ReadProgress();
    }
    int code = 0;
    if (!Platform_ChildDone(s_child, code)) return s_state;
    s_child = nullptr;
    // "ok <message>" / "failed <message>", written last by the script
    std::string status = ReadAll(s_status);
    while (!status.empty() && (status.back() == '\n' || status.back() == '\r')) status.pop_back();
    s_state.running = false;
    s_state.finished = true;
    s_state.ok = code == 0 && status.rfind("ok ", 0) == 0;
    if (s_canceled) s_state.message = "Canceled.";
    else if (status.find(' ') != std::string::npos) s_state.message = status.substr(status.find(' ') + 1);
    else s_state.message = "the build stopped (exit code " + std::to_string(code) + "; see the log)";
    LOG_INFO("game code: build {} ({})", s_state.ok ? "done" : "failed", s_state.message);
    st = s_state;
    s_state.finished = false;
    return st;
}

GameBuildState GameBuild_Peek()
{
    return s_state;
}

void GameBuild_Cancel()
{
    if (!s_child) return;
    s_canceled = true;
    Platform_ChildStop(s_child);
}
