#pragma once
#include "ppc_context.h"

constexpr uint32_t MSR_EE = 0x8000;
constexpr uint64_t TB_FREQ = 243000000ull / 4;   // 60.75 MHz

void Cpu_Init();
void Cpu_SetFunction(uint32_t guest, PPCFunc f);
// addr is in the code of a module that is linked now and runs recompiled (tools/rel_modules.py)
bool Cpu_IsRecompiledModuleCode(uint32_t addr);
// addr is in the code of a linked module that runs recompiled: its name and the address
// it was recompiled at (stand-in address, tools/rel_modules.py)
bool Cpu_ModuleStandIn(uint32_t addr, const char** name, uint32_t* standIn);
// main.dol's code as the build had it (boot.cpp, after loading it): what ppc_icbi compares
// memory with, to find instructions the game patched while playing
void Cpu_SetOriginalCode(uint32_t addr, const uint8_t* data, uint32_t size);
// interpreter.cpp: runs the patched instruction at addr (and what it branches to) until
// the code comes back to addr + 4 (true) or returns from the function to ret, the return
// address it was called with (false; a hook that replaces the rest of the function)
bool Interp_RunPatch(PPCContext& ctx, uint8_t* base, uint32_t addr, uint32_t ret);

void Timebase_Init();
uint64_t Timebase_Now();
void Timebase_Set(uint64_t v);

uint32_t Dec_Read();
void Dec_Write(uint32_t v);
bool Dec_Expired();
void Dec_Ack();
uint64_t Dec_Deadline(bool* armed);

inline uint64_t TbFromMs(double ms) { return (uint64_t)(ms * (TB_FREQ / 1000.0)); }
