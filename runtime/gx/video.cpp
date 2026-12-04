// D3D11 device and presentation (the window itself is the platform's, platform/window.h).
#include "video.h"
#include "../config.h"
#include "../log.h"
#include "../platform/platform.h"
#include "../platform/window.h"
#include "../ui/overlay.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <d3dcompiler.h>
#include <dxgi1_2.h>

VideoConfig g_videoConfig;
ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_ctx = nullptr;

static IDXGISwapChain1* s_swapchain = nullptr;
static ID3D11RenderTargetView* s_backbufferRTV = nullptr;
static ID3D11VertexShader* s_blitVS = nullptr;
static ID3D11PixelShader* s_blitPS = nullptr;
static ID3D11SamplerState* s_linearSampler = nullptr;
static ID3D11Buffer* s_blitCB = nullptr;
static ID3D11RasterizerState* s_blitRS = nullptr;
static ID3D11BlendState* s_blitBS = nullptr;
static ID3D11DepthStencilState* s_blitDS = nullptr;
static ID3DBlob* Compile(const char* src, const char* entry, const char* target)
{
    ID3DBlob* blob = nullptr;
    ID3DBlob* err = nullptr;
    HRESULT hr = D3DCompile(src, strlen(src), nullptr, nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &err);
    if (FAILED(hr))
    {
        LOG_ERROR("shader compile failed: {}", err ? (const char*)err->GetBufferPointer() : "?");
        if (err) err->Release();
        return nullptr;
    }
    if (err) err->Release();
    return blob;
}

static const char* kBlitHLSL = R"(
cbuffer C : register(b0) { float4 uvRect; float4 dstRect; };
Texture2D tex : register(t0);
SamplerState samp : register(s0);
struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
V vs(uint id : SV_VertexID) {
    V o;
    float2 t = float2((id << 1) & 2, id & 2) * 0.5;   // 0..1 quad corners (triangle strip of 4)
    t = float2(id & 1, id >> 1);
    o.pos = float4(lerp(dstRect.x, dstRect.z, t.x), lerp(dstRect.y, dstRect.w, t.y), 0, 1);
    o.uv = lerp(uvRect.xy, uvRect.zw, t);
    return o;
}
float4 ps(V i) : SV_Target { return float4(tex.Sample(samp, i.uv).rgb, 1.0); }
)";

static void CreateBackbufferRTV()
{
    ID3D11Texture2D* bb = nullptr;
    s_swapchain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb);
    g_device->CreateRenderTargetView(bb, nullptr, &s_backbufferRTV);
    bb->Release();
}

bool Video_Init()
{
    Platform_LogHost();
    if (!Window_Create(g_videoConfig.windowWidth, g_videoConfig.windowHeight, g_videoConfig.fullscreen)) return false;
    HWND hwnd = (HWND)Window_Handle();

    UINT flags = 0;
#ifdef _DEBUG
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
    // BKR_D3D_NO_DRIVER_THREADS=1: the driver does its work on the calling thread, so a fault
    // in it shows which of our calls caused it (it is otherwise in a driver worker thread)
    if (const char* v = getenv("BKR_D3D_NO_DRIVER_THREADS"); v && *v == '1')
    {
        flags |= D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS;
        LOG_INFO("D3D11: driver threading optimizations off (BKR_D3D_NO_DRIVER_THREADS)");
    }
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, &fl, 1, D3D11_SDK_VERSION, &g_device, nullptr, &g_ctx);
    if (FAILED(hr))
    {
        LOG_ERROR("D3D11CreateDevice failed {:08x}", (uint32_t)hr);
        return false;
    }
    IDXGIDevice* dxgiDev = nullptr;
    g_device->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgiDev);
    IDXGIAdapter* adapter = nullptr;
    dxgiDev->GetAdapter(&adapter);
    IDXGIFactory2* factory = nullptr;
    adapter->GetParent(__uuidof(IDXGIFactory2), (void**)&factory);
    DXGI_ADAPTER_DESC ad;
    adapter->GetDesc(&ad);
    LOG_INFO("D3D11 adapter: {} (feature level {:x})", Platform_Utf8(ad.Description), (uint32_t)g_device->GetFeatureLevel());
    {
        // for crash reports (crash_report.cpp): the card, its memory and the driver version
        extern std::string g_gpuDescription;
        LARGE_INTEGER umd{};
        std::string driver = SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd))
                                 ? std::format(", driver {}.{}.{}.{}", (umd.HighPart >> 16) & 0xFFFF, umd.HighPart & 0xFFFF,
                                               (umd.LowPart >> 16) & 0xFFFF, umd.LowPart & 0xFFFF)
                                 : "";
        g_gpuDescription = std::format("{} ({} MB{}, D3D feature level {:x})", Platform_Utf8(ad.Description),
                                       ad.DedicatedVideoMemory >> 20, driver, (uint32_t)g_device->GetFeatureLevel());
    }

    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = 0;
    sd.Height = 0;
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    hr = factory->CreateSwapChainForHwnd(g_device, hwnd, &sd, nullptr, nullptr, &s_swapchain);
    if (FAILED(hr))
    {
        LOG_ERROR("CreateSwapChainForHwnd failed {:08x}", (uint32_t)hr);
        return false;
    }
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    factory->Release();
    adapter->Release();
    dxgiDev->Release();
    CreateBackbufferRTV();

    ID3DBlob* vs = Compile(kBlitHLSL, "vs", "vs_5_0");
    ID3DBlob* ps = Compile(kBlitHLSL, "ps", "ps_5_0");
    if (!vs || !ps)
    {
        LOG_ERROR("present shaders failed to compile");
        return false;
    }
    g_device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &s_blitVS);
    g_device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &s_blitPS);
    vs->Release();
    ps->Release();
    D3D11_SAMPLER_DESC smp{};
    smp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    smp.AddressU = smp.AddressV = smp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    smp.MaxLOD = D3D11_FLOAT32_MAX;
    g_device->CreateSamplerState(&smp, &s_linearSampler);
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = 32;
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_device->CreateBuffer(&bd, nullptr, &s_blitCB);
    D3D11_RASTERIZER_DESC rs{};
    rs.FillMode = D3D11_FILL_SOLID;
    rs.CullMode = D3D11_CULL_NONE;
    g_device->CreateRasterizerState(&rs, &s_blitRS);
    D3D11_BLEND_DESC bs{};
    bs.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    g_device->CreateBlendState(&bs, &s_blitBS);
    D3D11_DEPTH_STENCIL_DESC ds{};
    g_device->CreateDepthStencilState(&ds, &s_blitDS);
    Overlay_Init(hwnd, g_device, g_ctx);
    return true;
}

