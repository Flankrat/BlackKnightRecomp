// recomparch_gecko_test: runs the Gecko code engine (runtime/gecko/gecko_engine.cpp) on a
// made-up memory (MEM1 only, big-endian like the console) and checks the results.
//   recomparch_gecko_test     prints PASS/FAIL per check; exit code 1 if any failed
#include "gecko/gecko_engine.h"

#include <cstdio>
#include <string>
#include <vector>

static int s_failed = 0;
#define CHECK(c) do { bool ok_ = (c); printf("%s %s\n", ok_ ? "PASS" : "FAIL", #c); if (!ok_) s_failed++; } while (0)

// MEM1 at 0x80000000 (cached) and 0xC0000000 (uncached), 24 MiB, starts as zeros;
// "game code" (.text) is 0x80003100-0x80003200
static std::vector<uint8_t> s_mem(0x01800000);
static uint8_t* P(uint32_t a) { return &s_mem[a & 0x01FFFFFF]; }
static uint32_t R32(uint32_t a) { uint8_t* p = P(a); return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint16_t R16(uint32_t a) { uint8_t* p = P(a); return (uint16_t)(p[0] << 8 | p[1]); }
static void W32(uint32_t a, uint32_t v) { uint8_t* p = P(a); p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = (uint8_t)v; }

static GeckoMemory Mem()
{
    GeckoMemory m;
    m.read8 = [](uint32_t a) { return *P(a); };
    m.read16 = R16;
    m.read32 = R32;
    m.write8 = [](uint32_t a, uint8_t v) { *P(a) = v; };
    m.write16 = [](uint32_t a, uint16_t v) { P(a)[0] = v >> 8; P(a)[1] = (uint8_t)v; };
    m.write32 = W32;
    m.isCode = [](uint32_t a) { return (a & 0x3FFFFFFF) >= 0x00003100 && (a & 0x3FFFFFFF) < 0x00003200 && a >= 0x80000000; };
    return m;
}

// runs a plain code list once on a cleared memory; returns the reported problems
static std::vector<std::string> Run(const std::string& codes, int frames = 1)
{
    std::fill(s_mem.begin(), s_mem.end(), 0);
    GeckoEngine e(Mem());
    e.SetCodes(Gecko_ParseText(codes));
    std::vector<std::string> all;
    for (int f = 0; f < frames; f++)
        for (auto& p : e.RunFrame()) all.push_back(p);
    return all;
}

static bool Has(const std::vector<std::string>& v, const std::string& s)
{
    for (auto& x : v)
        if (x.find(s) != std::string::npos) return true;
    return false;
}

int main()
{
    // plain writes and fills
    Run("$w\n04001000 12345678\n02001010 00024E80\n00001020 000200AB\n");
    CHECK(R32(0x80001000) == 0x12345678);
    CHECK(R16(0x80001010) == 0x4E80 && R16(0x80001012) == 0x4E80 && R16(0x80001014) == 0x4E80 && R16(0x80001016) == 0);
    CHECK(*P(0x80001020) == 0xAB && *P(0x80001022) == 0xAB && *P(0x80001023) == 0);

    // address bit 24: 05 = 0x81000000 + offset
    Run("$hi\n05000010 00000001\n");
    CHECK(R32(0x81000010) == 1);

    // string write
    Run("$s\n06001100 00000005\n48454C4C 4F000000\n");
    CHECK(std::string((char*)P(0x80001100), 5) == "HELLO" && *P(0x80001105) == 0);

    // serial write: 3 words, address +8, value +1
    Run("$ser\n08001200 00000010\n20020008 00000001\n");
    CHECK(R32(0x80001200) == 0x10 && R32(0x80001208) == 0x11 && R32(0x80001210) == 0x12 && R32(0x80001218) == 0);

    // if-blocks: write only when the condition holds; E2 ends the block
    {
        std::fill(s_mem.begin(), s_mem.end(), 0);
        GeckoEngine e(Mem());
        e.SetCodes(Gecko_ParseText("$if\n20001300 00000001\n04001304 000000AA\nE2000001 00000000\n04001308 000000BB\n"));
        e.RunFrame();
        CHECK(R32(0x80001304) == 0 && R32(0x80001308) == 0xBB);   // condition false: skipped
        W32(0x80001300, 1);
        e.RunFrame();
        CHECK(R32(0x80001304) == 0xAA);                           // now true: written
    }
    // 16-bit masked compare (28): ([addr] & ~mask) == value
    {
        std::fill(s_mem.begin(), s_mem.end(), 0);
        GeckoEngine e(Mem());
        e.SetCodes(Gecko_ParseText("$btn\n28001400 FF000010\n04001404 00000001\nE0000000 80008000\n"));
        P(0x80001400)[0] = 0x12; P(0x80001400)[1] = 0x10;   // high byte masked away, low byte 0x10
        e.RunFrame();
        CHECK(R32(0x80001404) == 1);
    }
    // nested ifs: an inner true if inside a false block stays skipped
    Run("$nest\n20001500 00000001\n22001504 00000001\n04001508 00000001\nE0000000 80008000\n");
    CHECK(R32(0x80001508) == 0);
    // "endif, then if" (address bit 0)
    Run("$chain\n20001600 00000001\n04001604 00000001\n20001601 00000000\n04001608 00000002\nE0000000 80008000\n");
    CHECK(R32(0x80001604) == 0 && R32(0x80001608) == 2);

    // pointer code: po = [ptr]; check range; write at po + offset
    {
        std::fill(s_mem.begin(), s_mem.end(), 0);
        GeckoEngine e(Mem());
        e.SetCodes(Gecko_ParseText("$ptr\n48000000 80001700\nDE000000 80008180\n14000010 00000063\nE0000000 80008000\n"
                                   "$after\n04001800 00000001\n"));
        e.RunFrame();
        CHECK(R32(0x80001800) == 1);   // pointer 0 is not valid: nothing written, later codes still run
        W32(0x80001700, 0x80002000);
        e.RunFrame();
        CHECK(R32(0x80002010) == 0x63);
    }
    // pointer in pointer: 58010000 = po = [po + X]
    {
        std::fill(s_mem.begin(), s_mem.end(), 0);
        GeckoEngine e(Mem());
        W32(0x80001900, 0x80002100);
        W32(0x80002108, 0x80002200);
        e.SetCodes(Gecko_ParseText("$pp\n48000000 80001900\n58010000 00000008\n14000004 00000007\nE0000000 80008000\n"));
        e.RunFrame();
        CHECK(R32(0x80002204) == 7);
    }
    // base address: 42 sets it, E0 80008000 restores it
    Run("$ba\n42000000 80001000\n04000010 00000005\nE0000000 80008000\n04000010 00000006\n");
    CHECK(R32(0x80001010) == 5 && R32(0x80000010) == 6);

    // writes into the game's code are skipped and reported
    auto p = Run("$code\n04003104 38600001\n");
    CHECK(R32(0x80003104) == 0 && Has(p, "game's code"));
    // writes outside memory are skipped and reported
    p = Run("$bad\n4A000000 70000000\n14000000 00000001\nE0000000 80008000\n");
    CHECK(Has(p, "outside the console's memory"));

    // unsupported code types turn off only that code
    p = Run("$asm\nC2001000 00000001\n38600001 00000000\n$ok\n04001A00 00000001\n");
    CHECK(Has(p, "insert assembly") && R32(0x80001A00) == 1);
    p = Run("$reg\n80000000 00000001\n$ok\n04001A04 00000001\n");
    CHECK(Has(p, "code type 80") && R32(0x80001A04) == 1);

    // problems are reported once, not every frame
    p = Run("$code\n04003104 38600001\n", 3);
    CHECK(p.size() == 1);

    // INI: only the codes in [Gecko_Enabled]; .gct parsing
    auto codes = Gecko_ParseText("[Gecko]\n$On\n04001000 00000001\n$Off\n04001004 00000001\n[Gecko_Enabled]\n$On\n");
    CHECK(codes.size() == 1 && codes[0].name == "On");
    codes = Gecko_ParseText("[Gecko]\n$On\n04001000 00000001\n");   // no [Gecko_Enabled]: none
    CHECK(codes.empty());
    std::vector<uint8_t> gct = { 0x00, 0xD0, 0xC0, 0xDE, 0x00, 0xD0, 0xC0, 0xDE, 0x04, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x09,
                                 0xF0, 0, 0, 0, 0, 0, 0, 0 };
    codes = Gecko_ParseGct(gct, "x.gct");
    CHECK(codes.size() == 1 && codes[0].lines.size() == 1 && codes[0].lines[0] == 0x0400100000000009ull);
    CHECK(Gecko_ParseGct({ 1, 2, 3 }, "bad").empty());

    printf(s_failed ? "%d FAILED\n" : "ALL PASSED (0 failed)\n", s_failed);
    return s_failed ? 1 : 0;
}
