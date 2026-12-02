// Records code that ran in the interpreter (see discovered.h) and makes the player's notice.
#include "discovered.h"
#include "../log.h"
#include "../region.h"
#include "../ios/disc.h"
#include "../platform/platform.h"

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <mutex>
#include <unordered_set>
#include <utility>
#include <vector>

namespace
{
namespace fs = std::filesystem;

std::mutex s_lock;
bool s_loaded = false;                       // the file and main.dol's sections were read
fs::path s_file;                             // recomp_discovered.txt
std::unordered_set<uint32_t> s_known;        // in the file (earlier sessions or this one)
std::unordered_set<uint32_t> s_session;      // noted this session
std::vector<std::pair<uint32_t, uint32_t>> s_text;   // main.dol's code sections [start, end)
std::string s_notice;                        // waiting for the UI
std::atomic<uint32_t> s_addrs{ 0 };

// Where the file goes: the installed game data (tools/build_generated.py reads it there),
// or next to the program when the game runs from a disc image.
fs::path FilePath()
{
    const std::string& data = Disc_DataDir();
    if (!data.empty()) return fs::path(data) / "recomp_discovered.txt";
    return Platform_UserDir() / ("recomp_discovered_" + std::string(Region_Current().gameId) + ".txt");
}

// main.dol's code sections, from its header (7 text offsets, then addresses and sizes)
void ReadText()
{
    const std::string& data = Disc_DataDir();
    if (data.empty()) return;
    std::ifstream f(fs::path(data) / "sys" / "main.dol", std::ios::binary);
    std::vector<uint8_t> h(0x100);
    if (!f.read((char*)h.data(), h.size())) return;
    auto be = [&](size_t o) { return (uint32_t)h[o] << 24 | h[o + 1] << 16 | h[o + 2] << 8 | h[o + 3]; };
    for (int i = 0; i < 7; i++)
        if (uint32_t size = be(0x90 + 4 * i)) s_text.push_back({ be(0x48 + 4 * i), be(0x48 + 4 * i) + size });
}

void Load()
{
    s_loaded = true;
    s_file = FilePath();
    ReadText();
    // "<address> <kind> lr=<address>" lines; # comments
    std::ifstream f(s_file);
    std::string line;
    while (std::getline(f, line))
        if (!line.empty() && line[0] != '#')
            s_known.insert((uint32_t)strtoul(line.c_str(), nullptr, 16));
}

bool InMainText(uint32_t a)
{
    for (auto& [s, e] : s_text)
        if (a >= s && a < e) return true;
    return false;
}
}   // namespace

void Discovered_Note(uint32_t addr, uint32_t lr, DiscoveredKind kind)
{
    std::lock_guard<std::mutex> g(s_lock);
    if (!s_loaded) Load();
    if (!s_session.insert(addr).second) return;   // seen this session
    s_addrs.fetch_add(1, std::memory_order_relaxed);
    if (kind == DiscoveredKind::Loaded && InMainText(addr)) kind = DiscoveredKind::Main;
    bool isNew = s_known.insert(addr).second;
    const char* name = kind == DiscoveredKind::Main ? "main" : kind == DiscoveredKind::Module ? "module" : "loaded";
    if (isNew)
    {
        if (FILE* f = fopen(s_file.string().c_str(), "a"))
        {
            fseek(f, 0, SEEK_END);   // "a" doesn't move there before the first write
            if (ftell(f) == 0)
                fprintf(f, "# Code this game ran in the interpreter (not recompiled). tools/build_generated.py\n"
                           "# recompiles the \"main\" addresses (main.dol's code) on the next build.\n");
            fprintf(f, "%08x %s lr=%08x\n", addr, name, lr);
            fclose(f);
        }
    }
    // the notice: main.dol code each session until a rebuild has it; the rest only when new
    // (a rebuild can't recompile code loaded while playing: telling every time would nag)
    if (kind == DiscoveredKind::Main)
        s_notice = std::format("Code at {:08X} isn't recompiled and ran in the slower interpreter.\n"
                               "It was noted for the build: close the game and rebuild to recompile it.", addr);
    else if (isNew && kind == DiscoveredKind::Module)
        s_notice = std::format("A code module at {:08X} differs from the recompiled one and runs in the slower "
                               "interpreter.\nIf the game's files changed (a mod), close the game and rebuild.", addr);
    else if (isNew)
        s_notice = std::format("Code the game loaded while playing ({:08X}) runs in the slower interpreter.\n"
                               "A rebuild can't recompile it; this is only shown the first time.", addr);
    else
        return;
    LOG_WARN("interpreter: {} code at {:08x} (lr={:08x}){}", name, addr, lr,
             isNew ? std::format(", noted in {}", s_file.string()) : std::string());
}

bool Discovered_TakeNotice(std::string& text)
{
    std::lock_guard<std::mutex> g(s_lock);
    if (s_notice.empty()) return false;
    text = std::move(s_notice);
    s_notice.clear();
    return true;
}

uint32_t Discovered_Count() { return s_addrs.load(std::memory_order_relaxed); }
