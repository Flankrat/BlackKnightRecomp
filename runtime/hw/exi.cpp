// Expansion Interface: the IPL device (RTC / SRAM / UART) on channel 0, and for a GameCube
// game a memory card in slot A (channel 0, device 0), kept in a file next to the saves.
// The memory card follows Dolphin's CEXIMemoryCard (GPL-2.0-or-later).
#include "hw.h"
#include "../ios/disc.h"
#include "../ios/ios.h"
#include "../cpu/cpu.h"
#include "../kernel/memory.h"
#include "../kernel/scheduler.h"
#include "../log.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

namespace
{
// a device on an EXI channel: bytes go back and forth while it is selected
struct EXIDevice
{
    virtual ~EXIDevice() = default;
    virtual void TransferByte(uint8_t& data) = 0;
    virtual void SetCS(bool selected) = 0;
    virtual bool InterruptSet() { return false; }
    // DMA: a memory card moves whole blocks; other devices take it byte by byte
    virtual bool BlockDMA() const { return false; }
    virtual void DMARead(uint32_t, uint32_t) {}
    virtual void DMAWrite(uint32_t, uint32_t) {}
};

void OpenCards();   // below: the memory cards, whose flash IDs are part of SRAM

struct IPLDevice : EXIDevice
{
    uint32_t cmd = 0;
    int cmdBytes = 0;
    uint32_t cursor = 0;
    uint8_t sram[0x44] = {};
    uint8_t rtcFlags = 0;
    std::string uart;

    void SetCS(bool) override
    {
        cmd = 0;
        cmdBytes = 0;
        cursor = 0;
    }

    void UpdateRTC()
    {
        // seconds since 2000-01-01 in local time
        time_t now = time(nullptr);
        struct tm lt;
        localtime_s(&lt, &now);
        uint32_t rtc = (uint32_t)(_mkgmtime(&lt) - 946684800);
        sram[0] = rtc >> 24; sram[1] = rtc >> 16; sram[2] = rtc >> 8; sram[3] = rtc;
    }

    void TransferByte(uint8_t& data) override
    {
        if (cmdBytes < 4)
        {
            cmd = (cmd << 8) | data;
            data = 0xFF;
            if (++cmdBytes == 4)
                UpdateRTC();
            return;
        }
        bool write = (cmd >> 31) & 1;
        uint32_t addr = (cmd >> 6) & 0x1FFFFFF;
        if (addr < 0x200000)
        {
            if (!write) data = 0;   // no IPL ROM (fonts come from the disc/NAND on Wii)
        }
        else if (addr >= 0x800000 && addr < 0x800000 + 0x44)
        {
            OpenCards();
            uint32_t a = (addr - 0x800000 + cursor++) % 0x44;
            if (write) sram[a] = data;
            else data = sram[a];
        }
        else if (addr >= 0x800400 && addr < 0x800450)
        {
            if (addr == 0x800400)
            {
                if (write)
                {
                    if (data == '\r' || data == '\n')
                    {
                        if (!uart.empty()) LOG_INFO("[UART] {}", uart);
                        uart.clear();
                    }
                    else if (data) uart += (char)data;
                }
                else data = 0;
            }
        }
        else if (addr >= 0x840000 && addr < 0x840040 && addr - 0x840000 == 0x20)
        {
            if (write) rtcFlags = data;
            else data = rtcFlags;
        }
        else if (addr >= 0xC00000 && addr < 0xC00008)
        {
            if (addr == 0xC00004 && write)
            {
                if (data == '\r' || data == '\n') { if (!uart.empty()) LOG_INFO("[UART] {}", uart); uart.clear(); }
                else if (data) uart += (char)data;
            }
        }
    }
};

IPLDevice s_ipl;

// SRAM holds the flash ID of the card in each slot, which the memory card library checks
// against the card's header when it mounts it. It is worked out from the header the same
// way the library makes the header from it when it formats a card (Dolphin's SetCardFlashID).
void SetCardFlashID(const uint8_t* header, int slot)
{
    uint64_t rand = 0;
    for (int i = 0; i < 8; i++) rand = (rand << 8) | header[12 + i];   // format time
    uint8_t csum = 0;
    for (int i = 0; i < 12; i++)
    {
        rand = ((rand * 0x41C64E6Dull) + 0x3039ull) >> 16;
        uint8_t id = (uint8_t)(header[i] - (uint8_t)rand);
        s_ipl.sram[4 + 0x14 + slot * 12 + i] = id;
        csum += id;
        rand = ((rand * 0x41C64E6Dull) + 0x3039ull) >> 16;
        rand &= 0x7FFF;
    }
    s_ipl.sram[4 + 0x3A + slot] = csum ^ 0xFF;
}

// A Nintendo memory card (16 Mbit, 251 blocks), as Dolphin's "raw" card file. A new card is
// formatted and empty.
struct MemoryCard : EXIDevice
{
    static constexpr uint32_t kSizeMbit = 16;
    static constexpr uint32_t kSize = kSizeMbit * 1024 * 8 * 16;   // 2 MiB
    enum : uint8_t { ST_BUSY = 0x80, ST_UNLOCKED = 0x40, ST_ERASE_ERR = 0x10, ST_PROGRAM_ERR = 0x08, ST_READY = 0x01 };
    enum : uint8_t
    {
        CMD_ID = 0x00, CMD_SET_INTERRUPT = 0x81, CMD_READ_STATUS = 0x83, CMD_READ_ID = 0x85, CMD_CLEAR_STATUS = 0x89,
        CMD_SECTOR_ERASE = 0xF1, CMD_PAGE_PROGRAM = 0xF2, CMD_CHIP_ERASE = 0xF4, CMD_READ_ARRAY = 0x52,
    };

