// DVD Interface (DI) registers. A GameCube game's DVD library drives the disc drive through
// these directly: it writes a command into DICMDBUF0-2, the memory address and length of a
// DMA, then starts the transfer through DICR, and waits for the transfer-complete
// interrupt. The drive here is the installed game data (ios/disc.h), so every command
// completes right away, with the interrupt a little later as on a real drive.
// On Wii the registers belong to IOS (the game uses /dev/di, ios/dev_di.cpp): there a
// Wii game only probes DICFG, and the drive never answers here.
#include "hw.h"
#include "../cpu/cpu.h"
#include "../ios/disc.h"
#include "../kernel/memory.h"
#include "../kernel/scheduler.h"
#include "../log.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace
{
// DISR (status): interrupt masks and flags (flags are write-1-to-clear)
enum : uint32_t
{
    SR_BRK = 1 << 0, SR_DEINTMASK = 1 << 1, SR_DEINT = 1 << 2, SR_TCINTMASK = 1 << 3, SR_TCINT = 1 << 4,
    SR_BRKINTMASK = 1 << 5, SR_BRKINT = 1 << 6,
};
// DICVR (cover): bit 0 set while the lid is open
enum : uint32_t { CVR_OPEN = 1 << 0, CVR_INTMASK = 1 << 1, CVR_INT = 1 << 2 };
// DICR (control)
enum : uint32_t { CR_TSTART = 1 << 0, CR_DMA = 1 << 1, CR_WRITE = 1 << 2 };

uint32_t s_sr = 0, s_cvr = 0, s_cmd[3] = {}, s_mar = 0, s_len = 0, s_cr = 0, s_imm = 0, s_cfg = 0;
int s_evtDone = -1;

void UpdateInterrupt()
{
    bool any = ((s_sr & SR_DEINT) && (s_sr & SR_DEINTMASK)) || ((s_sr & SR_TCINT) && (s_sr & SR_TCINTMASK)) ||
               ((s_sr & SR_BRKINT) && (s_sr & SR_BRKINTMASK)) || ((s_cvr & CVR_INT) && (s_cvr & CVR_INTMASK));
    PI_SetInterrupt(INT_CAUSE_DI, any);
}

// the transfer is over: the drive raises transfer complete
void DoneEvent(uint64_t, int64_t)
{
    s_cr &= ~CR_TSTART;
    s_sr |= SR_TCINT;
    UpdateInterrupt();
}

// runs a drive command; returns the time it takes in timebase ticks
uint64_t RunCommand()
{
    uint8_t op = (uint8_t)(s_cmd[0] >> 24);
    uint64_t ticks = TB_FREQ / 10000;   // 0.1 ms per command
    switch (op)
    {
    case 0xA8:   // read: DICMDBUF1 = offset / 4, DICMDBUF2 = length (0x40 in byte 3: the disc ID)
    {
        uint64_t off = (s_cmd[0] & 0xC0) == 0x40 ? 0 : (uint64_t)s_cmd[1] << 2;
        uint32_t len = (s_cmd[0] & 0xC0) == 0x40 ? 0x20 : s_cmd[2];
        if (len > s_len) len = s_len;
        if ((s_cr & CR_DMA) && s_mar + len > MEM1_SIZE)
        {
            // past the end of memory: the data goes nowhere on a console
            LOG_WARN("DI: read of {:x} bytes to {:08x}, past the end of memory (dropped)", len, s_mar);
            break;
        }
        if (s_cr & CR_DMA)
        {
            std::vector<uint8_t> buf(len);
            Disc_ReadPartition(off, len, buf.data());
            memcpy(PhysPtr(s_mar), buf.data(), len);
            s_mar += len;
            s_len -= len;
        }
        // the data takes a moment: about 32 MiB/s, much faster than a real drive's 3 MiB/s
        ticks += (uint64_t)len * TB_FREQ / (32u << 20);
        break;
    }
    case 0x12:   // inquiry: drive information (revision, device code, release date)
        if (s_cr & CR_DMA)
        {
            static const uint8_t info[0x20] = { 0x00, 0x00, 0x00, 0x02, 0x20, 0x06, 0x04, 0x02, 0x61 };
            memcpy(PhysPtr(s_mar), info, std::min<uint32_t>(0x20, s_len));
            s_mar += std::min<uint32_t>(0x20, s_len);
            s_len -= std::min<uint32_t>(0x20, s_len);
        }
        break;
    case 0xAB:   // seek
    case 0xE3:   // stop the motor
    case 0xE4:   // audio buffer configuration (streaming off)
        s_imm = 0;
        break;
    case 0xE0:   // request error: no error
        s_imm = 0;
        break;
    case 0xE1:   // audio streaming: not supported (the game streams its music through the DSP)
        LOG_WARN("DI: audio streaming command {:08x} {:08x} {:08x} (no disc audio)", s_cmd[0], s_cmd[1], s_cmd[2]);
        s_imm = 0;
        break;
    case 0xE2:   // audio status: not playing
        s_imm = 0;
        break;
    default:
        LOG_WARN("DI: unknown command {:08x} {:08x} {:08x}", s_cmd[0], s_cmd[1], s_cmd[2]);
        s_imm = 0;
        break;
    }
    return ticks;
}
}

