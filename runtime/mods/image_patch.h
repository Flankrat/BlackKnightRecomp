#pragma once
// Mods made as a patch for the whole disc image (an .xdelta/.bps/.ups/.ips of the .iso, the
// way many GameCube/Wii mods are shared) become ordinary mods: the patch is applied to the
// user's own image (read as a plain ISO by nod, whatever its format), and the game files the
// patched image has that differ from the install are written out as the mod's files/ (plus
// sys/main.dol when the program changes: a code mod, built in like any other).
// A patch that doesn't fit the image may still be one for main.dol: then that is tried.
// runtime/mods/mod_install.cpp calls this through InstallTargets::imagePatch, so the mod
// installer and its tests don't need the disc reader.
#include <atomic>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

// One patch for the whole image and the folder its files go to.
struct ImagePatchJob
{
    std::filesystem::path patch, outDir;
};

// The image the game in installDir was installed from, when known and still there (else
// empty: the Mods tab asks for it).
std::filesystem::path ImagePatch_SourceImage(const std::filesystem::path& installDir);
// Remembers image as that image after checking it is the installed game (gameId): "" when
// done, else why not.
std::string ImagePatch_SetSourceImage(const std::filesystem::path& installDir, const std::filesystem::path& image,
                                      const std::string& gameId);

// Applies each job's patch to image (read once) and writes the files it changes (compared
// with the install in installDir) below the job's folder. Returns, per job, "" when it was
// applied or why not.
std::vector<std::string> ImagePatch_Convert(const std::filesystem::path& image, const std::filesystem::path& installDir,
                                            const std::vector<ImagePatchJob>& jobs, std::atomic<bool>* cancel = nullptr);
