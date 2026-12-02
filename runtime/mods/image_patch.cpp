#include "image_patch.h"
#include "../install/install.h"
#include "../log.h"
#include "patch_apply.h"

#include <format>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;

namespace
{
bool ReadAll(const fs::path& p, std::vector<uint8_t>& out)
{
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

bool WriteAll(const fs::path& p, const std::vector<uint8_t>& data)
{
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary);
    f.write((const char*)data.data(), (std::streamsize)data.size());
    return (bool)f;
}

std::string Utf8(const fs::path& p)
{
    auto u = p.u8string();
    return std::string(u.begin(), u.end());
}
}   // namespace

fs::path ImagePatch_SourceImage(const fs::path& installDir) { return Install_SourceImage(installDir); }

std::string ImagePatch_SetSourceImage(const fs::path& installDir, const fs::path& image, const std::string& gameId)
{
    std::string id = Install_GameId(image);
    if (id.empty()) return "That file is not a disc image the program can read.";
    if (id != gameId) return std::format("That disc image is {}, not the installed game ({}).", id, gameId);
    if (!Install_SetSourceImage(installDir, image)) return "Cannot write to the game's install folder.";
    LOG_INFO("mods: disc image for whole-image patches: {}", Utf8(image));
    return {};
}

std::vector<std::string> ImagePatch_Convert(const fs::path& image, const fs::path& installDir,
                                            const std::vector<ImagePatchJob>& jobs, std::atomic<bool>* cancel)
{
    std::vector<std::string> why(jobs.size());
    std::vector<uint8_t> iso, dol, patch, out;
    std::string error;
    LOG_INFO("mods: reading {} for {} whole-image patch(es)", Utf8(image), jobs.size());
    if (!Install_ReadIso(image, iso, error, cancel))
    {
        for (auto& w : why) w = "cannot read your disc image: " + error;
        return why;
    }
    ReadAll(installDir / "sys" / "main.dol", dol);
    for (size_t i = 0; i < jobs.size(); i++)
    {
        PatchFormat fmt = Patch_FormatOf(Utf8(jobs[i].patch.filename()));
        if (!ReadAll(jobs[i].patch, patch))
        {
            why[i] = "cannot read the patch";
            continue;
        }
        std::string name = Utf8(jobs[i].patch.filename());
        // for the image: the files of the patched image that differ from the install
        auto forImage = [&](std::string& err) {
            if (!Patch_Apply(fmt, patch, iso, out, err)) return false;
            std::vector<std::string> changed;
            if (!Install_DiffIso(out, installDir, jobs[i].outDir, changed, err, cancel)) return true;   // err says why
            if (changed.empty()) err = "the patched image has the same game files as yours";
            else LOG_INFO("mods: {} changes {} game files", name, changed.size());
            return true;
        };
        // for the program alone (an unnamed main.dol patch): the patched main.dol
        auto forDol = [&](std::string& err) {
            if (dol.empty() || !Patch_Apply(fmt, patch, dol, out, err) || out == dol) return false;
            if (!WriteAll(jobs[i].outDir / "sys" / "main.dol", out)) err = "cannot write the patched main.dol";
            else LOG_INFO("mods: {} is a patch for main.dol", name);
            return true;
        };
        // IPS has no checksums and reaches only the first 16 MB: an unnamed one is far more
        // likely main.dol's, so that is tried first; the other formats refuse a wrong file
        // each returns whether the patch applied; its string is then "" or what went wrong
        // after that, else why it didn't apply
        bool ips = fmt == PatchFormat::Ips;
        std::string first, second;
        if (ips ? forDol(first) : forImage(first))
            why[i] = first;
        else if (ips ? forImage(second) : forDol(second))
            why[i] = second;
        else
            why[i] = !first.empty() ? first : !second.empty() ? second : "it doesn't fit your disc image";
        out.clear();
        out.shrink_to_fit();   // an image's worth of memory
    }
    return why;
}
