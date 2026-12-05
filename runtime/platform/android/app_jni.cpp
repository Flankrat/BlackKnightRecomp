// The app's own screens' calls (NativeLibrary, the app's main process; the game runs in its
// ":game" process, jni.cpp): the installed games, installing one from a disc image with nod, the
// Wii common key, and a game's code library. The same functions the desktop hub uses, on the
// app's folder (android.h Android_AppDir).
#include "android.h"
#include "../../cpu/game_dll.h"
#include "../../game.h"
#include "../../game_folder.h"
#include "../../install/install.h"
#include "../../install/releases.h"
#include "../../install/wii_key.h"
#include "../../log.h"

#include <jni.h>

#include <filesystem>
#include <format>

namespace fs = std::filesystem;

namespace
{
InstallProgress s_progress;

std::string Str(JNIEnv* env, jstring s)
{
    if (!s) return {};
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string out = c ? c : "";
    if (c) env->ReleaseStringUTFChars(s, c);
    return out;
}

std::string U8(const fs::path& p)
{
    std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

fs::path P(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
}   // namespace

#define NATIVE(ret, name) extern "C" JNIEXPORT ret JNICALL Java_io_github_flankrat_recomparch_NativeLibrary_##name

// Every installed game: "data folder \t game folder name \t release ID \t title \t release name
// \t code library path \t 1 if the code library is there"
NATIVE(jobjectArray, listGames)(JNIEnv* env, jclass)
{
    std::vector<std::string> rows;
    for (const fs::path& data : GameFolder_FindInstalls(Android_AppDir() / "game"))
    {
        std::string id = Release_InstalledId(data);
        const GameRelease* r = Release_Find(id);
        if (!r || !r->gameInfo) continue;
        fs::path code = GameDll_PathFor(*r->gameInfo, "");
        std::error_code ec;
        rows.push_back(std::format("{}\t{}\t{}\t{}\t{}\t{}\t{}", U8(data), r->gameInfo->folder ? r->gameInfo->folder : "", id,
                                   r->gameInfo->title, r->name, U8(code), fs::exists(code, ec) ? 1 : 0));
    }
    jobjectArray out = env->NewObjectArray((jsize)rows.size(), env->FindClass("java/lang/String"), nullptr);
    for (jsize i = 0; i < (jsize)rows.size(); i++)
    {
        jstring s = env->NewStringUTF(rows[i].c_str());
        env->SetObjectArrayElement(out, i, s);
        env->DeleteLocalRef(s);
    }
    return out;
}

// Installs the game on the disc image (a path the app can open: /proc/self/fd/<n> for a file
// the player picked) into its folder; blocks (the app's worker thread). "" when it worked,
// else why not ("wii-key: ..." when a Wii game needs the common key first)
NATIVE(jstring, installDisc)(JNIEnv* env, jclass, jstring imagePath)
{
    fs::path image = P(Str(env, imagePath));
    s_progress.done = 0;
    s_progress.total = 0;
    s_progress.cancel = false;
    std::string id = Install_GameId(image), error;
    const GameRelease* r = id.empty() ? nullptr : Release_Find(id);
    if (id.empty()) error = "That file isn't a GameCube or Wii disc image this app can read.";
    else if (!r) error = std::format("{} ({}) isn't one of the games this version can play yet.", Install_GameTitle(image), id);
    else
    {
        fs::path dest = GameFolder_InstallDir(id, Android_AppDir() / "game", r->gameInfo ? r->gameInfo->title : "");
        LOG_INFO("Android: installing {} into {}", id, U8(dest));
        InstallResult res = Install_Run(image, dest, s_progress, error);
        if (res == InstallResult::Ok) error.clear();
        else if (error.empty()) error = "The installation failed (" + std::to_string((int)res) + ").";
        if (!error.empty() && WiiKey_IsMissingError(error)) error = "wii-key: " + error;
    }
    if (!error.empty()) LOG_WARN("Android: install: {}", error);
    return env->NewStringUTF(error.c_str());
}

// [bytes written, bytes in all (0 while unknown)]
NATIVE(jlongArray, installProgress)(JNIEnv* env, jclass)
{
    jlong v[2] = { (jlong)s_progress.done.load(), (jlong)s_progress.total.load() };
    jlongArray a = env->NewLongArray(2);
    env->SetLongArrayRegion(a, 0, 2, v);
    return a;
}

NATIVE(void, installCancel)(JNIEnv*, jclass) { s_progress.cancel = true; }

// The Wii common key from a file the player has (keys.bin or a text file with it): "" when
// saved, else why not
NATIVE(jstring, setWiiKey)(JNIEnv* env, jclass, jstring path)
{
    uint8_t key[16];
    std::string error;
    if (!WiiKey_ParseFile(P(Str(env, path)), key)) error = "That file doesn't hold a Wii common key.";
    else if (!WiiKey_Check(key)) error = "That isn't the Wii common key.";
    else if (WiiKey_Save(key, error)) error.clear();
    return env->NewStringUTF(error.c_str());
}

// A game's code library built elsewhere (for testing until the app builds it itself), copied to
// where the game loads it from: "" when done, else why not
NATIVE(jstring, importGameCode)(JNIEnv* env, jclass, jstring source, jstring codePath)
{
    fs::path to = P(Str(env, codePath));
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    fs::copy_file(P(Str(env, source)), to, fs::copy_options::overwrite_existing, ec);
    return env->NewStringUTF(ec ? ("Couldn't copy it: " + ec.message()).c_str() : "");
}
