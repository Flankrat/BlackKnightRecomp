// What Android leaves to the Kotlin app (android.h), or doesn't have: the desktop hub's windows
// and dialogs (the app has its own screens), real Wii Remotes over HID/Bluetooth (later: the app's
// Bluetooth), PNG files (texture packs: later). Each answers "not here" so the game's code that
// asks goes on without it.
#include "android.h"
#include "../bluetooth.h"
#include "../hid.h"
#include "../image.h"
#include "../ui.h"
#include "../../log.h"

#include <fstream>

// ---- real Wii Remotes
std::vector<HidDeviceInfo> Hid_Enumerate(uint16_t, uint16_t) { return {}; }
HidDevice* Hid_Open(const std::string&) { return nullptr; }
void Hid_Close(HidDevice*) {}
bool Hid_Write(HidDevice*, const uint8_t*, size_t) { return false; }
int Hid_Read(HidDevice*, uint8_t*, size_t, int) { return -1; }
bool Bt_CanPairForGood() { return false; }
BtScanResult Bt_ScanWiimotes(bool)
{
    BtScanResult r;
    r.error = "Real Wii Remotes aren't supported on Android yet";
    return r;
}

// ---- pictures (image_decode.cpp decodes with the system's libpng/libjpeg where there are any)
void Image_Init() {}
bool Image_LoadPNG(const std::filesystem::path& path, uint32_t& width, uint32_t& height, std::vector<uint8_t>& rgba)
{
    std::ifstream f(path, std::ios::binary);
    std::vector<char> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return !data.empty() && Image_Decode(data.data(), data.size(), width, height, rgba);
}
bool Image_SavePNG(const std::filesystem::path&, uint32_t, uint32_t, const uint32_t*) { return false; }

// ---- the desktop hub's windows and dialogs
void UiBackend_Init(void*) {}
void UiBackend_NewFrame() {}
void UiBackend_Shutdown() {}
void* UiWindow_Create(const char*, int, int) { return nullptr; }
void UiWindow_Show() {}
bool UiWindow_Pump(uint32_t&, uint32_t&) { return false; }
void UiWindow_Destroy() {}
void UiWindow_PlaceChild(void*, int, int, int, int) {}
void UiWindow_SetFullscreen(bool) {}
bool UiWindow_Fullscreen() { return true; }
void UiWindow_SetOnTop(bool) {}
void Shell_OpenUrl(const std::string& url) { LOG_INFO("Android: open {} (from the app)", url); }
void Shell_OpenFolder(const std::filesystem::path&) {}
bool Dialog_PickDiscImage(std::filesystem::path&) { return false; }
bool Dialog_PickZip(std::filesystem::path&, const std::string&) { return false; }
bool Dialog_PickKeyFile(std::filesystem::path&, const std::string&) { return false; }
bool Dialog_PickFolder(std::filesystem::path&, const std::string&) { return false; }
ProgressDialog::ProgressDialog(const std::string&, const std::string&, const std::string&) : impl(nullptr) {}
ProgressDialog::~ProgressDialog() {}
bool ProgressDialog::Update(uint64_t, uint64_t) { return true; }

// ---- sending crash reports (Sentry's native SDK isn't built for Android yet: reports stay in
// crash_reports/ in the app's folder, and the app can share them)
#include "../../report_send.h"

bool ReportSend_Available(std::string& why)
{
    why = "Sending reports from the Android app isn't supported yet (they are saved in its crash_reports folder)";
    return false;
}
std::vector<PendingReport> ReportSend_Pending() { return {}; }
PendingReport ReportSend_Read(const std::filesystem::path&) { return {}; }
bool ReportSend_Send(const std::filesystem::path&, const std::string&, std::string& result)
{
    ReportSend_Available(result);
    return false;
}
void ReportSend_Decline(const std::filesystem::path&) {}
std::filesystem::path ReportSend_MakeGameReport(const GameRelease&, const std::string&) { return {}; }

// ---- the desktop hub's own entry points (main.cpp calls them; the app always starts the game
// with --skip-launcher and an installed game's --data)
bool Launcher_Run(std::string&, const std::string&, const std::filesystem::path&)
{
    LOG_ERROR("Android: the desktop launcher isn't here: the app starts games with --skip-launcher");
    return false;
}
bool InstallUI_Run(const std::filesystem::path&, const std::string&, const std::string&, std::filesystem::path&, bool)
{
    LOG_ERROR("Android: no game is installed (the app installs them)");
    return false;
}
void SettingsUI_SetRelease(const std::string&, const std::string&) {}   // (the app's settings screens)
