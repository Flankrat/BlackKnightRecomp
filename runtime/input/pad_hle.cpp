// High-level replacement for the GameCube controller library (PAD), for games that read
// GameCube controllers (Sonic Riders: Zero Gravity). When the recipe lists these functions,
// they are replaced: a controller is reported for every connected host gamepad, with its
// state from pad_status.cpp. A game whose game_addrs.txt doesn't list them talks to the
// serial interface instead, which has the same controllers (runtime/hw/si.cpp).
#include "pad_status.h"
#include "gc_mapping.h"
#include "../config.h"
#include "../game.h"
#include "../game_addrs.h"
#include "../hw/hw.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../platform/input.h"

namespace
{
bool s_motor[4] = {};   // rumble state per port, as the game set it
}

PadType Gamepad_Type(int index)
{
    int t = g_config.controllerType[index & 3];
    if (t == 1) return PadType::GameCube;
    if (t == 2) return PadType::WiiRemote;
    if (t == 3) return PadType::RealWiiRemote;
    if (t == 4) return PadType::None;
    // auto: a GameCube game's controller (through the PAD stand-ins below, or the serial
    // interface, hw/si.cpp); on a Wii game a Wii Remote, which every Wii game takes, unless
    // its recipe says players use a GameCube controller (GameInfo::gameCubeController, Brawl).
    // Linking PADRead says nothing: Metroid Prime 3 calls it but plays only with the remote,
    // and showed "Communications with the Wii Remote have been interrupted" when Auto went by it.
    const GameInfo* game = Game_Current();
    return (g_isGameCube || (game && game->gameCubeController)) ? PadType::GameCube : PadType::WiiRemote;
}

// BOOL PADInit(void): nothing to set up
PPC_OVERRIDE(PADInit)
{
    static bool logged = false;
    if (!logged) { logged = true; LOG_INFO("PAD: GameCube controllers come from the host gamepads"); }
    ctx.r[3] = 1;
}

// u32 PADRead(PADStatus status[4]): fills all four ports; returns a bit per port that
// answered (port 1 = 0x80000000)
PPC_OVERRIDE(PADRead)
{
    uint32_t st = ctx.r[3];
    uint32_t answered = 0;
    for (int chan = 0; chan < 4; chan++)
    {
        GamepadState pad;
        // only controllers set to (or defaulting to) GameCube are plugged into a port
        bool connected = GcMapping_PortConnected(chan) && Gamepad_Type(chan) == PadType::GameCube;
        if (connected) Gamepad_Poll(chan, pad);   // (also the overlay's View button, TAS input)
        uint8_t raw[PADST_SIZE];
        PadStatus_Fill(pad, connected, raw);
        // a port the player mapped (Options > Controllers) reads through its mapping
        if (connected) GcMapping_Override(chan, raw);
        if (st)
            for (uint32_t i = 0; i < PADST_SIZE; i++) Write8(st + chan * PADST_SIZE + i, raw[i]);
        if (connected) answered |= 0x80000000u >> chan;
    }
    ctx.r[3] = answered;
}

// BOOL PADReset(u32 mask) / BOOL PADRecalibrate(u32 mask): nothing to reset
PPC_OVERRIDE(PADReset) { ctx.r[3] = 1; }
PPC_OVERRIDE(PADRecalibrate) { ctx.r[3] = 1; }

// void PADControlMotor(s32 chan, u32 command): 0 stop, 1 rumble, 2 hard stop
PPC_OVERRIDE(PADControlMotor)
{
    int chan = (int)ctx.r[3];
    if (chan < 0 || chan > 3) return;
    bool on = ctx.r[4] == 1 && g_config.rumble && Gamepad_RumbleAllowed();
    if (s_motor[chan] != on)
    {
        s_motor[chan] = on;
        Pad_SetRumble(chan, on ? 30000 : 0, on ? 20000 : 0);
    }
}
