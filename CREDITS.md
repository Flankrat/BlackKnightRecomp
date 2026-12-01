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

## Ideas and references

These projects inspired parts of RecompArch's design or plans. No code from the GPL-3.0
projects is used; features inspired by them are written from scratch from public format
documentation.

- [UnleashedRecomp](https://github.com/hedge-dev/UnleashedRecomp) (GPL-3.0): the idea of a
  native PC program built from the user's own copy of a game.
- [XenonRecomp](https://github.com/hedge-dev/XenonRecomp) and
  [XenosRecomp](https://github.com/hedge-dev/XenosRecomp) (MIT): planned base of the
  Xbox 360 support.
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
