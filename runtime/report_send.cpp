// Sending a report the player chose to send (report_send.h).
#include "report_send.h"
#include "app_info.h"
#include "crash_report.h"
#include "game.h"
#include "log.h"
#include "version.h"
#include "install/releases.h"
#include "platform/platform.h"
#ifndef _WIN32
#include "platform/http.h"
#endif

#include <sentry.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace
{
constexpr const char* kSent = "sent.txt";            // the report was sent (its Sentry event ID)
constexpr const char* kDeclined = "declined.txt";    // the player chose not to send it
constexpr const char* kNote = "note.txt";            // what the player wrote with it
constexpr const char* kMinidump = "minidump.dmp";    // never sent

std::string ReadText(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    return f ? std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()) : std::string();
}

bool WriteText(const fs::path& p, const std::string& s)
{
    std::ofstream f(p, std::ios::binary);
    return f && f.write(s.data(), (std::streamsize)s.size());
}

std::string Utf8(const fs::path& p)
{
    auto u = p.u8string();
    return std::string(u.begin(), u.end());
}

// "Label:   value" from report.txt (crash_report.cpp ReportText), or ""
std::string Field(const std::string& text, const std::string& label)
{
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line))
        if (line.rfind(label + ":", 0) == 0)
        {
            std::string v = line.substr(label.size() + 1);
            v.erase(0, v.find_first_not_of(' '));
            while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
            return v;
        }
    return {};
}

// The kind from the folder name: <program>_<date>_<time>_<kind>[_<n>]
std::string KindOf(const fs::path& dir)
{
    std::string n = Utf8(dir.filename());
    for (const char* k : { "crash", "fatal", "hang", "unclean", "report" })
        if (n.find(std::string("_") + k) != std::string::npos) return k;
    return "report";
}

fs::path ReportsDir() { return Platform_UserDir() / "crash_reports"; }

std::string Dsn()
{
    // SENTRY_DSN: another project, for a test; else the one the program was built with
    if (const char* env = std::getenv("SENTRY_DSN"); env && *env) return env;
    return BKR_SENTRY_DSN;
}

// The game ID inside report.txt's "Game: Title (GGTE01 USA, recipe xggte)"
std::string GameIdOf(const std::string& game)
{
    size_t open = game.rfind('(');
    if (open == std::string::npos || game.size() < open + 7) return {};
    return game.substr(open + 1, 6);
}

#ifndef _WIN32
// Linux sends through this transport, the program's own: Sentry's built-in one would link
// libcurl into the program, which then wouldn't start where libcurl is missing, and the
// program loads libcurl only when it uses the network (platform/linux/http.cpp). Sentry
// hands over each envelope (the event with its attachments); it goes, as Sentry's own
// transports send it, as one POST to the project's envelope endpoint, which the DSN names:
// https://<key>@<host>/<project>  ->  https://<host>/api/<project>/envelope/
// (https://develop.sentry.dev/sdk/data-model/envelopes/ and .../sdk/overview/#authentication)
struct EnvelopeTarget
{
    std::string url, auth;
    bool sent = false;      // the report's envelope was accepted
    std::string error;      // why it wasn't
};

bool ParseDsn(const std::string& dsn, EnvelopeTarget& t)
{
    const std::string scheme = "https://";
    size_t at = dsn.find('@'), slash = dsn.rfind('/');
    if (dsn.rfind(scheme, 0) != 0 || at == std::string::npos || slash == std::string::npos || slash < at) return false;
    std::string key = dsn.substr(scheme.size(), at - scheme.size());
    key = key.substr(0, key.find(':'));   // an old DSN's ":secret" isn't sent
    std::string host = dsn.substr(at + 1, slash - at - 1), project = dsn.substr(slash + 1);
    if (key.empty() || host.empty() || project.empty()) return false;
    t.url = scheme + host + "/api/" + project + "/envelope/";
    t.auth = "X-Sentry-Auth: Sentry sentry_version=7, sentry_key=" + key + ", sentry_client=recomparch/" + g_version;
    return true;
}

