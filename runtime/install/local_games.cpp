// Experimental games: installed GameCube/Wii discs without a built-in recipe (local_games.h).
#include "local_games.h"
#include "releases.h"
#include "../game.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;

namespace
{
constexpr uint32_t kWiiMagic = 0x5D1C9EA3, kGcMagic = 0xC2339F3D;   // boot.bin 0x18 / 0x1C

// A console's system settings per region (the game ID's fourth character), as
// tools/new_game.py REGIONS: name, area, model, code, video, game, country
struct RegionSettings
{
    char letter;
    const char *name, *area, *model, *code, *video, *game;
    uint8_t country;
};
constexpr RegionSettings kRegions[] = {
    { 'E', "USA", "USA", "RVL-001(USA)", "LU", "NTSC", "US", 0x31 },
    { 'J', "Japan", "JPN", "RVL-001(JPN)", "LJ", "NTSC", "JP", 0x01 },
    { 'K', "Korea", "KOR", "RVL-001(KOR)", "LKM", "NTSC", "KR", 0x88 },
};
// every other letter (P, D, F, S, I, X, Y, ...)
constexpr RegionSettings kEurope = { 0, "Europe", "EUR", "RVL-001(EUR)", "LEH", "PAL", "EU", 0x6E };

const RegionSettings& RegionOf(const std::string& gameId)
{
    for (const RegionSettings& r : kRegions)
        if (gameId.size() > 3 && gameId[3] == r.letter) return r;
    return kEurope;
}

// One experimental game: its strings, and the GameInfo and GameRelease pointing into them
struct LocalGame
{
    std::string id, title, folder, console, gameId;
    GameInfo info{};
    GameRelease release{};
};
// a deque: adding entries never moves the ones there (pointers to them are kept elsewhere)
std::deque<LocalGame> s_games;
bool s_scanned = false;
fs::path s_hubDir;   // LocalGames_SetHubDir (none: no experimental games)

uint32_t Be32(const unsigned char* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

// the header's name is Latin-1 (Shift JIS on Japanese discs: there only its ASCII is kept)
std::string HeaderTitle(const char* p, size_t n, bool japanese)
{
    std::string s;
    for (size_t i = 0; i < n && p[i]; i++)
    {
        unsigned char c = (unsigned char)p[i];
        if (c < 0x80) s += (char)c;
        else if (!japanese) { s += (char)(0xC0 | c >> 6); s += (char)(0x80 | (c & 0x3F)); }
    }
    while (!s.empty() && s.back() == ' ') s.pop_back();
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    return s;
}

bool BuiltIn(const std::string& gameId)
{
    for (size_t i = 0; i < kReleaseCount; i++)
        if (gameId == kReleases[i]->gameId) return true;
    return false;
}

// Adds the experimental games installed under games/*/game/<ID>/ that aren't known yet
void Scan()
{
    s_scanned = true;
    // only the hub has game folders (a one-game program plays its own game only)
    if (kGameCount < 2 || s_hubDir.empty()) return;
    std::error_code ec;
    std::vector<fs::path> folders;
    for (auto& e : fs::directory_iterator(s_hubDir / "games", ec))
        if (e.is_directory(ec)) folders.push_back(e.path());
    std::sort(folders.begin(), folders.end());
    for (const fs::path& folder : folders)
    {
        std::vector<fs::path> installs;
        for (auto& e : fs::directory_iterator(folder / "game", ec))
            if (e.is_directory(ec)) installs.push_back(e.path());
        std::sort(installs.begin(), installs.end());
        for (const fs::path& data : installs)
        {
            DiscHeader disc;
            if (!LocalGames_ReadHeader(data, disc) || BuiltIn(disc.gameId)) continue;
            // a mod release's folder (recomparch_release.txt) isn't a disc of its own
            if (fs::exists(data / kReleaseMarker, ec)) continue;
            bool known = false;
            for (const LocalGame& g : s_games) known |= g.gameId == disc.gameId;
            if (known) continue;
            const RegionSettings& reg = RegionOf(disc.gameId);
            LocalGame& g = s_games.emplace_back();
            g.id = LocalGames_RecipeName(disc.gameId);
            g.title = disc.title.empty() ? disc.gameId : disc.title;
            auto u = folder.filename().u8string();
            g.folder.assign(u.begin(), u.end());
            g.console = disc.console;
            g.gameId = disc.gameId;
            g.info = GameInfo{ g.id.c_str(), g.title.c_str(), reg.name, 0, "", nullptr, 0, nullptr, "core_gc_wii", "",
                               g.console.c_str(), g.folder.c_str(), true };
            uint64_t titleId = 0x0001000000000000ull;
            for (int k = 0; k < 4; k++) titleId |= (uint64_t)(unsigned char)g.gameId[k] << (24 - 8 * k);
            // no file list: nobody has listed this disc's files, so a check of the install
            // only looks at what is there (install/verify.cpp)
            g.release = GameRelease{ g.gameId.c_str(), reg.name, titleId, reg.area, reg.model, reg.code, reg.video,
                                     reg.game, reg.country, nullptr, 0, &g.info };
            // (stderr: this file is also in tools without the program's log; the launcher logs it)
            fprintf(stderr, "experimental game: %s (%s, %s)\n", g.title.c_str(), g.gameId.c_str(), g.console.c_str());
        }
    }
}

void EnsureScanned()
{
    if (!s_scanned) Scan();
}
}   // namespace

bool LocalGames_ReadHeader(const fs::path& data, DiscHeader& out)
{
    std::ifstream f(data / "sys" / "boot.bin", std::ios::binary);
    unsigned char h[0x80] = {};
    if (!f || !f.read((char*)h, sizeof(h))) return false;
    if (Be32(h + 0x18) == kWiiMagic) out.console = "wii";
    else if (Be32(h + 0x1C) == kGcMagic) out.console = "gc";
    else return false;
    out.gameId.assign((const char*)h, 6);
    for (char c : out.gameId)
        if (!std::isalnum((unsigned char)c)) return false;
    out.title = HeaderTitle((const char*)h + 0x20, sizeof(h) - 0x20, out.gameId[3] == 'J');
    return true;
}

std::string LocalGames_RecipeName(const std::string& gameId)
{
    std::string s = "x";
    for (size_t i = 0; i < 4 && i < gameId.size(); i++) s += (char)std::tolower((unsigned char)gameId[i]);
    return s;
}

std::string LocalGames_FolderFor(const DiscHeader& disc)
{
    // CamelCase of its words (letters and digits), as tools/new_game.py app_name
    std::string name, word;
    auto flush = [&] {
        if (word.empty()) return;
        bool upper = std::all_of(word.begin(), word.end(), [](char c) { return !std::islower((unsigned char)c); });
        if (upper && word.size() > 2)   // "MARIO" -> "Mario"
            for (size_t i = 1; i < word.size(); i++) word[i] = (char)std::tolower((unsigned char)word[i]);
        word[0] = (char)std::toupper((unsigned char)word[0]);
        name += word;
        word.clear();
    };
    for (char c : disc.title)
        if (std::isalnum((unsigned char)c) && (unsigned char)c < 0x80) word += c;
        else flush();
    flush();
    if (name.empty()) name = disc.gameId.substr(0, 4);
    if (name.size() > 40) name.resize(40);
    // a built-in game's folder (another region of a game with a recipe), or a folder that
    // holds another game (another region's disc of it, a game of the same name): this one
    // gets its own
    for (size_t i = 0; i < kGameCount; i++)
        if (kGames[i]->folder && name == kGames[i]->folder) return name + "_" + disc.gameId.substr(0, 4);
    std::error_code ec;
    fs::path games = s_hubDir / "games";
    for (auto& e : fs::directory_iterator(games / name / "game", ec))
    {
        DiscHeader other;
        if (LocalGames_ReadHeader(e.path(), other) && other.gameId.substr(0, 4) != disc.gameId.substr(0, 4))
            return name + "_" + disc.gameId.substr(0, 4);
    }
    return name;
}

size_t LocalGames_Count()
{
    EnsureScanned();
    return s_games.size();
}

const GameInfo* LocalGames_Game(size_t i)
{
    EnsureScanned();
    return i < s_games.size() ? &s_games[i].info : nullptr;
}

const GameRelease* LocalGames_Release(size_t i)
{
    EnsureScanned();
    return i < s_games.size() ? &s_games[i].release : nullptr;
}

void LocalGames_Rescan() { Scan(); }

void LocalGames_SetHubDir(const fs::path& dir)
{
    s_hubDir = dir;
    s_scanned = false;   // found there the next time they're asked for
}

fs::path LocalGames_RecipeDir(const GameInfo& game)
{
    return s_hubDir / "games" / std::u8string((const char8_t*)game.folder) / "recipe";
}
