// The game's recompiled code as a library of its own (game_dll.h). The program hands the
// library its functions (PPCHostApi) and gets the releases' code and the addresses of the
// variables the code shares with the runtime (PPCGameModule).
#include "game_dll.h"
#include "../game_addrs.h"
#include "../game_folder.h"
#include "../log.h"
#include "../platform/platform.h"

#include <cmath>
#include <cstring>
#include <format>
#include <map>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

// This file works with the shared variables' real names (ppc_context.h maps them to the
// library's for the rest of the runtime)
#undef g_ppcIrqPending
#undef g_tasProbe
#undef g_ppcOptions
#undef g_ppcRelease
#undef g_ppcDelta
#undef g_ppcModDelta
#undef g_cfgFrameRate

// every recipe's stamp, made with this program (tools/code_stamp.py --cpp, run by CMake;
// empty when the build had no Python)
struct CodeStamp { const char* game; const char* stamp; };
extern const CodeStamp g_codeStamps[];

namespace
{
// The shared variables until a library is loaded (what the runtime sets before that, e.g. the
// frame rate from the settings, is copied into the library when it loads). Same defaults as
// the library's own (game_dll_support.cpp).
volatile uint32_t s_irqPending[1];
uint32_t s_tasProbe[16];
volatile uint8_t s_options[PPC_MAX_OPTIONS];
uint32_t s_release[1];
uint32_t s_delta[PPC_MAX_DELTAS];
uint32_t s_modDelta[PPC_MAX_MOD_DELTAS];
uint32_t s_frameRate[1] = {30};

// the loaded libraries by game (kept until the program ends: their code tables stay in use)
std::map<std::string, const PPCGameModule*> s_loaded;
const PPCGameModule* s_current = nullptr;   // the one the runtime uses now

// the runtime's override of a game function, by name ("ovr_OSReport"; game_addrs.h)
PPCFunc FindOverride(const char* name)
{
    for (const PPCOverrideReg* r = PPCOverrideReg::s_last; r; r = r->next)
        if (!std::strcmp(r->name, name)) return r->fn;
    LOG_ERROR("game code library: it calls {}, which this program doesn't have", name);
    return nullptr;
}
// the C library's rounding, so the library rounds exactly as the program's own code does
double Nearbyint(double x) { return std::nearbyint(x); }
double Trunc(double x) { return std::trunc(x); }
double Ceil(double x) { return std::ceil(x); }
double Floor(double x) { return std::floor(x); }

// what the program hands every library
PPCHostApi MakeApi()
{
    PPCHostApi api{};
    api.version = PPC_HOST_API_VERSION;
    api.size = sizeof(PPCHostApi);
#define PPC_HOST_FILL(r, n, p, a) api.n = &::n;
    PPC_HOST_FUNCS(PPC_HOST_FILL)
#undef PPC_HOST_FILL
    api.nearbyint_ = Nearbyint;
    api.trunc_ = Trunc;
    api.ceil_ = Ceil;
    api.floor_ = Floor;
    api.override_ = FindOverride;
    return api;
}

// Points the runtime at a library's variables, carrying over what they hold now
void UseVars(const PPCGuestVars& vars)
{
#define PPC_GUEST_MOVE(t, n, c) \
    if (vars.n != g_ppcGuest.n) std::memcpy((void*)vars.n, (const void*)g_ppcGuest.n, sizeof(t) * ((c) ? (c) : 1));
    PPC_GUEST_VARS(PPC_GUEST_MOVE)
#undef PPC_GUEST_MOVE
    g_ppcGuest = vars;
}
}   // namespace

// in PPC_GUEST_VARS order
extern "C" PPCGuestVars g_ppcGuest = {s_irqPending, s_tasProbe, s_options, s_release,
                                      s_delta, s_modDelta, s_frameRate};

std::filesystem::path GameDll_Path(const GameInfo& game)
{
#ifdef _WIN32
    const char* ext = ".dll";
#else
    const char* ext = ".so";
#endif
    // the game's own folder in the hub (games/<game>/game_code/), else next to the exe
    return GameFolder_Of(game) / "game_code" / (std::string(game.id) + ext);
}

const PPCRegionCode* const* GameDll_Load(const GameInfo& game, std::string& error)
{
    if (auto it = s_loaded.find(game.id); it != s_loaded.end())
    {
        UseVars(it->second->vars);
        s_current = it->second;
        return it->second->codes;
    }
    std::filesystem::path path = GameDll_Path(game);
    if (!std::filesystem::exists(path))
    {
        error = std::format("the game's code is not built yet ({})", path.string());
        return nullptr;
    }
    // load it and find its entry point
    using InitFn = const PPCGameModule* (*)(const PPCHostApi*);
#ifdef _WIN32
    HMODULE lib = LoadLibraryW(path.wstring().c_str());
    InitFn init = lib ? (InitFn)GetProcAddress(lib, "RecompGame_Init") : nullptr;
    std::string why = lib ? "" : std::format("error {}", GetLastError());
#else
    void* lib = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    InitFn init = lib ? (InitFn)dlsym(lib, "RecompGame_Init") : nullptr;
    std::string why = lib ? "" : dlerror();
#endif
    if (!init)
    {
        error = std::format("the game's code ({}) can't be loaded{}; build it again", path.string(),
                            why.empty() ? "" : " (" + why + ")");
        return nullptr;
    }
    static const PPCHostApi api = MakeApi();
    const PPCGameModule* m = init(&api);
    if (!m || m->version != PPC_GAME_MODULE_VERSION || m->size != sizeof(PPCGameModule))
        error = std::format("the game's code ({}) was built for another version of this program; build it again",
                            path.string());
    else if (m->error)
        error = std::format("the game's code ({}): {}", path.string(), m->error);
    if (!error.empty()) return nullptr;   // (left loaded: unloading code that ran is not worth the risk)
    LOG_INFO("game code: {} ({})", path.string(), m->codeStamp ? m->codeStamp : "no stamp");
    s_loaded[game.id] = m;
    UseVars(m->vars);
    s_current = m;
    if (GameDll_Outdated(game))
        LOG_WARN("game code: made from other scripts or recipes than this program; build it again");
    return m->codes;
}

bool GameDll_Outdated(const GameInfo& game)
{
    auto it = s_loaded.find(game.id);
    if (it == s_loaded.end()) return false;
    for (const CodeStamp* s = g_codeStamps; s->game; s++)
        if (!std::strcmp(s->game, game.id))
            return !it->second->codeStamp || std::strcmp(s->stamp, it->second->codeStamp) != 0;
    return false;   // this program has no stamp for it
}

uint32_t* GameDll_CallCounts() { return s_current ? s_current->callCounts : nullptr; }

std::filesystem::path GameDll_IconPath(const char* ext)
{
    // the game being played, else a one-game program's game (a window before a game is
    // picked); a program for several games shows its own icon until then
    const GameInfo* game = Game_Current();
    if (!game && kGameCount == 1) game = kGames[0];
    if (!game) return {};
    std::filesystem::path p = GameDll_Path(*game).replace_extension(ext);
    std::error_code ec;
    return std::filesystem::exists(p, ec) ? p : std::filesystem::path();
}
