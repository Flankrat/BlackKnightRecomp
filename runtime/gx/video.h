#pragma once
#include <cstdint>
#include <d3d11.h>

struct VideoConfig
{
    int windowWidth = 1280;
    int windowHeight = 720;
    int internalScale = 3;     // EFB resolution multiplier
    bool vsync = false;        // the game paces itself from VI interrupts
    bool widescreen = true;    // present 16:9
    int aspectRatio = 0;       // Config::aspectRatio: 0 auto (widescreen), 1 16:9, 2 4:3, 3 stretch, 4 custom
    int customAspectW = 21, customAspectH = 9;
    bool autoAdjustWindow = false;   // the window takes the picture's size (Config::autoAdjustWindow)
    bool showFps = false;
    bool cropCustom = false;         // Config::crop: native pixels off left, right, top, bottom
    int crop[4] = { 0, 0, 0, 0 };
    bool fullscreen = false;
};
struct Config;
// The Display settings the picture uses, from the settings (at start, and on the render thread
// when the hub changed them while the game plays)
void Video_TakeDisplaySettings(const Config& c);

extern VideoConfig g_videoConfig;
extern ID3D11Device* g_device;
extern ID3D11DeviceContext* g_ctx;

bool Video_Init();
// Presents the given texture region (an XFB copy) to the window.
// scale: texture pixels per game pixel (the internal resolution; 1 for an XFB the CPU wrote)
void Video_Present(ID3D11ShaderResourceView* srv, float u0, float v0, float u1, float v1, int scale = 1);
// Applied on the window thread (settings changed while the game runs)
void Video_SetFullscreen(bool on);
void Video_SetWindowSize(int width, int height);