void Video_TakeDisplaySettings(const Config& c)
{
    VideoConfig& v = g_videoConfig;
    v.widescreen = c.widescreen;
    v.aspectRatio = c.aspectRatio;
    v.customAspectW = std::max(1, c.customAspectW);
    v.customAspectH = std::max(1, c.customAspectH);
    v.autoAdjustWindow = c.autoAdjustWindow;
    v.showFps = c.showFps;
    v.cropCustom = c.cropCustom;
    for (int i = 0; i < 4; i++) v.crop[i] = c.crop[i];
}

// The shape and part of the picture to show (Display > GameCube / Wii: Aspect ratio, Crop),
// as Dolphin's Presenter (VideoCommon/Present.cpp CalculateDrawAspectRatio, GetCustomCrop,
// AdjustAspectRatioForCustomCrop). texW x texH: the texture region in its pixels, scale of them
// per game pixel. Crops u0..v1 and returns the aspect ratio to show it at (0: fill the window).
static float PictureShape(int texW, int texH, int scale, float& u0, float& v0, float& u1, float& v1)
{
    const VideoConfig& vc = g_videoConfig;
    int mode = vc.aspectRatio;
    float aspect = mode == 4 ? (float)vc.customAspectW / vc.customAspectH
                             : (mode == 1 || (mode == 0 && vc.widescreen)) ? 16.0f / 9.0f : 4.0f / 3.0f;
    if (vc.cropCustom && texW > 0 && texH > 0)
    {
        // the crop is in the game's own pixels (640-ish wide): each side at most what's left
        float gw = (float)texW / scale, gh = (float)texH / scale;
        float l = std::min((float)vc.crop[0], gw), r = std::min((float)vc.crop[1], gw - l);
        float t = std::min((float)vc.crop[2], gh), b = std::min((float)vc.crop[3], gh - t);
        float du = u1 - u0, dv = v1 - v0;
        u0 += du * l / gw;
        u1 -= du * r / gw;
        v0 += dv * t / gh;
        v1 -= dv * b / gh;
        // what's left keeps the picture's pixel shape: the shape changes by the share of the
        // width kept over the share of the height kept
        float kw = (gw - l - r) / gw, kh = (gh - t - b) / gh;
        if (kw > 0 && kh > 0) aspect *= kw / kh;
    }
    return mode == 3 ? 0.0f : aspect;
}

