# Credits

RecompArch is licensed under GPL-2.0-only (see [LICENSE](LICENSE)). It builds on the work
below; the licence texts of everything linked into the program are copied to `licenses/`
next to the exe when it is built.

## Foundation

- **[BlackKnightRecomp](https://github.com/yunophilia/BlackKnightRecomp)** by yunophilia
  (GPL-2.0-only): the GameCube/Wii static recompiler, runtime, Sonic and the Black Knight
  support and test system that RecompArch started from. Its files keep their original
  copyright and licence; RecompArch's changes are under the same licence.
- **[Dolphin](https://github.com/dolphin-emu/dolphin)** by the Dolphin Team
  (GPL-2.0-or-later): parts of the runtime are ported from or closely follow Dolphin,
  notably the AX audio HLE, the GX TEV/lighting/fog shader formulas, VI timing and the
  DSP/IOS behaviour; the SDK function names come from Dolphin's signature database. The
  Dolphin wiki and source are also the main hardware reference (VI, DSP, IOS, EXI, SI).

## Libraries in the program

| Library | Used for | Licence |
|---|---|---|
| [nod](https://github.com/encounter/nod) | reading disc images (ISO, RVZ, WBFS, ...) | MIT |
| [Dear ImGui](https://github.com/ocornut/imgui) | launcher and settings UI | MIT |
| [libarchive](https://libarchive.org) | mod archives | BSD-2-Clause |
| [zlib](https://zlib.net) | compression (libarchive) | zlib |
| liblzma from [XZ Utils](https://tukaani.org/xz/) | compression (libarchive) | 0BSD |
| [nlohmann/json](https://github.com/nlohmann/json) | JSON (mods, settings) | MIT |
| [SDL3](https://libsdl.org) (Linux) | window, input, audio | zlib |
| [dxvk-native](https://github.com/doitsujin/dxvk) (Linux) | Direct3D 11 on Vulkan | zlib |
| [vkd3d-shader](https://gitlab.winehq.org/wine/vkd3d) (Linux) | shader compilation | LGPL-2.1-or-later |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers), [SPIRV-Headers](https://github.com/KhronosGroup/SPIRV-Headers) (Linux build) | headers | MIT option of their dual licence |

## Other cores (their own builds)

| Toolkit | Used for | Licence |
|---|---|---|
| [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) | Xbox 360 core (`cores/x360`): codegen and runtime (kernel, XAM, Xenos GPU, XMA audio, input); derived from [Xenia](https://github.com/xenia-project/xenia) | BSD-3-Clause (its `rexglue` command-line tool: GPL-2.0-or-later) |
| [xboxrecomp](https://github.com/sp00nznet/xboxrecomp) | original Xbox core (`cores/xbox`): x86-to-C pipeline and runtime (kernel, D3D8, DirectSound, input) | MIT; its APU library comes from [xemu](https://github.com/xemu-project/xemu), LGPL-2.1-or-later |

These games are programs of their own, apart from the GameCube/Wii exe: its launcher
installs them and starts their program (runtime/external.cpp) but never links any of their
code. ReXGlue's runtime contains Apache-2.0 code (glslang), which can't be combined with
GPL-2.0-only code in one executable. RecompArch's own files of the Xbox 360 core,
`cores/x360/` and `recipes/x360/`, are under the MIT licence (the LICENSE file in each)
instead of the GPL-2.0-only licence of the rest of RecompArch. `cores/xbox/` is MIT too:
its host program (`cores/xbox/host/main.c`) is based on xboxrecomp's MIT-licensed
`templates/new-game` (its licence is in `cores/xbox/LICENSE-xboxrecomp`).

The launcher's reader of Xbox and Xbox 360 discs (runtime/install/xbox_disc.cpp: the XDVDFS
file system, XEX2 and XBE headers for the title ID) is written for RecompArch from public
descriptions of those formats.

## Game patches (recipes)

- **[Slippi](https://slippi.gg)**: Melee's game options are Slippi's Gecko codes, from
  [Slippi Ishiiruka](https://github.com/project-slippi/Ishiiruka)'s `GALE01r2.ini`, many built
  from [slippi-ssbm-asm](https://github.com/project-slippi/slippi-ssbm-asm) (GPL-3.0): UCF,
  widescreen, the tournament rule defaults, Salty Runback, Lagless FoD and more, by Fizzi,
  Achilles, UnclePunch, Dan Salvato, tauKhan, Magus, Myougi, mirrorbender, Zauron, Datel,
  donny2112, Jorgasms, strikebowler585, Ptomerty, Cilan and the other Slippi contributors
  (`recipes/gc/melee/options/`, under the GPL-3.0).
- **[Melee Unlocked](https://github.com/Hero88go/melee-unlocked)** by Hero88go and its
  contributors (GPL-3.0-or-later): the PAL stock icon codes, and the reference for how to
  recompile Melee with patches as options (each code compiled both ways, switched while
  playing). Its copy of the Melee decompilation's symbol list (from
  [doldecomp/melee](https://github.com/doldecomp/melee)) was used to check the recipe's
  SDK addresses.
- **Project+** by the Project+ Development Team (projectplusgame.com): the recipe's
  Project+ release runs their mod; nothing of it is in this repository (the player brings
  its files, `tools/mod_release.py`).
- **[doldecomp/brawl](https://github.com/doldecomp/brawl)** by the Brawl decompilation's
  contributors (CC0-1.0): `recipes/wii/brawl/symbols/` holds the function addresses, sizes
  and names from its symbol lists (`config/RSBE01_02`), imported with `tools/dtk_symbols.py`.

## Ideas and references

These projects inspired parts of RecompArch's design or plans. No code from the GPL-3.0
projects is used; features inspired by them are written from scratch from public format
documentation.

- [UnleashedRecomp](https://github.com/hedge-dev/UnleashedRecomp) (GPL-3.0): the idea of a
  native PC program built from the user's own copy of a game.
- [XenonRecomp](https://github.com/hedge-dev/XenonRecomp) and
  [XenosRecomp](https://github.com/hedge-dev/XenosRecomp) (MIT): the modern Xbox 360
  static recompilation approach, which the ReXGlue SDK (above) builds on.
- [DolRecomp](https://github.com/ExpansionPak/DolRecomp) and ModernGekko (GPL-3.0):
  multi-`.rel` lifting and CodeWarrior `.map` ingestion concepts (planned).
- [WiiCompiled](https://github.com/patchzyy/WiiCompiled) (GPL-3.0): ideas for Dolphin-style
  input mapping and real Wii Remote support (planned).
- [N64Recomp](https://github.com/N64Recomp/N64Recomp) and [RT64](https://github.com/rt64/rt64)
  (MIT): planned base of the N64 support.
- [Cemu](https://github.com/cemu-project/Cemu) (MPL-2.0): Wii U GX2 / Cafe OS reference
  (planned).
- Delfinovin: GameCube adapter to XInput
  bridge supported without admin rights (planned).

No game code or data is included in RecompArch; you need your own copy of each game.