    std::vector<uint8_t> data;
    std::filesystem::path file;
    uint8_t command = 0, status = ST_BUSY | ST_UNLOCKED | ST_READY;   // unlocked: no DSP handshake needed
    uint32_t position = 0, address = 0;
    std::array<uint8_t, 128> program{};
    uint8_t interruptSwitch = 0;
    bool interrupt = false;

    void Open(const std::filesystem::path& path)
    {
        file = path;
        data.assign(kSize, 0xFF);   // erased flash
        FILE* f = nullptr;
        if (!_wfopen_s(&f, path.c_str(), L"rb") && f)
        {
            fread(data.data(), 1, kSize, f);
            fclose(f);
            LOG_INFO("memory card: slot A is {}", path.string());
        }
        else
        {
            Format(&s_ipl.sram[4 + 0x14]);
            LOG_INFO("memory card: slot A is a new, formatted card ({}), saved on first write", path.string());
        }
        // a blank card keeps SRAM's default ID; formatting it writes a header from that
        bool blank = std::all_of(data.begin(), data.begin() + 0x20, [](uint8_t v) { return v == 0xFF; });
        if (!blank) SetCardFlashID(data.data(), 0);
    }

    // the GameCube's checksum of a card area: the sum of its 16-bit words and of their
    // inverses (0xFFFF is stored as 0)
    static void Checksum(uint8_t* area, size_t size, uint8_t* out)
    {
        uint16_t sum = 0, inv = 0;
        for (size_t i = 0; i < size; i += 2)
        {
            uint16_t d = (uint16_t)((area[i] << 8) | area[i + 1]);
            sum += d;
            inv += (uint16_t)(d ^ 0xFFFF);
        }
        if (sum == 0xFFFF) sum = 0;
        if (inv == 0xFFFF) inv = 0;
        out[0] = sum >> 8; out[1] = (uint8_t)sum; out[2] = inv >> 8; out[3] = (uint8_t)inv;
    }

