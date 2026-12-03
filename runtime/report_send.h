#pragma once
// Sending reports to the developers, only when the player says so.
//
// A crash report (crash_report.h) stays in crash_reports/ on the player's PC. The next time
// the launcher opens, it shows the newest one not yet sent or declined, what is in it, and
// Send / Don't send. The launcher's "Report this game" makes a report of the game picked
// (its log, settings and, for an experimental game, its recipe) with what the player writes,
// and sends it the same way. Sending goes to the project's Sentry (sentry-native, started
// only for that one send and closed again: nothing else is ever sent). Every file of the
// folder is attached except minidump.dmp, which stays on the PC.
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

struct GameRelease;

// A report folder the player hasn't sent or declined yet
struct PendingReport
{
    std::filesystem::path dir;
    std::string kind;    // crash, fatal, hang, unclean (crash_report.h)
    std::string what;    // report.txt's "What happened"
    std::string game;    // report.txt's "Game"
    std::string when;    // report.txt's "When"
    std::vector<std::string> files;   // what sending attaches (folder-relative, '/')
};

// Whether this program can send reports; why not when it can't (Linux for now, a build
// without a project to send to)
bool ReportSend_Available(std::string& why);
// The crash reports from the last two weeks not sent or declined yet, newest first
std::vector<PendingReport> ReportSend_Pending();
// Reads one report folder (its kind, what happened, game, the files sending attaches)
PendingReport ReportSend_Read(const std::filesystem::path& dir);
// Sends a report folder with the player's note (may be empty): blocking, call it from a
// worker thread. Marks the folder sent (sent.txt) when it worked. result: what to show.
bool ReportSend_Send(const std::filesystem::path& dir, const std::string& note, std::string& result);
// The player chose not to send it (declined.txt): it isn't offered again
void ReportSend_Decline(const std::filesystem::path& dir);
// "Report this game": a new report folder (kind "report") for this installed release, with
// the log, settings and an experimental game's recipe; empty if it couldn't be written
std::filesystem::path ReportSend_MakeGameReport(const GameRelease& release, const std::string& dataDir);
