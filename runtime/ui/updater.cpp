// Updates from GitHub releases (updater.h).
#include "updater.h"
#include "../log.h"
#include "../net/http.h"
#include "../platform/compat.h"
#include "../platform/platform.h"
#include "../version.h"

#include <archive.h>
#include <archive_entry.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <mutex>
#include <regex>
#include <thread>
#include <vector>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace fs = std::filesystem;

namespace
{
// where the releases are (the project's own repository)
constexpr const char* kReleasesApi = "https://api.github.com/repos/Flankrat/RecompArch/releases?per_page=20";

// the package of this platform in a release (tools/package_all.ps1, tools/package_linux_hub.sh)
bool IsOurPackage(const std::string& name)
{
#if defined(_WIN32)
    return name.ends_with("-windows-x64.zip");
#elif defined(__ANDROID__)
    (void)name;
    return false;   // (the Android app updates another way)
#else
    return name.ends_with("-linux-x86_64.tar.xz") || name.ends_with("-linux-x86_64.tar.gz");
#endif
}

std::mutex s_mutex;
UpdateState s_state = UpdateState::Idle;
UpdateInfo s_info;
std::string s_error;
HttpProgress s_progress;
std::atomic<bool> s_busy{ false };

void Set(UpdateState st, const std::string& error = {})
{
    std::lock_guard lk(s_mutex);
    s_state = st;
    s_error = error;
}

// "v1.2.3" -> {1, 2, 3}; false for anything else
bool ParseVersion(const std::string& v, int out[3], bool prefix = false)
{
    // (prefix: a development build's "v0.1.0-5-gabc1234-dirty" counts as v0.1.0)
    static const std::regex re(R"(^v(\d+)\.(\d+)\.(\d+))");
    std::smatch m;
    if (!std::regex_search(v, m, re) || (!prefix && (size_t)m.length(0) != v.size())) return false;
    for (int i = 0; i < 3; i++) out[i] = std::stoi(m[i + 1]);
    return true;
}

int Compare(const int a[3], const int b[3])
{
    for (int i = 0; i < 3; i++)
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

// a path as UTF-8 text (path::string() throws on Windows for names outside the code page)
std::string U8(const fs::path& p)
{
    std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

// the version this build is (test aid: BKR_UPDATE_AS=<version> pretends another, to try an
// update in a development build)
std::string OurVersion()
{
    const char* as = getenv("BKR_UPDATE_AS");
    return as && *as ? as : g_version;
}

bool IsCommit(const std::string& s) { return s.size() == 40 && s.find_first_not_of("0123456789abcdef") == std::string::npos; }

// ------------------------------------------------------------ SHA-256 (FIPS 180-4), to check the download
struct Sha256
{
    uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    uint8_t buf[64];
    size_t used = 0;
    uint64_t bits = 0;
    static uint32_t R(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
    void Block(const uint8_t* p)
    {
        static const uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
            0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
            0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
            0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
            0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
            0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
        uint32_t w[64];
        for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | p[i * 4 + 1] << 16 | p[i * 4 + 2] << 8 | p[i * 4 + 3];
        for (int i = 16; i < 64; i++)
        {
            uint32_t s0 = R(w[i - 15], 7) ^ R(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = R(w[i - 2], 17) ^ R(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; i++)
        {
            uint32_t t1 = hh + (R(e, 6) ^ R(e, 11) ^ R(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            uint32_t t2 = (R(a, 2) ^ R(a, 13) ^ R(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    void Add(const uint8_t* p, size_t n)
    {
        bits += (uint64_t)n * 8;
        while (n)
        {
            size_t take = std::min(n, 64 - used);
            memcpy(buf + used, p, take);
            used += take;
            p += take;
            n -= take;
            if (used == 64) { Block(buf); used = 0; }
        }
    }
    std::string Hex()
    {
        uint64_t total = bits;
        uint8_t pad = 0x80;
        Add(&pad, 1);
        uint8_t zero = 0;
        while (used != 56) Add(&zero, 1);
        uint8_t len[8];
        for (int i = 0; i < 8; i++) len[i] = (uint8_t)(total >> (56 - 8 * i));
        Add(len, 8);
        std::string out;
        for (uint32_t v : h) out += std::format("{:08x}", v);
        return out;
    }
};

bool FileSha256(const fs::path& file, std::string& hex)
{
    std::ifstream f(file, std::ios::binary);
    if (!f) return false;
    Sha256 s;
    std::vector<char> buf(1 << 20);
    while (f)
    {
        f.read(buf.data(), (std::streamsize)buf.size());
        s.Add((const uint8_t*)buf.data(), (size_t)f.gcount());
    }
    hex = s.Hex();
    return true;
}

// ------------------------------------------------------------ check
void CheckWorker(bool manual)
{
    std::string body, error;
    if (!Http_Get(kReleasesApi, body, error))
    {
        LOG_WARN("update check: {}", error);
        Set(UpdateState::Failed, error);
        return;
    }
    int ours[3] = {};
    bool release = ParseVersion(OurVersion(), ours);
    if (!release && !ParseVersion(OurVersion(), ours, true))
        memset(ours, 0, sizeof(ours));   // ("dev": every release is newer)
    nlohmann::json list = nlohmann::json::parse(body, nullptr, false);
    if (!list.is_array())
    {
        Set(UpdateState::Failed, "GitHub's answer couldn't be read");
        return;
    }
    // the highest version with a package for this platform; else, for a release build, the
    // same version built from another commit (a release redone under its version)
    UpdateInfo best;
    int bestV[3] = { -1, -1, -1 };
    bool found = false;
    for (const auto& r : list)
    {
        if (!r.is_object() || r.value("draft", false)) continue;
        std::string tag = r.value("tag_name", "");
        int v[3];
        if (!ParseVersion(tag, v)) continue;
        const nlohmann::json* asset = nullptr;
        if (r.contains("assets") && r.at("assets").is_array())
            for (const auto& a : r.at("assets"))
                if (a.is_object() && IsOurPackage(a.value("name", ""))) asset = &a;
        if (!asset) continue;
        int cmp = Compare(v, ours);
        std::string commit = r.value("target_commitish", "");
        bool newer = cmp > 0;
        bool rebuilt = release && cmp == 0 && IsCommit(commit) && IsCommit(g_versionCommit) && commit != g_versionCommit;
        if (!(newer || rebuilt)) continue;
        if (found && Compare(v, bestV) <= 0) continue;
        found = true;
        memcpy(bestV, v, sizeof(v));
        best = {};
        best.version = tag;
        best.title = r.value("name", tag);
        best.notes = r.value("body", "");
        best.pageUrl = r.value("html_url", "");
        best.published = r.value("published_at", "").substr(0, 10);
        best.assetName = (*asset).value("name", "");
        best.assetUrl = (*asset).value("browser_download_url", "");
        best.size = (*asset).value("size", (uint64_t)0);
        std::string digest = (*asset).value("digest", "");
        if (digest.rfind("sha256:", 0) == 0) best.sha256 = digest.substr(7);
        best.sameVersion = cmp == 0;
    }
    (void)manual;
    std::lock_guard lk(s_mutex);
    if (found)
    {
        s_info = best;
        s_state = UpdateState::Available;
        LOG_INFO("update check: {} is available ({}{})", best.version, best.assetName, best.sameVersion ? ", a rebuilt release" : "");
    }
    else
    {
        s_state = UpdateState::UpToDate;
        LOG_INFO("update check: {} is the newest", OurVersion());
    }
}

// ------------------------------------------------------------ install
// A path inside the archive as a relative path, or "" for one that would leave the folder
std::string SafeRelative(const char* name)
{
    if (!name || !*name) return {};
    std::string s = name;
    for (char& c : s)
        if (c == '\\') c = '/';
    if (s[0] == '/' || s.find(':') != std::string::npos) return {};
    std::string out;
    size_t pos = 0;
    while (pos <= s.size())
    {
        size_t next = s.find('/', pos);
        std::string part = s.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
        if (part == "..") return {};
        if (!part.empty() && part != ".") out += (out.empty() ? "" : "/") + part;
        if (next == std::string::npos) break;
        pos = next + 1;
    }
    return out;
}

bool Unpack(const fs::path& file, const fs::path& dest, std::string& error)
{
    archive* a = archive_read_new();
    archive_read_support_format_zip(a);
    archive_read_support_format_tar(a);
    archive_read_support_filter_all(a);   // (xz for the Linux package)
#ifdef _WIN32
    if (archive_read_open_filename_w(a, file.c_str(), 1 << 16) != ARCHIVE_OK)
#else
    if (archive_read_open_filename(a, file.c_str(), 1 << 16) != ARCHIVE_OK)
#endif
    {
        error = std::string("cannot open the package: ") + (archive_error_string(a) ? archive_error_string(a) : "?");
        archive_read_free(a);
        return false;
    }
    bool ok = true;
    std::vector<char> buf(1 << 16);
    archive_entry* e = nullptr;
    int r;
    while ((r = archive_read_next_header(a, &e)) == ARCHIVE_OK || r == ARCHIVE_WARN)
    {
        std::string rel = SafeRelative(archive_entry_pathname_utf8(e) ? archive_entry_pathname_utf8(e) : archive_entry_pathname(e));
        if (rel.empty() || archive_entry_filetype(e) != AE_IFREG) continue;   // (folders come with their files)
        fs::path out = dest / fs::path(std::u8string(rel.begin(), rel.end()));
        std::error_code ec;
        fs::create_directories(out.parent_path(), ec);
        FILE* f = _wfopen(out.c_str(), L"wb");
        if (!f)
        {
            error = "cannot write " + rel;
            ok = false;
            break;
        }
        la_ssize_t n;
        while ((n = archive_read_data(a, buf.data(), buf.size())) > 0)
            if (fwrite(buf.data(), 1, (size_t)n, f) != (size_t)n) { n = -1; break; }
        fclose(f);
        if (n < 0)
        {
            error = "cannot unpack " + rel;
            ok = false;
            break;
        }
#ifndef _WIN32
        chmod(out.c_str(), archive_entry_perm(e) & 0777);   // (the programs stay executable)
#endif
    }
    if (ok && r != ARCHIVE_EOF)
    {
        error = std::string("cannot read the package: ") + (archive_error_string(a) ? archive_error_string(a) : "?");
        ok = false;
    }
    archive_read_free(a);
    return ok;
}

fs::path ReplacedList() { return Platform_ExeDir() / "update_replaced.txt"; }

// Puts every file of the unpacked package in place. A file in use (Windows: the running
// program) can't be replaced, but can be renamed: it goes aside as <name>.old-update and is
// removed at the next start (Updater_CleanUp).
bool Apply(const fs::path& src, const fs::path& root, std::string& error)
{
    std::vector<fs::path> files;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(src, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (it->is_regular_file(ec)) files.push_back(it->path());
    if (files.empty())
    {
        error = "the package is empty";
        return false;
    }
    std::ofstream replaced(ReplacedList(), std::ios::app | std::ios::binary);
    for (const fs::path& f : files)
    {
        fs::path rel = fs::relative(f, src, ec);
        fs::path target = root / rel;
        fs::create_directories(target.parent_path(), ec);
        // the shader key lists grow as the player plays: the package's keys are added to them
        // (the program drops repeated keys when it reads them)
        std::u8string name = rel.filename().u8string();
        if (rel.parent_path().filename() == "shadercache" && std::u8string_view(name).ends_with(u8"_keys.bin") && fs::exists(target, ec))
        {
            std::ifstream in(f, std::ios::binary);
            std::ofstream out(target, std::ios::app | std::ios::binary);
            out << in.rdbuf();
            continue;
        }
        fs::rename(f, target, ec);
        if (!ec) continue;
        fs::path old = target;
        old += ".old-update";
        std::error_code e2;
        fs::remove(old, e2);   // (an earlier update's, if still there)
        fs::rename(target, old, e2);
        if (e2)
        {
            error = "cannot replace " + U8(target) + ": " + ec.message();
            return false;
        }
        replaced << U8(old) << '\n';
        fs::rename(f, target, e2);
        if (e2)
        {
            fs::rename(old, target, ec);   // (put it back)
            error = "cannot replace " + U8(target) + ": " + e2.message();
            return false;
        }
    }
    return true;
}

void InstallWorker(UpdateInfo info)
{
    fs::path root = Platform_ExeDir();
    fs::path work = root / "update";
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work, ec);
    fs::path pkg = work / fs::path(std::u8string(info.assetName.begin(), info.assetName.end()));
    s_progress.done = 0;
    s_progress.total = info.size;
    s_progress.cancel = false;
    Set(UpdateState::Downloading);
    std::string error;
    // (test aid: BKR_UPDATE_PACKAGE=<file> installs that copy of the release's package
    // instead of downloading it; it is still checked against GitHub's SHA-256)
    if (const char* local = getenv("BKR_UPDATE_PACKAGE"); local && *local)
    {
        fs::copy_file(fs::path(std::u8string((const char8_t*)local)), pkg, fs::copy_options::overwrite_existing, ec);
        if (ec)
        {
            Set(UpdateState::Failed, "BKR_UPDATE_PACKAGE: " + ec.message());
            return;
        }
    }
    else if (!Http_Download(info.assetUrl, pkg, error, &s_progress))
    {
        Set(UpdateState::Failed, s_progress.cancel ? "canceled" : error);
        return;
    }
    Set(UpdateState::Installing);
    // the download is what GitHub says the release's file is
    std::string hex;
    if (!info.sha256.empty())
    {
        if (!FileSha256(pkg, hex) || hex != info.sha256)
        {
            LOG_WARN("update: {} has SHA-256 {}, GitHub lists {}", info.assetName, hex, info.sha256);
            Set(UpdateState::Failed, "the download doesn't match the release (it may be damaged): try again");
            return;
        }
    }
    else
        LOG_WARN("update: GitHub lists no SHA-256 for {}: not checked", info.assetName);
    fs::path unpacked = work / "new";
    if (!Unpack(pkg, unpacked, error))
    {
        Set(UpdateState::Failed, error);
        return;
    }
    // the packages hold one folder, RecompArch/
    fs::path src = fs::is_directory(unpacked / "RecompArch", ec) ? unpacked / "RecompArch" : unpacked;
    if (!Apply(src, root, error))
    {
        LOG_ERROR("update: {}", error);
        Set(UpdateState::Failed, error + " (the program may be half updated: download the release again from its page)");
        return;
    }
    LOG_INFO("update: installed {} ({})", info.version, info.assetName);
    Set(UpdateState::Ready);
}
}   // namespace

bool Updater_IsReleaseBuild()
{
    int v[3];
    return ParseVersion(OurVersion(), v);
}

void Updater_StartCheck(bool manual)
{
    if (s_busy.exchange(true)) return;
    Set(UpdateState::Checking);
    std::thread([manual] {
        CheckWorker(manual);
        s_busy = false;
    }).detach();
}

UpdateState Updater_State()
{
    std::lock_guard lk(s_mutex);
    return s_state;
}

UpdateInfo Updater_Info()
{
    std::lock_guard lk(s_mutex);
    return s_info;
}

std::string Updater_Error()
{
    std::lock_guard lk(s_mutex);
    return s_error;
}

float Updater_Progress()
{
    uint64_t total = s_progress.total;
    return total ? (float)((double)s_progress.done / (double)total) : -1.0f;
}

void Updater_StartInstall()
{
    if (Updater_State() != UpdateState::Available || s_busy.exchange(true)) return;
    UpdateInfo info = Updater_Info();
    std::thread([info] {
        InstallWorker(info);
        s_busy = false;
    }).detach();
}

void Updater_Cancel() { s_progress.cancel = true; }

void Updater_CleanUp()
{
    // (the old program may still be exiting: a file that can't go yet stays listed for next time)
    std::error_code ec;
    fs::path list = ReplacedList();
    if (fs::exists(list, ec))
    {
        std::vector<std::string> left;
        {
            std::ifstream f(list, std::ios::binary);
            std::string line;
            while (std::getline(f, line))
            {
                if (line.empty()) continue;
                fs::path p(std::u8string(line.begin(), line.end()));
                fs::remove(p, ec);
                if (ec && fs::exists(p)) left.push_back(line);
            }
        }
        if (left.empty())
            fs::remove(list, ec);
        else
        {
            std::ofstream f(list, std::ios::binary | std::ios::trunc);
            for (const std::string& l : left) f << l << '\n';
        }
    }
    fs::remove_all(Platform_ExeDir() / "update", ec);
}
