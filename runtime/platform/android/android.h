#pragma once
// The Android platform (RECOMP_GFX=vulkan, NDK, arm64-v8a): the game runs inside the Kotlin
// app (android/ in the repo), which owns the window, the input and the dialogs, as Dolphin's
// Android app owns them (its NativeLibrary.java and jni/). This side gets them over JNI
// (jni.cpp): the app's folder, the game's surface (window.cpp), the controllers' state
// (input.cpp); audio goes out through AAudio (audio_out.cpp). The POSIX parts (threads,
// time, memory, child processes, crashes) are platform/linux's, which builds here too.
#include "../platform.h"

#include <filesystem>
#include <string>

struct ANativeWindow;
struct _JNIEnv;
class _jclass;

// The Java side, for calls into the app from any thread (attached to the VM when needed):
// this thread's JNI environment and the NativeLibrary class (http.cpp); null without the app
_JNIEnv* Android_Env();
_jclass* Android_NativeClass();

// The app's folder (Context.getFilesDir(), or the folder the player chose): settings, games,
// saves, the shader cache and the log; set before the game starts (NativeLibrary.setAppDir)
std::filesystem::path Android_AppDir();
void Android_SetAppDir(const std::string& dir);

// The app's native library folder (ApplicationInfo.nativeLibraryDir): the only place Android
// lets an app run programs from, so the build kit's Python and clang/lld are there as
// libpython_exe.so and libllvm.so (tools/package_android.sh). Set with the environment the
// kit's scripts need (NativeLibrary.setBuildEnv).
std::filesystem::path Android_NativeDir();

// A message box: the app shows it (NativeLibrary.showMessage, from any thread; it waits for
// the answer). Without the app (no Java VM attached): logged, and the default answer.
MsgResult Android_MessageBox(const std::string& title, const std::string& text, MsgButtons buttons, MsgIcon icon);

// The game's surface from the app's SurfaceView (window.cpp): nullptr while there is none
// (the app in the background); a new one bumps the generation (the swap chain and its Vulkan
// surface are made again)
void Android_SetSurface(ANativeWindow* window);

// A controller's state from the app (input.cpp): PAD_* buttons (input/gamepad.h) and the
// sticks/triggers, as input.h's PadState
void Android_SetPad(int index, bool connected, uint16_t buttons, int16_t lx, int16_t ly, int16_t rx, int16_t ry, uint8_t lt,
                    uint8_t rt);