    // An empty, formatted card, as the memory card library's CARDFormat makes one (Dolphin's
    // GCMemcard::Format): the header with the serial from the slot's flash ID, then two copies
    // each of the empty directory and block allocation table. Saves the game the "the Memory
    // Card is corrupted and must be formatted" question on first use.
    void Format(const uint8_t* flashId)
    {
        std::fill(data.begin(), data.end(), 0xFF);
        uint8_t* h = data.data();
        uint64_t rand = 0;   // format time 0
        for (int i = 0; i < 12; i++)
        {
            rand = ((rand * 0x41C64E6Dull) + 0x3039ull) >> 16;
            h[i] = (uint8_t)(flashId[i] + (uint32_t)rand);
            rand = ((rand * 0x41C64E6Dull) + 0x3039ull) >> 16;
            rand &= 0x7FFF;
        }
        memset(h + 0x0C, 0, 0x1A);                            // format time, SRAM bias, language, ...
        h[0x22] = 0; h[0x23] = (uint8_t)kSizeMbit;             // size in Mbit; encoding 0 (ANSI)
        Checksum(h, 0x1FC, h + 0x1FC);
        for (int copy = 0; copy < 2; copy++)
        {
            uint8_t* dir = data.data() + 0x2000 * (1 + copy);   // 127 empty entries (all 0xFF)
            dir[0x1FFA] = 0; dir[0x1FFB] = 0;                   // update counter
            Checksum(dir, 0x1FFC, dir + 0x1FFC);
            uint8_t* bat = data.data() + 0x2000 * (3 + copy);
            memset(bat, 0, 0x2000);
            uint16_t freeBlocks = (uint16_t)(kSizeMbit * 16 - 5);
            bat[6] = freeBlocks >> 8; bat[7] = (uint8_t)freeBlocks;
            bat[9] = 4;                                          // last allocated block
            Checksum(bat + 4, 0x2000 - 4, bat);
        }
    }

    // Writes [off, off+len) of the card back to its file. The file stays open and its
    // buffer is flushed a moment later (FlushSoon): creating a save writes thousands of
    // 128-byte pages, and opening the file for each one stalled the game for seconds.
    FILE* fp = nullptr;
    uint64_t dirtySince = 0;   // timebase of the first write not flushed yet (0: none)

    void Save(uint32_t off, uint32_t len)
    {
        if (!fp)
        {
            std::error_code ec;
            std::filesystem::create_directories(file.parent_path(), ec);
            if (_wfopen_s(&fp, file.c_str(), L"r+b") || !fp)
            {
                // first write: the whole card
                if (_wfopen_s(&fp, file.c_str(), L"w+b") || !fp)
                {
                    fp = nullptr;
                    LOG_ERROR("memory card: cannot write {}", file.string());
                    return;
                }
                fwrite(data.data(), 1, kSize, fp);
            }
        }
        fseek(fp, (long)off, SEEK_SET);
        fwrite(data.data() + off, 1, len, fp);
        if (!dirtySince) dirtySince = Timebase_Now() | 1;
    }

    // flushes the file half a second after the first unflushed write (runs on every
    // scheduler pass, kernel/scheduler.h)
    void FlushSoon()
    {
        if (fp && dirtySince && Timebase_Now() - dirtySince > TB_FREQ / 2)
        {
            fflush(fp);
            dirtySince = 0;
        }
    }

    void SetCS(bool selected) override
    {
        if (selected) { position = 0; return; }
        // deselected: an erase or program command takes effect
        switch (command)
        {
        case CMD_SECTOR_ERASE:
            if (position > 2)
            {
                uint32_t block = address & (kSize - 1) & ~0x1FFFu;
                memset(data.data() + block, 0xFF, 0x2000);
                Save(block, 0x2000);
                CmdDone();
            }
            break;
        case CMD_CHIP_ERASE:
            if (position > 2)
            {
                std::fill(data.begin(), data.end(), 0xFF);
                Save(0, kSize);
            }
            break;
        case CMD_PAGE_PROGRAM:
            if (position >= 5)
            {
                uint32_t page = address & (kSize - 1) & ~0x1FFu;
                for (uint32_t n = 0, i = 0; n < position - 5; n++)
                {
                    data[address & (kSize - 1)] = program[i++ & 127];
                    address = (address & ~0x1FFu) | ((address + 1) & 0x1FF);
                }
                Save(page, 0x200);
                CmdDone();
            }
            break;
        default: break;
        }
    }

    // the card finished an erase / program: ready again, and an interrupt if enabled
    void CmdDone()
    {
        status = (status | ST_READY) & ~ST_BUSY;
        interrupt = true;
    }

    bool InterruptSet() override { return interruptSwitch && interrupt; }

