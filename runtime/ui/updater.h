#pragma once
// Updates from the project's GitHub releases (the hub; Help > Check for updates): finds a newer
// release for this platform, downloads its package, checks it against the SHA-256 GitHub lists
// for it, unpacks it over the program folder (the player's games, settings and saves aren't in
// the package, so they stay) and starts the new program.
//
// A newer release is a higher version number, or the same version built from another commit
// (a release redone under its version: a fix for players who already have it). Builds that
// aren't a release (a development build: its version isn't a plain vX.Y.Z) don't check by
// themselves.
#include <cstdint>
#include <string>

enum class UpdateState
{
    Idle,          // not checked
    Checking,
    UpToDate,
    Available,     // Updater_Info() says what
    Failed,        // Updater_Error() says why
    Downloading,   // Updater_Progress()
    Installing,
    Ready,         // installed: restart to use it
};

struct UpdateInfo
{
    std::string version;     // its tag, "v0.2.0"
    std::string title;       // the release's name
    std::string notes;       // its notes (Markdown)
    std::string pageUrl;     // the release's page
    std::string published;   // "2026-12-05"
    std::string assetName;   // the package for this platform
    std::string assetUrl;
    std::string sha256;      // as GitHub lists it (lower-case hex), or empty
    uint64_t size = 0;
    bool sameVersion = false;   // a rebuilt release of the version we are
};

// Starts a check on a worker thread (nothing if one runs). manual: also for a development
// build (by version number only).
void Updater_StartCheck(bool manual);
// Whether this build checks by itself (a release build)
bool Updater_IsReleaseBuild();
UpdateState Updater_State();
UpdateInfo Updater_Info();
std::string Updater_Error();
// 0..1 while downloading (or -1 while the size is unknown)
float Updater_Progress();
// Downloads, checks and installs the available update on a worker thread.
void Updater_StartInstall();
void Updater_Cancel();
// The program files an earlier update replaced (in use then) and its download: removed.
// Call at the hub's start.
void Updater_CleanUp();
