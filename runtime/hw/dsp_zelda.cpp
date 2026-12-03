// The DSP microcode Nintendo's own games use (JAudio's "DAC" ucode; Dolphin calls it Zelda):
// Animal Crossing, Pikmin 1/2, Luigi's Mansion, Super Mario Sunshine, Wind Waker, Twilight
// Princess, Four Swords Adventures, Mario Kart: Double Dash, Super Mario Galaxy... The
// mail protocol follows Dolphin's DSPHLE/UCodes/Zelda.cpp (GPL-2.0-or-later, used here
// under GPL-2.0): commands arrive as mails, each acknowledged; rendering is synchronised
// with the CPU frame by frame (and, in the standard protocol, 16 voices at a time).
//
// Before this every ucode was answered as AX, so these games waited forever for replies
// AX never sends. This answers the protocol and renders silence (zeros in the output
// buffers, so the game never plays stale data); mixing the voices is the next step.
#include "dsp.h"
#include "../kernel/memory.h"
#include "../log.h"

#include <cstring>

namespace
{
// per-version behaviour (Dolphin's ZeldaUCodeFlag, only the bits the protocol uses)
enum : uint32_t
{
    NO_ARAM = 0x001, LIGHT_PROTOCOL = 0x004, SYNC_PER_FRAME = 0x040, NO_CMD_0D = 0x080,
    SUPPORTS_GBA_CRYPTO = 0x100, WEIRD_CMD_0C = 0x200, COMBINED_CMD_0D = 0x400,
};
struct Version { uint32_t crc, flags; const char* games; };
const Version kVersions[] = {
    { 0x24B22038, LIGHT_PROTOCOL | NO_CMD_0D | WEIRD_CMD_0C, "GameCube IPL (NTSC)" },
    { 0x6BA3B3EA, LIGHT_PROTOCOL | NO_CMD_0D, "GameCube IPL (PAL)" },
    { 0xDF059F68, LIGHT_PROTOCOL | NO_CMD_0D | SUPPORTS_GBA_CRYPTO, "Pikmin demo" },
    { 0x4BE6A5CB, LIGHT_PROTOCOL | NO_CMD_0D | SUPPORTS_GBA_CRYPTO, "Pikmin, Animal Crossing" },
    { 0x42F64AC4, LIGHT_PROTOCOL | NO_CMD_0D | WEIRD_CMD_0C, "Luigi's Mansion" },
    { 0x267FD05A, SYNC_PER_FRAME | NO_CMD_0D, "Pikmin (PAL)" },
    { 0x56D36052, SYNC_PER_FRAME | NO_CMD_0D, "Super Mario Sunshine" },
    { 0x86840740, 0, "Wind Waker" },
    { 0x2FCDF1EC, 0, "Zelda collections, Four Swords, Mario Kart DD, Pikmin 2" },
    { 0x6CA33A6D, COMBINED_CMD_0D, "Twilight Princess (GC), DK Jungle Beat" },
    { 0x6C3F6F94, NO_ARAM | COMBINED_CMD_0D, "Twilight Princess (Wii)" },
    { 0xD643001F, NO_ARAM | COMBINED_CMD_0D, "Super Mario Galaxy 1/2" },
    { 0xB7EB9A9C, NO_ARAM | COMBINED_CMD_0D, "Pikmin (New Play Control)" },
    { 0xEAEB38CC, NO_ARAM | COMBINED_CMD_0D, "Pikmin 2 (New Play Control)" },
};

// task mails (Dolphin's UCodes.h)
constexpr uint32_t DSP_INIT = 0xDCD10000, DSP_SYNC = 0xDCD10004, DSP_FRAME_END = 0xDCD10005;
constexpr uint32_t TASK_MAIL_TO_DSP = 0xCDD10000, MAIL_RESUME = 0xCDD10000, MAIL_NEW_UCODE = 0xCDD10001,
                   MAIL_RESET = 0xCDD10002, MAIL_CONTINUE = 0xCDD10003;
constexpr uint32_t kFrameBytes = 0x50 * 2;   // one frame: 80 samples per channel, 16-bit

enum class State { Waiting, Rendering, WritingCmd, Halted };

struct Zelda
{
    uint32_t flags = 0;
    State state = State::Waiting;
    uint32_t expectedCmdMails = 0;
    uint32_t cmd[64] = {};
    uint32_t readOff = 0, writeOff = 0, pending = 0;
    bool canExecute = true;
    // rendering: frames asked for, the one being made, voices per frame and the
    // voices the CPU has allowed so far (standard protocol: 16 at a time)
    uint32_t requestedFrames = 0, currFrame = 0, voicesPerFrame = 0, currVoice = 0, syncMaxVoice = 0;
    bool syncSecondHalf = false;
    uint32_t lbuf = 0, rbuf = 0;   // output buffers, advanced a frame at a time
} z;

bool Light() { return z.flags & LIGHT_PROTOCOL; }
bool RenderingInProgress() { return z.currFrame != z.requestedFrames; }

void Write32(uint32_t v) { z.cmd[z.writeOff] = v; z.writeOff = (z.writeOff + 1) % 64; }
uint32_t Read32()
{
    if (z.readOff == z.writeOff) { LOG_WARN("DSP (Zelda): reading too many command words"); return 0; }
    uint32_t v = z.cmd[z.readOff];
    z.readOff = (z.readOff + 1) % 64;
    return v;
}

void Ack(bool doneRendering, uint16_t sync)
{
    if (Light())
    {
        // the light protocol answers with the command handler's address in DSP code
        DSP_PushMail(0x80000000u | (2 * ((sync >> 8) & 0x7F) + 0x62), false, 0);
        return;
    }
    DSP_PushMail(doneRendering ? DSP_FRAME_END : DSP_SYNC, true, 0);
    if (!doneRendering) DSP_PushMail(0xF3550000u | sync, false, 0);
}

// One frame of output: silence for now (the voices aren't mixed yet), written where the
// game reads it so it never plays what was there before.
void FinishFrame()
{
    if (z.lbuf) memset(PhysPtr(z.lbuf), 0, kFrameBytes);
    if (z.rbuf) memset(PhysPtr(z.rbuf), 0, kFrameBytes);
    z.lbuf += kFrameBytes;
    z.rbuf += kFrameBytes;
}

void RenderAudio()
{
    if (!RenderingInProgress()) return;
    while (z.currFrame < z.requestedFrames)
    {
        // the standard protocol renders 16 voices per sync mail; stop at the last allowed
        while (z.currVoice < z.voicesPerFrame)
        {
            if (z.currVoice >= z.syncMaxVoice) return;
            z.currVoice++;
        }
        if (!Light()) Ack(false, (uint16_t)(0xFF00 | z.currFrame));
        FinishFrame();
        z.currVoice = 0;
        z.syncMaxVoice = 0;
        z.currFrame++;
    }
    if (!Light())
    {
        Ack(true, 0);
        z.canExecute = false;   // until the CPU's MAIL_CONTINUE
    }
    else
        z.state = State::Waiting;
}

void RunPendingCommands()
{
    if (RenderingInProgress() || !z.canExecute) return;
    while (z.pending)
    {
        uint32_t m = Read32();
        if (!(m & 0x80000000)) continue;
        uint32_t command = (m >> 24) & 0x7F;
        uint16_t sync = (uint16_t)(m >> 16);
        z.pending--;
        switch (command)
        {
        case 0x00: case 0x0A: case 0x0B: case 0x0F:   // no-ops
            Ack(false, sync);
            break;
        case 0x03:
            if (!Light()) Ack(false, sync);
            break;
        case 0x01:   // setup: voice blocks, resampling/pattern tables, AFC coefficients, reverb
            z.voicesPerFrame = m & 0xFFFF;
            Read32(); Read32(); Read32(); Read32();
            Ack(false, sync);
            break;
        case 0x02:   // render frames into the two output buffers
            z.requestedFrames = (m >> 16) & 0xFF;
            z.lbuf = Read32();
            z.rbuf = Read32();
            if (z.flags & COMBINED_CMD_0D) { Read32(); Read32(); }
            z.currFrame = 0;
            z.currVoice = 0;
            if (Light())
            {
                Ack(false, (uint16_t)z.requestedFrames);
                z.state = State::Rendering;
            }
            else
                RenderAudio();
            return;   // nothing else runs until rendering is done
        case 0x0C:
            if (z.flags & SUPPORTS_GBA_CRYPTO) { Read32(); LOG_WARN("DSP (Zelda): GBA crypto command not done"); }
            else if (z.flags & WEIRD_CMD_0C) { Read32(); Read32(); }
            Ack(false, sync);
            break;
        case 0x0D:
            if (!(z.flags & NO_CMD_0D)) Read32();
            Ack(false, sync);
            break;
        case 0x0E:   // Wii: where its "ARAM" is in main memory
            Read32();
            Ack(false, sync);
            break;
        default:   // 04-09 crash the real ucode; anything else doesn't exist
            LOG_WARN("DSP (Zelda): command {:02x} ({:08x}): halting", command, m);
            z.state = State::Halted;
            return;
        }
    }
}
}  // namespace

