#pragma once
// Game addresses by name: the union of every game's names (generated/game_addr_names.inc,
// from recipes/<console>/<game>/game_addrs.txt), with the values of the installed release. A name the
// game being played doesn't have is 0 (runtime/region.cpp).
#include "cpu/ppc_context.h"

#include <cstdint>

enum class GA : uint32_t
{
#define GAME_ADDR_NAME(name) name,
#include "game_addr_names.inc"
#undef GAME_ADDR_NAME
    Count
};

extern const uint32_t* g_gameAddrs;     // set by Region_Select
extern const PPCFunc* g_ppcOriginals;

inline uint32_t GameAddr(GA a) { return g_gameAddrs[(uint32_t)a]; }

// Replaces the game function NAME (a func entry of a recipes/<console>/<game>/game_addrs.txt) in every
// release of every game that has it: the recompiled code calls ovr_NAME instead. tools/build_generated.py finds these.
#define PPC_OVERRIDE(name) static_assert(GA::name != GA::Count); PPC_FUNC(ovr_##name)
// Calls the recompiled original of an overridden function (inside a PPC_OVERRIDE body)
#define PPC_ORIGINAL(name) g_ppcOriginals[(uint32_t)GA::name](ctx, base)
