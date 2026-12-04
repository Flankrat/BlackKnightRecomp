// Options > Controllers (the hub), as Dolphin's Controller Settings: the four GameCube
// controller ports with their mappings, and a mapping window per port where each button,
// stick direction and trigger is bound by pressing it (input/gc_mapping.h, input/devices.h).
#pragma once

// Draws the Controllers window while *open (closing it sets *open false)
void ControllersUI_Draw(bool* open);
