// What crash reports (crash_report.cpp) need from Linux: the computer in a few lines and
// process ids. No minidump here (the log has the host backtrace).
#include "../../log.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <signal.h>
#include <string>
#include <thread>
#include <unistd.h>
#include <sys/utsname.h>

extern std::string g_gpuDescription;   // renderer: the graphics card (crash_report.cpp)

// the value of "key" in a "key: value" / "KEY=value" file (/proc/cpuinfo, /etc/os-release)
static std::string FileValue(const char* path, const char* key, char sep)
{
    std::string out;
    if (FILE* f = fopen(path, "r"))
    {
        char line[512];
        size_t n = strlen(key);
        while (fgets(line, sizeof(line), f))
            if (!strncmp(line, key, n))
                if (const char* v = strchr(line, sep))
                {
                    out = v + 1;
                    while (!out.empty() && (out.back() == '\n' || out.back() == '"')) out.pop_back();
                    while (!out.empty() && (out.front() == ' ' || out.front() == '"' || out.front() == '\t')) out.erase(0, 1);
                    break;
                }
        fclose(f);
    }
    return out;
}

std::string Platform_HostSummary()
{
    std::string s;
    utsname u{};
    uname(&u);
    std::string os = FileValue("/etc/os-release", "PRETTY_NAME", '=');
    s += std::format("  system:    {} (kernel {} {})\n", os.empty() ? "Linux" : os, u.release, u.machine);
    std::string cpu = FileValue("/proc/cpuinfo", "model name", ':');
    s += std::format("  processor: {} ({} threads)\n", cpu.empty() ? "?" : cpu, std::thread::hardware_concurrency());
    long pages = sysconf(_SC_PHYS_PAGES), avail = sysconf(_SC_AVPHYS_PAGES), ps = sysconf(_SC_PAGE_SIZE);
    s += std::format("  memory:    {} MB ({} MB free)\n", (long long)pages * ps >> 20, (long long)avail * ps >> 20);
    s += std::format("  graphics:  {}\n", g_gpuDescription.empty() ? "(not started yet)" : g_gpuDescription);
    return s;
}

uint32_t Platform_ProcessId() { return (uint32_t)getpid(); }

bool Platform_ProcessAlive(uint32_t pid) { return kill((pid_t)pid, 0) == 0; }

bool Platform_WriteMiniDump(const std::filesystem::path&, void*) { return false; }