void SendEnvelope(sentry_envelope_t* envelope, void* state)
{
    auto& t = *(EnvelopeTarget*)state;
    size_t size = 0;
    char* body = sentry_envelope_serialize(envelope, &size);
    long status = 0;
    std::string error;
    if (!body) error = "the report couldn't be put together";
    else if (Http_Post(t.url, { "Content-Type: application/x-sentry-envelope", t.auth }, body, size, status, error))
        t.sent = true;
    if (!error.empty())
    {
        LOG_WARN("report: sending failed: {}", error);
        t.error = error;
    }
    sentry_free(body);
    sentry_envelope_free(envelope);   // the transport owns each envelope it is given
}
#endif
}   // namespace

bool ReportSend_Available(std::string& why)
{
    if (Dsn().empty())
    {
        why = "this build of the program has nowhere to send reports to";
        return false;
    }
    return true;
}

PendingReport ReportSend_Read(const fs::path& dir)
{
    PendingReport r;
    r.dir = dir;
    r.kind = KindOf(dir);
    std::string text = ReadText(dir / "report.txt");
    r.what = Field(text, "What happened");
    r.game = Field(text, "Game");
    r.when = Field(text, "When");
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec))
    {
        if (!it->is_regular_file(ec)) continue;
        std::string rel = Utf8(fs::relative(it->path(), dir, ec));
        std::replace(rel.begin(), rel.end(), '\\', '/');
        if (rel == kMinidump || rel == kSent || rel == kDeclined) continue;
        r.files.push_back(rel);
    }
    std::sort(r.files.begin(), r.files.end());
    return r;
}

std::vector<PendingReport> ReportSend_Pending()
{
    std::vector<PendingReport> out;
    std::error_code ec;
    auto oldest = fs::file_time_type::clock::now() - std::chrono::hours(24 * 14);
    for (auto& e : fs::directory_iterator(ReportsDir(), ec))
    {
        if (!e.is_directory(ec) || KindOf(e.path()) == "report") continue;
        if (fs::exists(e.path() / kSent, ec) || fs::exists(e.path() / kDeclined, ec)) continue;
        if (!fs::exists(e.path() / "report.txt", ec) || fs::last_write_time(e.path() / "report.txt", ec) < oldest) continue;
        out.push_back(ReportSend_Read(e.path()));
    }
    // newest first (the folder names start with the program and the date and time)
    std::sort(out.begin(), out.end(), [](const PendingReport& a, const PendingReport& b) { return a.dir > b.dir; });
    return out;
}

void ReportSend_Decline(const fs::path& dir)
{
    WriteText(dir / kDeclined, "The player chose not to send this report.\n");
}

fs::path ReportSend_MakeGameReport(const GameRelease& release, const std::string& dataDir)
{
    // the report of a game being played (crash_report.cpp), written on request
    CrashReport_SetGame(release, dataDir);
    return CrashReport_Write("report", std::string("the player's report about ") +
                                           (release.gameInfo ? release.gameInfo->title : release.gameId) +
                                           (release.gameInfo && release.gameInfo->experimental ? " (experimental)" : ""));
}

