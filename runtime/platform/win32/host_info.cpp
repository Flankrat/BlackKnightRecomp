// What crash reports (crash_report.cpp) need from Windows: the computer in a few lines,
// process ids and a small minidump.
#include "../../log.h"

#include <filesystem>
#include <string>
#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")

extern std::string g_gpuDescription;   // renderer: the graphics card (crash_report.cpp)
DWORD g_crashThreadId = 0;             // the thread that faulted (set by the crash handler)

static std::string RegString(HKEY root, const char* key, const char* value)
{
    char buf[256];
    DWORD size = sizeof(buf);
    if (RegGetValueA(root, key, value, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) return "";
    return buf;
}

std::string Platform_HostSummary()
{
    std::string s;
    // Windows version: RtlGetVersion tells the truth (GetVersionEx lies to unmanifested programs)
    RTL_OSVERSIONINFOW v{ sizeof(v) };
    using RtlGetVersionFn = LONG(WINAPI*)(RTL_OSVERSIONINFOW*);
    if (auto fn = (RtlGetVersionFn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")) fn(&v);
    std::string product = RegString(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", "ProductName");
    std::string display = RegString(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", "DisplayVersion");
    // Windows 11 still says "Windows 10" in ProductName; the build number tells them apart
    if (v.dwBuildNumber >= 22000 && product.find("Windows 10") == 0) product.replace(8, 2, "11");
    s += std::format("  system:    {} {} (build {})\n", product.empty() ? "Windows" : product, display, v.dwBuildNumber);
    using WineVersionFn = const char*(__cdecl*)();
    if (auto wine = (WineVersionFn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version"))
        s += std::format("  Wine:      {}\n", wine());
    std::string cpu = RegString(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", "ProcessorNameString");
    s += std::format("  processor: {} ({} threads)\n", cpu.empty() ? "?" : cpu, GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
    MEMORYSTATUSEX m{ sizeof(m) };
    GlobalMemoryStatusEx(&m);
    s += std::format("  memory:    {} MB ({} MB free)\n", m.ullTotalPhys >> 20, m.ullAvailPhys >> 20);
    s += std::format("  graphics:  {}\n", g_gpuDescription.empty() ? "(not started yet)" : g_gpuDescription);
    return s;
}

uint32_t Platform_ProcessId() { return GetCurrentProcessId(); }

bool Platform_ProcessAlive(uint32_t pid)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    DWORD code = 0;
    bool alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
    CloseHandle(h);
    return alive;
}

// A small minidump: the threads' stacks and registers, the loaded modules and the exception,
// no heap or other memory (which would hold the game's data). Opens in Visual Studio/WinDbg
// with the program's .pdb.
bool Platform_WriteMiniDump(const std::filesystem::path& path, void* exceptionInfo)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    // the report runs on a thread of its own: the dump names the one that faulted
    MINIDUMP_EXCEPTION_INFORMATION mei{ g_crashThreadId ? g_crashThreadId : GetCurrentThreadId(), (EXCEPTION_POINTERS*)exceptionInfo, FALSE };
    BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f,
                                (MINIDUMP_TYPE)(MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules),
                                exceptionInfo ? &mei : nullptr, nullptr, nullptr);
    CloseHandle(f);
    return ok;
}
