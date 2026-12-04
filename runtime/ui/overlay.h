#pragma once
#include <d3d11.h>

// In-game notices (Dear ImGui) drawn over the game: the interpreter-fallback notice
// (cpu/discovered.h) that tells the player to rebuild the game's code. Settings, controllers
// and the rest are in the hub's window, which stays open while the game plays (ui/hub_game.h),
// as Dolphin's main window does; nothing here takes input.
void Overlay_Init(void* window, ID3D11Device* device, ID3D11DeviceContext* ctx);
bool Overlay_Ready();   // initialised (never during TAS runs)
// Render thread, once per presented frame, with the target (w x h) bound.
void Overlay_Render(float w, float h);
