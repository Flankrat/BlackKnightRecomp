// Code parts of a mod and whether the program was built with them (see code_mods.h; the
// same rules as tools/code_mods.py, which the build uses).
#include "code_mods.h"
#include "../cpu/ppc_context.h"
#include "../platform/sha1.h"
#include "../region.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace
{
std::string Lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)tolower(c); });
    return s;
}

std::string Utf8(const fs::path& p)
{
    auto u = p.generic_u8string();
    return std::string(u.begin(), u.end());
}

std::vector<uint8_t> ReadAll(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

bool In(const std::string& s, std::initializer_list<const char*> list)
{
    for (const char* x : list)
        if (s == x) return true;
    return false;
}
}   // namespace

CodeModInfo CodeMods_Scan(const fs::path& modDir)
{
    CodeModInfo info;
    std::set<std::string> named;   // code parts: paths inside the mod, '/'-separated
    auto add = [&](const std::string& rel, const std::string& what) {
        if (named.insert(rel).second) info.parts.push_back(what + " " + rel);
    };

    // mod.json's "code" names the parts itself
    bool manifest = false;
    std::error_code ec;
    if (fs::exists(modDir / "mod.json", ec))
    {
        try
        {
            std::vector<uint8_t> j = ReadAll(modDir / "mod.json");
            auto m = nlohmann::json::parse(j.begin(), j.end());
            if (m.contains("code") && m["code"].is_object())
            {
                manifest = true;
                const auto& c = m["code"];
                if (c.contains("dol") && c["dol"].is_string()) add(c["dol"].get<std::string>(), "replaces main.dol:");
                for (const char* key : { "patches", "gecko", "hooks" })
                    if (c.contains(key) && c[key].is_array())
                        for (auto& v : c[key])
                            if (v.is_string())
                                add(v.get<std::string>(), !strcmp(key, "patches") ? "patch" :
                                                         !strcmp(key, "gecko") ? "Gecko codes" : "C++ hooks");
            }
        }
        catch (...) {}   // a broken mod.json: the folder's layout decides
    }

    for (auto it = fs::recursive_directory_iterator(modDir, ec); it != fs::recursive_directory_iterator(); it.increment(ec))
    {
        if (ec || !it->is_regular_file(ec)) continue;
        fs::path relPath = it->path().lexically_relative(modDir);
        std::string rel = Utf8(relPath);
        std::string dir = Utf8(relPath.parent_path());           // "" at the top
        std::string low = Lower(Utf8(relPath.filename()));
        std::string ext = Lower(Utf8(relPath.extension()));
        // the mod's own description, read-me and pictures aren't game files
        bool about = dir.empty() && (low == "mod.ini" || low == "mod.json" ||
                                     In(ext, { ".txt", ".md", ".pdf", ".png", ".jpg", ".jpeg", ".url" }));
        if (manifest)
        {
            if (!named.count(rel) && !about) info.assets = true;
            continue;
        }
        if (low == "main.dol" && (dir.empty() || dir == "sys")) add(rel, "replaces main.dol:");
        else if (In(ext, { ".bps", ".ips", ".xdelta", ".vcdiff", ".ups", ".ppf" }) && (dir.empty() || dir == "patches"))
        {
            if (ext == ".bps" || low == "main.dol.ips") add(rel, "patch");
            else info.unsupported.push_back(rel);
        }
        else if ((dir == "gecko" && In(ext, { ".gct", ".txt", ".ini" })) || (dir.empty() && ext == ".gct"))
            add(rel, "Gecko codes");
        else if (dir == "hooks" && ext == ".cpp")
            add(rel, "C++ hooks");
        else if (!about)
            info.assets = true;
    }

    if (!named.empty())
    {
        // std::set sorts the paths bytewise, like the build's sorted() of UTF-8 bytes
        Sha1 h;
        for (const std::string& rel : named)
        {
            h.Update(rel.data(), rel.size());
            h.Update("", 1);
            std::vector<uint8_t> d = ReadAll(modDir / fs::path(std::u8string(rel.begin(), rel.end())));
            if (!d.empty()) h.Update(d.data(), d.size());
        }
        uint8_t out[20];
        h.Final(out);
        for (uint8_t b : out) info.fingerprint += std::format("{:02x}", b);
    }
    return info;
}

CodeModBuild CodeMods_BuildState(const std::string& folder, const CodeModInfo& info)
{
    if (!info.HasCode()) return CodeModBuild::NotNeeded;
    if (!Region_Selected()) return CodeModBuild::Missing;
    const char* built = Region_Code().codeMods;
    std::istringstream in(built ? built : "");
    std::string line;
    bool known = false;
    while (std::getline(in, line))
    {
        size_t eq = line.rfind('=');
        if (eq == std::string::npos || line.substr(0, eq) != folder) continue;
        known = true;
        if (line.substr(eq + 1) == info.fingerprint) return CodeModBuild::BuiltIn;
    }
    return known ? CodeModBuild::Outdated : CodeModBuild::Missing;
}
