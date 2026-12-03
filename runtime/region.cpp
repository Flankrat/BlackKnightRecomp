#include "region.h"
#include "game.h"
#include "game_addrs.h"
#include "log.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <format>

#ifdef PPC_HOST_DLL
#include "cpu/game_dll.h"
#else
// every game in this build, each a null-terminated list of its releases (generated/games.cpp)
extern const PPCRegionCode* const* const g_ppcGames[];
#endif

namespace
{
// every game's address names (the GA enum); a game without one of them leaves it 0
const char* const kAddrNames[] = {
#define GAME_ADDR_NAME(name) #name,
#include "game_addr_names.inc"
#undef GAME_ADDR_NAME
};
static_assert(std::size(kAddrNames) == (size_t)GA::Count);

// the selected release's addresses and overridden originals, indexed by GA
uint32_t s_addrs[(size_t)GA::Count];
PPCFunc s_originals[(size_t)GA::Count];

const GameRelease* s_release = nullptr;
const PPCRegionCode* s_code = nullptr;
}   // namespace

const uint32_t* g_gameAddrs = nullptr;
const PPCFunc* g_ppcOriginals = nullptr;

bool Region_Select(const std::string& gameId, std::string& error)
{
    const GameRelease* rel = Release_Find(gameId);
    if (!rel)
    {
        error = std::format("the installed game ({}) is not one of the supported games: {}", gameId, Game_SupportedList());
        return false;
    }
    // the release's code, in whichever game's table it is
    const PPCRegionCode* code = nullptr;
    std::string built;
#ifdef PPC_HOST_DLL
    // the game's code is a library built on this PC (cpu/game_dll.cpp): just this game's
    const PPCRegionCode* const* dll = GameDll_Load(*rel->gameInfo, error);
    if (!dll) return false;
    const PPCRegionCode* const* const games[] = {dll, nullptr};
    const PPCRegionCode* const* const* g_ppcGames = games;
#endif
    for (const PPCRegionCode* const* const* g = g_ppcGames; *g; g++)
        for (const PPCRegionCode* const* c = *g; *c; c++)
        {
            if (gameId == (*c)->gameId) code = *c;
            built += std::string(built.empty() ? "" : ", ") + (*c)->gameId;
        }
    if (!code)
    {
        error = std::format("this build does not contain the code of {} {} ({}); it was built for {}",
                            rel->gameInfo->title, rel->name, gameId, built.empty() ? "no game" : built);
        return false;
    }
    if (code->deltaCount > PPC_MAX_DELTAS)
    {
        error = "the recompiled code needs more release offsets than PPC_MAX_DELTAS";
        return false;
    }
    // line the game's own address list up with the exe's (the union of all games' names)
    std::fill(std::begin(s_addrs), std::end(s_addrs), 0u);
    std::fill(std::begin(s_originals), std::end(s_originals), nullptr);
    for (uint32_t j = 0; j < code->addrCount; j++)
    {
        size_t i = 0;
        while (i < std::size(kAddrNames) && strcmp(kAddrNames[i], code->addrNames[j]) != 0) i++;
        if (i == std::size(kAddrNames))
        {
            error = std::format("the recompiled code is out of date (unknown game address {}): run tools/build_generated.py",
                                code->addrNames[j]);
            return false;
        }
        s_addrs[i] = code->addrs[j];
        s_originals[i] = code->originals[j];
    }
    s_release = rel;
    s_code = code;
    g_ppcRelease = code->release;
    std::copy_n(code->deltas, code->deltaCount, g_ppcDelta);
    g_gameAddrs = s_addrs;
    g_ppcOriginals = s_originals;
    Game_SetCurrent(rel->gameInfo);
    LOG_INFO("game release: {} {} ({})", rel->gameInfo->title, rel->name, rel->gameId);
    return true;
}

const GameRelease& Region_Current() { return *s_release; }
const PPCRegionCode& Region_Code() { return *s_code; }
bool Region_Selected() { return s_code != nullptr; }

std::string Region_TitleDataDir()
{
    return std::format("/title/{:08x}/{:08x}/data", (uint32_t)(s_release->titleId >> 32), (uint32_t)s_release->titleId);
}
