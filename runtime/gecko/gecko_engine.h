#pragma once
// Gecko code engine: reads Gecko code files and runs the codes once per frame, the way the
// Gecko code handler on a real console does (it runs every enabled code again on every
// frame). Independent of the rest of the runtime: memory goes through GeckoMemory, so
// tools/gecko_test can run it on a made-up memory.
//
// Code types run here (first byte; "po" variants are 0x10 higher and use the pointer
// instead of the base address):
//   00/02/04  8/16/32-bit write (00 and 02 with a repeat count)    10/12/14 (po)
//   06        string write                                          16 (po)
//   08        serial write (count, address and value steps)         18 (po)
//   20/22/24/26  if 32-bit ==, !=, > , < (unsigned)                 30-36 (po)
//   28/2A/2C/2E  if 16-bit (masked) ==, !=, >, <                    38-3E (po)
//   40000000 X ba = [X]      42000000 X ba = X
//   48000000 X po = [X]      4A000000 X po = X      58010000 X po = [po + X]
//   DE000000 YYYYZZZZ  if YYYY0000 <= po < ZZZZ0000 (the usual "pointer is valid" check)
//   E0000000 XXXXYYYY  full terminator: ends every if; ba = XXXX0000, po = YYYY0000 when not 0
//   E2000000|VV XXXXYYYY  ends VV ifs (1 when 0), same ba/po rule
//   F0        end of the code list
// An if code whose address has bit 0 set ends the previous if first ("endif, then if").
// Anything else (assembly C0/C2, Gecko registers, goto/gosub, other flag variants of the
// 4x codes): that code is turned off and reported; the others keep running.
// Writes into the game's own code (.text) are skipped and reported: the recompiled code
// doesn't read its instructions from memory, so such codes must be baked in when the
// game is built (tools/stage.py, tools/gecko.py). Writes outside MEM1/MEM2 are skipped.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct GeckoCode
{
    std::string name;
    std::vector<uint64_t> lines;   // hi << 32 | lo
    bool enabled = true;           // false once found unsupported
    std::string problem;           // why it was turned off / what was skipped (reported once)
};

// Parses Dolphin game INI files ([Gecko]; only the codes in [Gecko_Enabled] count), plain
// "$Name" + "XXXXXXXX YYYYYYYY" lists (every code counts) and binary .gct files.
std::vector<GeckoCode> Gecko_ParseText(const std::string& text);
std::vector<GeckoCode> Gecko_ParseGct(const std::vector<uint8_t>& data, const std::string& name);

struct GeckoMemory
{
    std::function<uint8_t(uint32_t)> read8;
    std::function<uint16_t(uint32_t)> read16;
    std::function<uint32_t(uint32_t)> read32;
    std::function<void(uint32_t, uint8_t)> write8;
    std::function<void(uint32_t, uint16_t)> write16;
    std::function<void(uint32_t, uint32_t)> write32;
    std::function<bool(uint32_t)> isCode;   // address inside the game's recompiled code (.text)
};

// True for addresses the engine may touch: MEM1 and MEM2, cached or uncached.
bool Gecko_ValidAddress(uint32_t a, uint32_t size);

class GeckoEngine
{
public:
    explicit GeckoEngine(GeckoMemory mem) : m_mem(std::move(mem)) {}
    void SetCodes(std::vector<GeckoCode> codes) { m_codes = std::move(codes); }
    const std::vector<GeckoCode>& Codes() const { return m_codes; }

    // Runs every enabled code once (call at the start of each frame). Returns the problems
    // found for the first time in this run ("code name: what"), for the log.
    std::vector<std::string> RunFrame();

private:
    bool Active() const;
    void PushIf(bool cond);
    void PopIfs(int n);
    void Write(GeckoCode& c, uint32_t addr, const uint8_t* data, uint32_t size, std::vector<std::string>& out);
    void Report(GeckoCode& c, const std::string& what, std::vector<std::string>& out);

    GeckoMemory m_mem;
    std::vector<GeckoCode> m_codes;
    uint32_t m_ba = 0x80000000, m_po = 0x80000000;
    std::vector<bool> m_ifs;   // one entry per open if: false = this block's codes are skipped
};
