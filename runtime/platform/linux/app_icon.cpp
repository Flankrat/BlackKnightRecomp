// The window icon on Linux: the game's picture the build put next to the program as
// <program>.png (tools/game_icon.py; on Windows it is in the exe instead).
#include "sdl.h"
#include "app_info.h"
#include "../image.h"
#include "../platform.h"

#include <fstream>
#include <iterator>
#include <string>
#include <vector>

void Sdl_SetAppIcon(SDL_Window* window)
{
    std::ifstream f(Platform_ExeDir() / (std::string(AppInfo::kName) + ".png"), std::ios::binary);
    if (!f || !window) return;
    std::vector<char> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> rgba;
    if (!Image_Decode(data.data(), data.size(), w, h, rgba)) return;
    // RGBA bytes in memory order: SDL's ABGR8888 on little-endian machines
    if (SDL_Surface* s = SDL_CreateSurfaceFrom((int)w, (int)h, SDL_PIXELFORMAT_RGBA32, rgba.data(), (int)w * 4))
    {
        SDL_SetWindowIcon(window, s);
        SDL_DestroySurface(s);
    }
}
