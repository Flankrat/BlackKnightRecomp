#pragma once
#include <cstdint>

void DSP_PushMail(uint32_t mail, bool interrupt, uint64_t delayTicks);
void DSP_SetAISampleRate(uint32_t rate);

// A GameCube's audio RAM (16 MiB): filled by ARAM DMA, read by the DSP for sound samples.
constexpr uint32_t kAramSize = 0x01000000;
uint8_t* DSP_ARAM();
