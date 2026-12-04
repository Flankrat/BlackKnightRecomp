// Banner pictures for the hub's game list (game_art.h).
#include "game_art.h"
#include "../install/install.h"
#include "../platform/platform.h"

#include <fstream>
#include <iterator>

namespace fs = std::filesystem;

namespace
{
fs::path ArtPath(const std::string& gameId) { return Platform_UserDir() / "library_art" / (gameId + ".rgba"); }

// A GameCube texture colour in the RGB5A3 format: opaque RGB555 when the top bit is set,
// else 3 bits of alpha and RGB444 (as Dolphin's TextureDecoder, and tools/game_icon.py)
void Rgb5a3(uint16_t v, uint8_t* out)
{
    auto x5 = [](uint32_t c) { return (uint8_t)(c << 3 | c >> 2); };
    if (v & 0x8000)
    {
        out[0] = x5((v >> 10) & 31);
        out[1] = x5((v >> 5) & 31);
        out[2] = x5(v & 31);
        out[3] = 255;
    }
    else
    {
        out[0] = (uint8_t)(((v >> 8) & 15) * 17);
        out[1] = (uint8_t)(((v >> 4) & 15) * 17);
        out[2] = (uint8_t)((v & 15) * 17);
        uint32_t a = (v >> 12) & 7;
        out[3] = (uint8_t)(a << 5 | a << 2 | a >> 1);
    }
}

// The kept picture file: width and height (little-endian 32-bit), then the RGBA8 rows
bool Save(const std::string& gameId, uint32_t w, uint32_t h, const std::vector<uint8_t>& rgba)
{
    std::error_code ec;
    fs::create_directories(ArtPath(gameId).parent_path(), ec);
    std::ofstream f(ArtPath(gameId), std::ios::binary | std::ios::trunc);
    uint32_t head[2] = { w, h };
    f.write((const char*)head, sizeof(head));
    f.write((const char*)rgba.data(), (std::streamsize)rgba.size());
    return (bool)f;
}

bool FromBanner(const std::string& gameId, const std::vector<uint8_t>& bnr)
{
    uint32_t w, h;
    std::vector<uint8_t> rgba;
    return GameArt_DecodeBanner(bnr, w, h, rgba) && Save(gameId, w, h, rgba);
}

// GameCube game IDs start with G (retail), D (demo discs) or P (some promotional discs);
// only those have the 96x32 banner
bool IsGameCube(const std::string& gameId) { return !gameId.empty() && (gameId[0] == 'G' || gameId[0] == 'D' || gameId[0] == 'P'); }
}   // namespace

bool GameArt_DecodeBanner(const std::vector<uint8_t>& bnr, uint32_t& width, uint32_t& height, std::vector<uint8_t>& rgba)
{
    // "BNR1" (one language) / "BNR2" (six): the picture at 0x20 either way, 4x4 tiles of RGB5A3
    const size_t kOff = 0x20, kW = 96, kH = 32;
    if (bnr.size() < kOff + kW * kH * 2 || bnr[0] != 'B' || bnr[1] != 'N' || bnr[2] != 'R') return false;
    width = kW;
    height = kH;
    rgba.assign(kW * kH * 4, 0);
    const uint8_t* p = bnr.data() + kOff;
    for (size_t ty = 0; ty < kH; ty += 4)
        for (size_t tx = 0; tx < kW; tx += 4)
            for (size_t y = 0; y < 4; y++)
                for (size_t x = 0; x < 4; x++, p += 2)
                    Rgb5a3((uint16_t)(p[0] << 8 | p[1]), &rgba[((ty + y) * kW + tx + x) * 4]);
    return true;
}

std::string GameArt_Url(const std::string& gameId)
{
    std::error_code ec;
    fs::path p = ArtPath(gameId);
    if (gameId.empty() || !fs::exists(p, ec)) return {};
    std::u8string u = p.u8string();
    return "file:" + std::string(u.begin(), u.end());
}

bool GameArt_FromInstall(const std::string& gameId, const fs::path& data)
{
    std::error_code ec;
    if (!IsGameCube(gameId)) return false;
    if (fs::exists(ArtPath(gameId), ec)) return true;
    std::ifstream f(data / "files" / "opening.bnr", std::ios::binary);
    if (!f) return false;
    std::vector<uint8_t> bnr((std::istreambuf_iterator<char>(f)), {});
    return FromBanner(gameId, bnr);
}

bool GameArt_FromImage(const std::string& gameId, const fs::path& image)
{
    std::error_code ec;
    if (!IsGameCube(gameId)) return false;
    if (fs::exists(ArtPath(gameId), ec)) return true;
    std::vector<uint8_t> bnr;
    return Install_ReadDiscFile(image, "opening.bnr", bnr, 64 << 10) && FromBanner(gameId, bnr);
}