const char* DSPZelda_Version(uint32_t crc)
{
    for (const Version& v : kVersions)
        if (v.crc == crc) return v.games;
    return nullptr;
}

void DSPZelda_Start(uint32_t crc)
{
    z = Zelda{};
    for (const Version& v : kVersions)
        if (v.crc == crc) z.flags = v.flags;
    if (Light())
        DSP_PushMail(0x88881111, false, 0);
    else
    {
        DSP_PushMail(DSP_INIT, true, 0);
        DSP_PushMail(0xF3551111, false, 0);   // handshake
    }
}

DSPZeldaResult DSPZelda_HandleMail(uint32_t mail)
{
    switch (z.state)
    {
    case State::Waiting:
        if (Light())
        {
            // a command's first word; the light protocol has no length, so it's known per command
            Write32(mail);
            bool add = true;
            switch ((mail >> 24) & 0x7F)
            {
            case 0x00: z.expectedCmdMails = 0; break;
            case 0x01: z.expectedCmdMails = 4; break;
            case 0x02: z.expectedCmdMails = 2; break;
            case 0x03: add = false; break;   // straight back to the dispatcher
            case 0x0C:
                z.expectedCmdMails = (z.flags & SUPPORTS_GBA_CRYPTO) ? 1 : (z.flags & WEIRD_CMD_0C) ? 2 : 0;
                break;
            default:
                LOG_WARN("DSP (Zelda): unknown light-protocol command {:08x}", mail);
                z.expectedCmdMails = 0;
                break;
            }
            if (z.expectedCmdMails) z.state = State::WritingCmd;
            else if (add) { z.pending++; RunPendingCommands(); }
            break;
        }
        if (mail & 0x80000000)
        {
            // the CPU's answer at the end of rendering (CDD1 prefix, not checked by the ucode)
            mail = TASK_MAIL_TO_DSP | (mail & 0xFFFF);
            switch (mail)
            {
            case MAIL_NEW_UCODE:
                z.canExecute = true;
                RunPendingCommands();
                return DSPZeldaResult::NewUCode;
            case MAIL_RESET:
                z.state = State::Halted;
                return DSPZeldaResult::Reset;
            case MAIL_CONTINUE:
                z.canExecute = true;
                RunPendingCommands();
                break;
            default:   // MAIL_RESUME and anything else: halt
                z.state = State::Halted;
                break;
            }
        }
        else if (!(mail & 0xFFFF))
            z.state = RenderingInProgress() ? State::Rendering : State::Halted;   // a sync mail
        else
        {
            z.state = State::WritingCmd;
            z.expectedCmdMails = mail & 0xFFFF;
        }
        break;

    case State::Rendering:
        if (Light())
        {
            // one mail renders everything; then the DSP interrupts the CPU
            z.syncMaxVoice = 0xFFFFFFFF;
            RenderAudio();
            DSP_RaiseInterrupt();
        }
        else if (z.flags & SYNC_PER_FRAME)
        {
            // two mails of voice flags per frame
            if (z.syncSecondHalf) z.syncMaxVoice = 0xFFFF;
            RenderAudio();
            if (z.syncSecondHalf) z.state = State::Waiting;
            z.syncSecondHalf = !z.syncSecondHalf;
        }
        else
        {
            // each sync mail allows the next 16 voices
            z.syncMaxVoice = (((mail >> 16) & 0xF) + 1) << 4;
            RenderAudio();
            z.state = State::Waiting;
        }
        break;

    case State::WritingCmd:
        Write32(mail);
        if (--z.expectedCmdMails == 0)
        {
            z.pending++;
            z.state = State::Waiting;
            RunPendingCommands();
        }
        break;

    case State::Halted:
        LOG_WARN("DSP (Zelda): mail {:08x} while halted", mail);
        break;
    }
    return DSPZeldaResult::None;
}
