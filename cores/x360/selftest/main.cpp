// SPDX-License-Identifier: MIT (cores/x360/LICENSE)
// recomparch_x360_check: shows that the Xbox 360 core builds (Clang, the ReXGlue SDK and its
// runtime libraries) without any game. Prints the SDK version and exits.
#include <rex/version.h>

#include <cstdio>

int main()
{
    std::printf("RecompArch Xbox 360 core: ReXGlue SDK %s\n", REXGLUE_VERSION_STRING);
    return 0;
}