void Video_Present(ID3D11ShaderResourceView* srv, float u0, float v0, float u1, float v1, int scale)
{
    if (Window_TakeResized())
    {
        g_ctx->OMSetRenderTargets(0, nullptr, nullptr);
        if (s_backbufferRTV) s_backbufferRTV->Release();
        s_swapchain->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, 0);
        CreateBackbufferRTV();
    }
    int cw, ch;
    Window_ClientSize(cw, ch);
    float w = (float)std::max(1, cw);
    float h = (float)std::max(1, ch);
    ID3D11RenderTargetView* target = s_backbufferRTV;
    D3D11_VIEWPORT vp{ 0, 0, w, h, 0, 1 };
    g_ctx->RSSetViewports(1, &vp);
    float black[4] = { 0, 0, 0, 1 };
    g_ctx->OMSetRenderTargets(1, &target, nullptr);
    g_ctx->ClearRenderTargetView(target, black);
    if (srv)
    {
        // letterbox to the picture's shape (Display > GameCube / Wii > Aspect ratio, as
        // Dolphin's AspectMode, VideoCommon/VideoConfig.h: Auto follows the game's widescreen
        // setting, Force 16:9 / 4:3, Custom, or Stretch fills the window), cropped if asked
        int texW = 0, texH = 0;
        {
            ID3D11Resource* res = nullptr;
            srv->GetResource(&res);
            ID3D11Texture2D* tex = nullptr;
            if (res && SUCCEEDED(res->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&tex)))
            {
                D3D11_TEXTURE2D_DESC td;
                tex->GetDesc(&td);
                texW = (int)(td.Width * (u1 - u0));
                texH = (int)(td.Height * (v1 - v0));
                tex->Release();
            }
            if (res) res->Release();
        }
        float aspect = PictureShape(texW, texH, std::max(1, scale), u0, v0, u1, v1);
        float dw = w, dh = h;
        if (aspect > 0)
        {
            if (w / h > aspect) dw = h * aspect;
            else dh = w / aspect;
        }
        // Auto-adjust window size (Dolphin's Presenter::AutoAdjustWindowSize: the picture's
        // size at the internal resolution, the shorter side widened to the shape; asked only
        // when it changes, and the window ignores it inside the hub or fullscreen)
        if (g_videoConfig.autoAdjustWindow && texW > 0 && texH > 0)
        {
            float pw = (float)texW, ph = (float)texH;
            // (the part left after the crop, in texture pixels)
            {
                float fu = 1.0f, fv = 1.0f;
                if (g_videoConfig.cropCustom)
                {
                    float gw = (float)texW / std::max(1, scale), gh = (float)texH / std::max(1, scale);
                    fu = std::max(0.0f, gw - g_videoConfig.crop[0] - g_videoConfig.crop[1]) / gw;
                    fv = std::max(0.0f, gh - g_videoConfig.crop[2] - g_videoConfig.crop[3]) / gh;
                }
                pw *= fu;
                ph *= fv;
            }
            float shape = aspect > 0 ? aspect : (g_videoConfig.widescreen ? 16.0f / 9.0f : 4.0f / 3.0f);
            if (ph >= 1 && pw >= 1)
            {
                if (pw / ph >= shape) ph = pw / shape;
                else pw = ph * shape;
            }
            static int lastW = 0, lastH = 0;
            int ww = (int)std::ceil(pw), wh = (int)std::ceil(ph);
            if (ww >= 160 && wh >= 120 && (ww != lastW || wh != lastH))
            {
                lastW = ww;
                lastH = wh;
                Window_SetSize(ww, wh);
            }
        }
        float x0 = (w - dw) / 2, y0 = (h - dh) / 2;
        float cb[8] = { u0, v0, u1, v1,
                        x0 / w * 2 - 1, 1 - y0 / h * 2, (x0 + dw) / w * 2 - 1, 1 - (y0 + dh) / h * 2 };
        D3D11_MAPPED_SUBRESOURCE m;
        g_ctx->Map(s_blitCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
        memcpy(m.pData, cb, sizeof(cb));
        g_ctx->Unmap(s_blitCB, 0);
        g_ctx->IASetInputLayout(nullptr);
        g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        g_ctx->VSSetShader(s_blitVS, nullptr, 0);
        g_ctx->VSSetConstantBuffers(0, 1, &s_blitCB);
        g_ctx->PSSetShader(s_blitPS, nullptr, 0);
        g_ctx->PSSetShaderResources(0, 1, &srv);
        g_ctx->PSSetSamplers(0, 1, &s_linearSampler);
        g_ctx->RSSetState(s_blitRS);
        g_ctx->OMSetBlendState(s_blitBS, nullptr, 0xFFFFFFFF);
        g_ctx->OMSetDepthStencilState(s_blitDS, 0);
        g_ctx->GSSetShader(nullptr, nullptr, 0);
        g_ctx->Draw(4, 0);
        ID3D11ShaderResourceView* nullSrv = nullptr;
        g_ctx->PSSetShaderResources(0, 1, &nullSrv);
    }
    Overlay_Render(w, h);   // in-game notices (interpreter fallback), drawn over the game
    HRESULT hr = s_swapchain->Present(g_videoConfig.vsync ? 1 : 0, 0);
    if (FAILED(hr))
    {
        static int failures = 0;
        if (failures++ < 5)
            LOG_ERROR("Present failed {:08x} (device removed reason {:08x})", (uint32_t)hr, (uint32_t)g_device->GetDeviceRemovedReason());
    }
}

void Video_SetFullscreen(bool on) { Window_SetFullscreen(on); }
void Video_SetWindowSize(int w, int h) { Window_SetSize(w, h); }
