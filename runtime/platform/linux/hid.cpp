// Raw HID on Linux through SDL3's built-in hidapi (hidraw). See platform/hid.h.
#include "../hid.h"

#include <SDL3/SDL_hidapi.h>
#include <SDL3/SDL_hints.h>

namespace
{
// SDL's own joystick driver for Wii Remotes would open the same devices and change
// their report mode; the engine drives real remotes itself (input/wiimote_real.cpp).
struct DisableSdlWiiDriver
{
    DisableSdlWiiDriver() { SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_WII, "0"); }
} s_disableSdlWiiDriver;

bool InitOnce()
{
    static const bool ok = SDL_hid_init() == 0;
    return ok;
}
}   // namespace

struct HidDevice
{
    SDL_hid_device* h = nullptr;
};

std::vector<HidDeviceInfo> Hid_Enumerate(uint16_t vendor, uint16_t product)
{
    std::vector<HidDeviceInfo> out;
    if (!InitOnce()) return out;
    SDL_hid_device_info* list = SDL_hid_enumerate(vendor, product);
    for (SDL_hid_device_info* d = list; d; d = d->next)
    {
        HidDeviceInfo i;
        i.path = d->path ? d->path : "";
        i.vendor = d->vendor_id;
        i.product = d->product_id;
        if (d->product_string)
            for (const wchar_t* c = d->product_string; *c; c++) i.name += (char)(*c < 128 ? *c : '?');
        if (!i.path.empty()) out.push_back(i);
    }
    SDL_hid_free_enumeration(list);
    return out;
}

HidDevice* Hid_Open(const std::string& path)
{
    if (!InitOnce()) return nullptr;
    SDL_hid_device* h = SDL_hid_open_path(path.c_str());
    if (!h) return nullptr;
    return new HidDevice{ h };
}

void Hid_Close(HidDevice* dev)
{
    if (!dev) return;
    SDL_hid_close(dev->h);
    delete dev;
}

bool Hid_Write(HidDevice* dev, const uint8_t* data, size_t len)
{
    return dev && SDL_hid_write(dev->h, data, len) >= 0;
}

int Hid_Read(HidDevice* dev, uint8_t* data, size_t size, int timeoutMs)
{
    if (!dev) return -1;
    int n = SDL_hid_read_timeout(dev->h, data, size, timeoutMs);
    return n < 0 ? -1 : n;
}