uint32_t DI_Read32(uint32_t off)
{
    if (!g_isGameCube)
    {
        // 0x24 = DICFG, probed by the Wii OS at boot; the drive is driven through IOS instead
        if (off == 0x24) LOG_DEBUG("DI read {:02x}", off);
        else LOG_WARN("DI read {:02x}", off);
        return 0;
    }
    switch (off)
    {
    case 0x00: return s_sr;
    case 0x04: return s_cvr;
    case 0x08: return s_cmd[0];
    case 0x0C: return s_cmd[1];
    case 0x10: return s_cmd[2];
    case 0x14: return s_mar;
    case 0x18: return s_len;
    case 0x1C: return s_cr;
    case 0x20: return s_imm;
    case 0x24: return s_cfg;
    }
    return 0;
}

void DI_Write32(uint32_t off, uint32_t v)
{
    if (!g_isGameCube)
    {
        LOG_WARN("DI write {:02x} = {:08x}", off, v);
        return;
    }
    switch (off)
    {
    case 0x00:
    {
        uint32_t ints = SR_DEINT | SR_TCINT | SR_BRKINT;
        s_sr = (s_sr & ints & ~(v & ints)) | (v & (SR_DEINTMASK | SR_TCINTMASK | SR_BRKINTMASK));
        // break: stops the running command (DVDCancel); every command here is already done
        // except for its interrupt, which the break interrupt replaces
        if ((v & SR_BRK) && (s_cr & CR_TSTART))
        {
            Sched_Cancel(s_evtDone);
            s_cr &= ~CR_TSTART;
            s_sr |= SR_BRKINT;
        }
        UpdateInterrupt();
        break;
    }
    case 0x04:
        s_cvr = (s_cvr & ~CVR_INTMASK & ~(v & CVR_INT)) | (v & CVR_INTMASK);
        UpdateInterrupt();
        break;
    case 0x08: s_cmd[0] = v; break;
    case 0x0C: s_cmd[1] = v; break;
    case 0x10: s_cmd[2] = v; break;
    case 0x14: s_mar = v & 0x03FFFFE0; break;
    case 0x18: s_len = v & 0x03FFFFE0; break;
    case 0x1C:
        s_cr = v;
        if (v & CR_TSTART) Sched_ScheduleIn(s_evtDone, RunCommand());
        break;
    case 0x20: s_imm = v; break;
    default: break;
    }
}

void DI_Init()
{
    s_evtDone = Sched_RegisterEvent("DI", DoneEvent);
    s_cvr = 0;   // lid closed, disc in
}
