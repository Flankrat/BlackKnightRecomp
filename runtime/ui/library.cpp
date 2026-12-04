// The hub's game folders, scanned in the background (library.h).
#include "library.h"
#include "../install/install.h"
#include "game_art.h"
#include "../log.h"
#include "../platform/platform.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

namespace fs = std::filesystem;

namespace
{
std::mutex s_mutex;
std::thread s_thread;
std::atomic<bool> s_running{ false }, s_stop{ false };
std::vector<LibraryImage> s_result;   // the last finished scan (s_mutex)
bool s_changed = false;               // ... not handed out by Library_Poll yet

fs::path ListFile() { return Platform_UserDir() / "library.txt"; }
fs::path CacheFile() { return Platform_UserDir() / "library_cache.txt"; }

// paths are kept as UTF-8 in the text files
std::string ToUtf8(const fs::path& p)
{
    std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}
fs::path FromUtf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

// The files the installer takes (install.cpp kInstallImageFilter): disc images, and an Xbox
// game's executable in its folder
bool IsGameFile(const fs::path& p)
{
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    static const char* const kExts[] = { ".iso", ".rvz", ".wia", ".wbfs", ".ciso", ".gcz", ".nfs", ".xiso", ".gcm" };
    for (const char* e : kExts)
        if (ext == e) return true;
    std::string name = p.filename().string();
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return name == "default.xex" || name == "default.xbe";
}

// What a file was found to be, by path, with the size and time it had then
struct CacheEntry { uint64_t size; int64_t time; std::string id, title; };

std::map<std::string, CacheEntry> LoadCache()
{
    std::map<std::string, CacheEntry> cache;
    std::ifstream f(CacheFile(), std::ios::binary);
    std::string line;
    // one line per file: path \t size \t time \t id \t title
    while (std::getline(f, line))
    {
        std::vector<std::string> col;
        std::stringstream ss(line);
        for (std::string c; std::getline(ss, c, '\t');) col.push_back(c);
        if (col.size() < 4) continue;
        cache[col[0]] = { std::strtoull(col[1].c_str(), nullptr, 10), std::strtoll(col[2].c_str(), nullptr, 10), col[3],
                          col.size() > 4 ? col[4] : "" };
    }
    return cache;
}

void SaveCache(const std::map<std::string, CacheEntry>& cache)
{
    std::ofstream f(CacheFile(), std::ios::binary | std::ios::trunc);
    for (auto& [path, e] : cache) f << path << '\t' << e.size << '\t' << e.time << '\t' << e.id << '\t' << e.title << '\n';
}

void Scan(std::vector<fs::path> folders, bool subfolders)
{
    std::map<std::string, CacheEntry> cache = LoadCache(), seen;
    std::vector<LibraryImage> found;
    std::error_code ec;
    auto visit = [&](const fs::directory_entry& de) {
        if (!de.is_regular_file(ec) || !IsGameFile(de.path())) return;
        std::string key = ToUtf8(de.path());
        uint64_t size = de.file_size(ec);
        int64_t time = (int64_t)de.last_write_time(ec).time_since_epoch().count();
        CacheEntry e;
        auto it = cache.find(key);
        if (it != cache.end() && it->second.size == size && it->second.time == time)
            e = it->second;
        else
        {
            // not seen before (or changed): open it for its game ID and header name
            e = { size, time, Install_GameId(de.path()), Install_GameTitle(de.path()) };
            // (tabs and line breaks can't go in the cache's lines)
            std::replace_if(e.title.begin(), e.title.end(), [](char c) { return c == '\t' || c == '\n' || c == '\r'; }, ' ');
        }
        seen[key] = e;
        if (e.id.empty()) return;
        GameArt_FromImage(e.id, de.path());   // its banner for the list (GameCube; once)
        found.push_back({ de.path(), e.id, e.title });
    };
    for (const fs::path& dir : folders)
    {
        if (s_stop) return;
        if (subfolders)
        {
            for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; it != end;
                 it.increment(ec))
            {
                if (s_stop) return;
                visit(*it);
            }
        }
        else
            for (const fs::directory_entry& de : fs::directory_iterator(dir, ec))
            {
                if (s_stop) return;
                visit(de);
            }
    }
    SaveCache(seen);
    LOG_INFO("library: {} game files in {} folders", found.size(), folders.size());
    std::lock_guard lk(s_mutex);
    s_result = std::move(found);
    s_changed = true;
}
}   // namespace

std::vector<fs::path> Library_Folders()
{
    std::vector<fs::path> out;
    std::ifstream f(ListFile(), std::ios::binary);
    std::string line;
    // "subfolders=true" / "subfolders=false", then one folder per line
    while (std::getline(f, line))
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line.rfind("subfolders=", 0) == 0) continue;
        out.push_back(FromUtf8(line));
    }
    return out;
}

bool Library_Subfolders()
{
    std::ifstream f(ListFile(), std::ios::binary);
    std::string line;
    while (std::getline(f, line))
        if (line.rfind("subfolders=", 0) == 0) return line.find("true") != std::string::npos;
    return true;   // default: search the folders' subfolders too
}

void Library_SetFolders(const std::vector<fs::path>& folders, bool subfolders)
{
    std::ofstream f(ListFile(), std::ios::binary | std::ios::trunc);
    f << "subfolders=" << (subfolders ? "true" : "false") << '\n';
    for (const fs::path& p : folders) f << ToUtf8(p) << '\n';
}

void Library_StartScan()
{
    Library_Stop();
    std::vector<fs::path> folders = Library_Folders();
    bool subfolders = Library_Subfolders();
    s_stop = false;
    s_running = true;
    s_thread = std::thread([folders, subfolders] {
        Scan(folders, subfolders);
        s_running = false;
    });
}

bool Library_Scanning() { return s_running; }

bool Library_Poll(std::vector<LibraryImage>& out)
{
    std::lock_guard lk(s_mutex);
    if (!s_changed) return false;
    s_changed = false;
    out = s_result;
    return true;
}

void Library_Stop()
{
    s_stop = true;
    if (s_thread.joinable()) s_thread.join();
    s_running = false;
}