bool ReportSend_Send(const fs::path& dir, const std::string& note, std::string& result)
{
    if (std::string why; !ReportSend_Available(why))
    {
        result = "It can't be sent from here: " + why + ".";
        return false;
    }
    PendingReport r = ReportSend_Read(dir);
    if (!note.empty()) WriteText(dir / kNote, note + "\n");
    r = ReportSend_Read(dir);   // (with the note)

    // Sentry, for this one report only: no crash handler, no sessions, closed right after
    sentry_options_t* o = sentry_options_new();
    sentry_options_set_dsn(o, Dsn().c_str());
    sentry_options_set_release(o, (std::string("recomparch@") + g_version).c_str());
    sentry_options_set_environment(o, std::string(g_version).find("dirty") != std::string::npos ? "development"
                                                                                                    : "production");
    sentry_options_set_auto_session_tracking(o, 0);
    sentry_options_set_shutdown_timeout(o, 15000);
#ifdef _WIN32
    sentry_options_set_database_pathw(o, (Platform_UserDir() / "crash_reports" / ".sentry").c_str());
    for (const std::string& f : r.files)
        sentry_options_add_attachmentw(o, (dir / fs::path(std::u8string((const char8_t*)f.c_str()))).c_str());
#else
    sentry_options_set_database_path(o, (Platform_UserDir() / "crash_reports" / ".sentry").string().c_str());
    for (const std::string& f : r.files) sentry_options_add_attachment(o, (dir / f).string().c_str());
    // the program's own transport (above); it sends while sentry_capture_event runs
    EnvelopeTarget target;
    if (!ParseDsn(Dsn(), target))
    {
        sentry_options_free(o);
        result = "It can't be sent from here: the address to send it to isn't valid.";
        return false;
    }
    sentry_transport_t* transport = sentry_transport_new(SendEnvelope);
    sentry_transport_set_state(transport, &target);
    sentry_options_set_transport(o, transport);
#endif
    if (sentry_init(o) != 0)
    {
        result = "Sending couldn't start.";
        return false;
    }

    // what happened, as the issue's title; grouped by kind, game and where in its code
    std::string gameId = GameIdOf(r.game);
    std::string text = ReadText(dir / "report.txt");
    std::string where = Field(text, "  lr");
    bool crashKind = r.kind == "crash" || r.kind == "fatal";
    sentry_value_t ev = sentry_value_new_message_event(crashKind ? SENTRY_LEVEL_FATAL
                                                       : r.kind == "report" ? SENTRY_LEVEL_INFO
                                                                            : SENTRY_LEVEL_WARNING,
                                                       "report", (r.kind + ": " + r.what).c_str());
    sentry_value_t tags = sentry_value_new_object();
    sentry_value_set_by_key(tags, "kind", sentry_value_new_string(r.kind.c_str()));
    sentry_value_set_by_key(tags, "game_id", sentry_value_new_string(gameId.c_str()));
    sentry_value_set_by_key(tags, "experimental",
                            sentry_value_new_string(r.what.find("(experimental)") != std::string::npos ||
                                                            r.game.find("recipe x") != std::string::npos
                                                        ? "yes"
                                                        : "no"));
    sentry_value_set_by_key(ev, "tags", tags);
    sentry_value_t extra = sentry_value_new_object();
    sentry_value_set_by_key(extra, "game", sentry_value_new_string(r.game.c_str()));
    if (!note.empty()) sentry_value_set_by_key(extra, "note", sentry_value_new_string(note.c_str()));
    sentry_value_set_by_key(ev, "extra", extra);
    sentry_value_t fp = sentry_value_new_list();
    sentry_value_append(fp, sentry_value_new_string(r.kind.c_str()));
    sentry_value_append(fp, sentry_value_new_string(gameId.c_str()));
    sentry_value_append(fp, sentry_value_new_string(r.kind == "report" ? "" : where.c_str()));
    sentry_value_set_by_key(ev, "fingerprint", fp);
    sentry_uuid_t id = sentry_capture_event(ev);
    char idText[37] = {};
    sentry_uuid_as_string(&id, idText);
    sentry_close();   // sends it (waits up to the shutdown timeout)

    if (sentry_uuid_is_nil(&id))
    {
        result = "It couldn't be sent.";
        return false;
    }
#ifndef _WIN32
    if (!target.sent)
    {
        result = "It couldn't be sent" + (target.error.empty() ? std::string(".") : ": " + target.error + ".");
        return false;
    }
#endif
    WriteText(dir / kSent, std::string("Sent to the developers; report ID ") + idText + "\n");
    LOG_INFO("report {} sent ({})", Utf8(dir.filename()), idText);
    result = std::string("Sent. Thank you! (report ID ") + std::string(idText).substr(0, 8) + ")";
    return true;
}