    void TransferByte(uint8_t& b) override
    {
        if (position == 0)
        {
            command = b;
            b = 0xFF;
            if (command == CMD_CLEAR_STATUS)
            {
                status = (status & ~(ST_PROGRAM_ERR | ST_ERASE_ERR)) | ST_READY;
                interrupt = false;
                position = 0;   // the next byte is a command again
                return;
            }
        }
        else
        {
            switch (command)
            {
            case CMD_ID:   // EXI ID: 0x80 (dummy), then the size in Mbit, big-endian
                b = position == 1 ? 0x80 : (uint8_t)(kSizeMbit >> (24 - ((position - 2) & 3) * 8));
                break;
            case CMD_READ_ARRAY:
                switch (position)
                {
                case 1: address = b << 17; b = 0xFF; break;
                case 2: address |= b << 9; break;
                case 3: address |= (b & 3) << 7; break;
                case 4: address |= b & 0x7F; break;
                }
                if (position > 1)
                {
                    b = data[address & (kSize - 1)];
                    // past the address bytes the offset inside the 512-byte page advances
                    if (position >= 9) address = (address & ~0x1FFu) | ((address + 1) & 0x1FF);
                }
                break;
            case CMD_READ_STATUS: b = status; break;
            case CMD_READ_ID: b = (uint8_t)((position == 1 || !(position & 1)) ? 0xC2 : 0x21); break;   // Nintendo card 0xC221
            case CMD_SECTOR_ERASE:
                if (position == 1) address = b << 17;
                else if (position == 2) address |= b << 9;
                b = 0xFF;
                break;
            case CMD_SET_INTERRUPT:
                if (position == 1) interruptSwitch = b;
                b = 0xFF;
                break;
            case CMD_PAGE_PROGRAM:
                switch (position)
                {
                case 1: address = b << 17; break;
                case 2: address |= b << 9; break;
                case 3: address |= (b & 3) << 7; break;
                case 4: address |= b & 0x7F; break;
                default: program[(position - 5) & 0x7F] = b; break;
                }
                b = 0xFF;
                break;
            default: b = 0xFF; break;
            }
        }
        position++;
    }

    bool BlockDMA() const override { return true; }
    void DMARead(uint32_t phys, uint32_t len) override
    {
        uint8_t* p = PhysPtr(phys);
        for (uint32_t i = 0; i < len; i++) p[i] = data[(address + i) & (kSize - 1)];
    }
    void DMAWrite(uint32_t phys, uint32_t len) override
    {
        const uint8_t* p = PhysPtr(phys);
        for (uint32_t i = 0; i < len; i++) data[(address + i) & (kSize - 1)] = p[i];
        Save(address & (kSize - 1), len);
    }
};

MemoryCard s_cardA;
bool s_cardOpened = false;

struct Channel
{
    uint32_t csr = 0;
    uint32_t mar = 0;
    uint32_t len = 0;
    uint32_t cr = 0;
    uint32_t data = 0;
};

Channel s_ch[3];

// slot A's card, opened on first use (the disc, and with it the game ID, is known by then)
MemoryCard* CardA()
{
    if (!g_isGameCube) return nullptr;
    if (!s_cardOpened)
    {
        s_cardOpened = true;
        std::string id((const char*)Disc_Header(), 6);
        s_cardA.Open(std::filesystem::path(IOS_NandRoot()) / "memcard" / (id + "_A.raw"));
        Sched_AddPollHook([] { s_cardA.FlushSoon(); });
    }
    return &s_cardA;
}

void OpenCards() { CardA(); }

EXIDevice* SelectedDevice(int ch)
{
    uint32_t cs = (s_ch[ch].csr >> 7) & 7;
    if (ch == 0 && cs == 2) return &s_ipl;
    if (ch == 0 && cs == 1) return CardA();
    return nullptr;
}

void UpdateInterrupts()
{
    bool any = false;
    for (int i = 0; i < 3; i++)
    {
        Channel& c = s_ch[i];
        // EXIINT: the device on channel 0 asks for attention (a memory card that finished
        // an erase or write)
        if (i == 0 && g_isGameCube && CardA()->InterruptSet()) c.csr |= 2;
        if (((c.csr & 2) && (c.csr & 1)) || ((c.csr & 8) && (c.csr & 4)) || ((c.csr & 0x800) && (c.csr & 0x400)))
            any = true;
    }
    PI_SetInterrupt(INT_CAUSE_EXI, any);
}
}   // namespace

