#pragma once
// Crash reports: one folder per time the program ended abnormally, with everything that
// helps to find out why and that can be shared: what happened, the program and game
// versions, the computer (system, processor, memory, graphics card), the settings, the log
// and, for a crash of the program itself on Windows, a small minidump (thread stacks and
// registers, no memory contents). No game data goes in: the game's memory dumps
// (hang_dump/) stay where they are and are only named in the report.
//
// Reports go to crash_reports/<program>_<date>_<time>_<kind>/ next to the log:
//   crash     the program itself faulted (access violation, illegal instruction, ...)
//   fatal     an error the program can't go on from (FATAL: the game's own OSPanic/OSFatal,
//             a recompiler gap, ...)
//   hang      no new frame for a few seconds (the watchdog); the game keeps running
//   unclean   the previous session ended without the program noticing (killed, power
//             loss, closed from the task manager): found at the next start, from its log
#include "install/releases.h"

#include <filesystem>
#include <string>

// First thing at startup, before the log is opened (the previous session's log is copied
// into its report before it is overwritten): reports sessions of this program that ended
// without a clean exit, then marks this one as running.
void CrashReport_SessionStart(const std::filesystem::path& userDir);
// This run's log, when it isn't the usual one next to the program (--log): reports copy it.
void CrashReport_SetLogPath(const std::filesystem::path& path);
// The game being played, for the reports (after Region_Select).
void CrashReport_SetGame(const GameRelease& release, const std::string& dataDir);
// A clean exit: called by Platform_ExitProcess / Platform_Terminate, and after a report
// was written for a crash or fatal error.
void CrashReport_SessionEnd();
// Writes a report and returns its folder (empty if it could not be written). what: one
// line (the error); exceptionInfo: the platform's exception record for a minidump
// (Windows EXCEPTION_POINTERS*), or null.
std::filesystem::path CrashReport_Write(const char* kind, const std::string& what, void* exceptionInfo = nullptr);
