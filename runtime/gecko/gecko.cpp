// Gecko codes in the running game: gecko/<game ID>.ini, .txt or .gct next to the program
// (the user folder), run at the start of every frame (runtime/hw/vi.cpp), like the code
// handler on a console. The engine itself is gecko_engine.cpp.
#include "gecko.h"
#include "gecko_engine.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../mods/code_mods.h"
#include "../mods/mods.h"
#include "../platform/platform.h"

#include <algorithm>
#include <cctype>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <utility>

namespace
{
std::unique_ptr<GeckoEngine> s_engine;
std::vector<std::pair<uint32_t, uint32_t>> s_text;   // [start, end) of main.dol's code sections

std::vector<uint8_t> ReadFile(const std::filesystem::path& p)
{
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// the code (.text) sections of the installed main.dol, from its header: 7 offsets,
// then 11 data offsets, 7 + 11 addresses, 7 + 11 sizes (big-endian)
void ReadTextSections(const std::filesystem::path& dol)
{
    s_text.clear();
    std::vector<uint8_t> h = ReadFile(dol);
    if (h.size() < 0x100) return;
    auto be = [&](size_t o) { return (uint32_t)h[o] << 24 | h[o + 1] << 16 | h[o + 2] << 8 | h[o + 3]; };
    for (int i = 0; i < 7; i++)
    {
        uint32_t addr = be(0x48 + 4 * i), size = be(0x90 + 4 * i);
        if (size) s_text.push_back({ addr, addr + size });
    }
}

bool IsCode(uint32_t a)
{
    a = (a & 0x0FFFFFFF) | 0x80000000;   // the uncached mirror holds the same code
    for (auto& [s, e] : s_text)
        if (a >= s && a < e) return true;
    return false;
}

// Insert-assembly codes inside if-blocks that the build compiled in, turned on by the engine
// (keys, see Gecko_HookKey). Written by the engine (VI), read by the game's code on the CPU
// thread: a slot is filled before the count that publishes it.
constexpr int kMaxHooks = 256;
std::atomic<uint32_t> s_hookKeys[kMaxHooks];
std::atomic<int> s_hookCount{ 0 };

void HookActivate(uint32_t key)
{
    int n = s_hookCount.load(std::memory_order_acquire);
    for (int k = 0; k < n; k++)
        if (s_hookKeys[k].load(std::memory_order_relaxed) == key) return;   // on already (stays on)
    if (n >= kMaxHooks) return;
    s_hookKeys[n].store(key, std::memory_order_relaxed);
    s_hookCount.store(n + 1, std::memory_order_release);
    LOG_INFO("Gecko: insert-assembly code {:08X} turned on (it runs if the build compiled it in: the code "
             "file in the recipe's \"gecko\" list or tools/build_generated.py --gecko; the build prints its key)", key);
}
}   // namespace

extern "C" bool Gecko_HookOn(uint32_t key)
{
    int n = s_hookCount.load(std::memory_order_acquire);
    for (int k = 0; k < n; k++)
        if (s_hookKeys[k].load(std::memory_order_relaxed) == key) return true;
    return false;
}

void Gecko_Init(const std::string& gameId, const std::string& dataDir)
{
    s_engine.reset();
    std::filesystem::path dir = Platform_UserDir() / "gecko";
    std::vector<GeckoCode> codes;
    std::string from;
    for (const char* ext : { ".ini", ".txt", ".gct" })
    {
        std::filesystem::path p = dir / (gameId + ext);
        std::error_code ec;
        if (!std::filesystem::exists(p, ec)) continue;
        std::vector<uint8_t> d = ReadFile(p);
        std::vector<GeckoCode> c = std::string(ext) == ".gct" ? Gecko_ParseGct(d, p.filename().string())
                                                              : Gecko_ParseText(std::string(d.begin(), d.end()));
        LOG_INFO("Gecko: {} enabled code(s) in {}", c.size(), p.string());
        for (auto& x : c) codes.push_back(std::move(x));
    }
    // the Gecko codes of the enabled mods (their gecko/ files; code_mods.h), in load order.
    // The parts that change the game's code are in the program only when it was built with
    // the mod; the rest (writes to data, ifs, ...) runs here every frame.
    for (const ModInfo& m : Mods_Loaded())
    {
        if (!m.enabled || !m.forRelease) continue;
        for (const std::string& part : CodeMods_Scan(m.dir).parts)
        {
            if (part.rfind("Gecko codes ", 0) != 0) continue;
            std::string rel = part.substr(12);
            std::filesystem::path p = m.dir / std::filesystem::path(std::u8string(rel.begin(), rel.end()));
            std::string stem = p.stem().string();
            if (stem.size() == 6 && _stricmp(stem.c_str(), gameId.c_str()) != 0 &&
                std::all_of(stem.begin(), stem.end(), [](unsigned char ch) { return isalnum(ch) != 0; }))
                continue;   // a Dolphin <game ID>.ini for another release
            std::vector<uint8_t> d = ReadFile(p);
            std::vector<GeckoCode> c = Gecko_ParseGct(d, m.title);
            if (c.empty()) c = Gecko_ParseText(std::string(d.begin(), d.end()));
            for (auto& x : c) x.name = m.title + ": " + x.name;
            LOG_INFO("Gecko: {} enabled code(s) from the mod {} ({})", c.size(), m.title, rel);
            for (auto& x : c) codes.push_back(std::move(x));
        }
    }
    if (codes.empty()) return;
    ReadTextSections(std::filesystem::path(dataDir) / "sys" / "main.dol");

    GeckoMemory m;
    m.read8 = [](uint32_t a) { return Read8(a); };
    m.read16 = [](uint32_t a) { return Read16(a); };
    m.read32 = [](uint32_t a) { return Read32(a); };
    m.write8 = [](uint32_t a, uint8_t v) { Write8(a, v); };
    m.write16 = [](uint32_t a, uint16_t v) { Write16(a, v); };
    m.write32 = [](uint32_t a, uint32_t v) { Write32(a, v); };
    m.isCode = IsCode;
    m.hookOn = HookActivate;
    s_engine = std::make_unique<GeckoEngine>(std::move(m));
    s_engine->SetCodes(std::move(codes));
}

void Gecko_RunFrame()
{
    if (!s_engine) return;
    for (auto& p : s_engine->RunFrame()) LOG_WARN("Gecko: {}", p);
}
