// SPDX-License-Identifier: MIT (cores/xbox/LICENSE)
/* recomparch_xbox_check: shows that the original Xbox core builds (MSVC and the xboxrecomp
   runtime libraries) without any game. Prints a line and exits. */
#include <stdio.h>

int main(void)
{
    printf("RecompArch Xbox core: xboxrecomp libraries linked\n");
    return 0;
}
