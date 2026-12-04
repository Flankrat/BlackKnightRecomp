// A game the hub plays, talking to it (the game's side). The hub (ui/hub_game.h) starts this
// program for the game with --hub-child and a pipe on each side, as Dolphin keeps its main
// window while the game plays in its own: the hub sends a command per line on our input, we
// write status lines ("@@hub ...") on our output, among the log's lines.
//
//   hub -> game: pause | resume | toggle-pause | stop | fullscreen | screenshot
//                reload-config | reload-controllers | wiimote-scan <0|1 pair for good>
//   game -> hub: @@hub state running|paused
//                @@hub wiimote <player 0-3> <battery %, -1 none> <extension 0 none 1 Nunchuk 2 Classic 3 other>
//                @@hub scan <what a Bluetooth scan did>
#pragma once

// Starts listening to the hub (a thread); --hub-child only
void HubLink_Start();
// The render thread, once per presented frame: settings the hub changed that need it (window,
// vsync, texture filtering) are applied here
void HubLink_OnFrame();