uint32_t EXI_Read32(uint32_t off)
{
    int ch = off / 0x14;
    uint32_t reg = off % 0x14;
    if (ch > 2) return 0;
    Channel& c = s_ch[ch];
    switch (reg)
    {
    case 0x00:
    {
        uint32_t v = c.csr & ~0x1000u;
        // EXT: a device is plugged into the slot (a GameCube game's memory card in slot A)
        if (ch == 0 && g_isGameCube) v |= 0x1000;
        return v;
    }
    case 0x04: return c.mar;
    case 0x08: return c.len;
    case 0x0C: return c.cr;
    case 0x10: return c.data;
    }
    return 0;
}

void EXI_Write32(uint32_t off, uint32_t v)
{
    int ch = off / 0x14;
    uint32_t reg = off % 0x14;
    if (ch > 2) return;
    Channel& c = s_ch[ch];
    switch (reg)
    {
    case 0x00:
    {
        EXIDevice* oldDev = SelectedDevice(ch);
        // interrupt status bits are write-1-to-clear
        uint32_t clear = v & (2 | 8 | 0x800);
        c.csr = (c.csr & ~clear & (2 | 8 | 0x800)) | (v & ~(2u | 8u | 0x800u));
        if (ch == 0 && (clear & 2) && g_isGameCube) CardA()->interrupt = false;
        EXIDevice* newDev = SelectedDevice(ch);
        if (oldDev != newDev)
        {
            if (oldDev) oldDev->SetCS(false);
            if (newDev) newDev->SetCS(true);
        }
        UpdateInterrupts();
        break;
    }
    case 0x04: c.mar = v & 0x03FFFFE0; break;
    case 0x08: c.len = v & 0x03FFFFE0; break;
    case 0x10: c.data = v; break;
    case 0x0C:
    {
        c.cr = v;
        if (!(v & 1)) break;
        EXIDevice* dev = SelectedDevice(ch);
        uint32_t rw = (v >> 2) & 3;   // 0 read, 1 write, 2 read-write
        if (v & 2)
        {
            // DMA
            if (dev && dev->BlockDMA())
            {
                if (rw == 0) dev->DMARead(c.mar, c.len);
                else if (rw == 1) dev->DMAWrite(c.mar, c.len);
            }
            else
            {
                uint8_t* p = PhysPtr(c.mar);
                for (uint32_t i = 0; i < c.len; i++)
                {
                    uint8_t b = (rw == 1) ? p[i] : 0;
                    if (dev) dev->TransferByte(b);
                    else b = 0xFF;
                    if (rw == 0) p[i] = b;
                }
            }
        }
        else
        {
            // immediate: 1-4 bytes through the data register
            uint32_t n = ((v >> 4) & 3) + 1;
            uint32_t out = 0;
            for (uint32_t i = 0; i < n; i++)
            {
                uint8_t b = (uint8_t)(c.data >> (24 - 8 * i));
                if (dev) dev->TransferByte(b);
                else b = 0xFF;
                out |= (uint32_t)b << (24 - 8 * i);
            }
            if (rw != 1)
                c.data = out;
        }
        c.cr &= ~1u;
        c.csr |= 8;   // transfer complete
        UpdateInterrupts();
        break;
    }
    }
}

void EXI_Init()
{
    // SRAM defaults (from Dolphin): checksum, OOBE done, stereo
    uint8_t* s = s_ipl.sram;
    memset(s, 0, sizeof(s_ipl.sram));
    s[4] = 0x00; s[5] = 0x2C; s[6] = 0xFF; s[7] = 0xD0;
    s[0x17] = 0x20 | 0x08 | 0x04;   // flags: OOBE done, stereo
    memcpy(s + 0x18, "DOLPHINSLOTA", 12);
    memcpy(s + 0x24, "DOLPHINSLOTB", 12);
    s[0x3E] = 0x6E; s[0x3F] = 0x6D;
}
