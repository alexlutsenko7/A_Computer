/* dk_main.c -- LDuke: the program's start: the tick interrupt on, then the game's own main (game.c, */
/* compiled as duke_main) with a command line of just its name */
#include <stdint.h>
#include <stdio.h>
/* the port */
#include "lduke.h"

/* the arguments: one, the program's name */
#define ARGS 1
/* the game's main (game.c's main, renamed by build.sh) */
int duke_main(int i_argc, char **ppc_argv);

/* the program's name, the argument list (the C standard's NULL at the end) */
static char g_ac_name[] = "duke3d";
static char *g_apc_argv[ARGS + 1] = { g_ac_name, NULL };

/* the start: the text screen shows the messages, the tick runs the sound */
int main(void)
{
/* local variables */
    int i_result;

/* start values */
    i_result = 0;
    con_enable(1u);
    printf("LDuke: Duke Nukem 3D on the L computer\n");
    IO_REG(R_TICK) = TICK_ON | TICK_CLEAR;
    ints_start();
    i_result = duke_main(ARGS, g_apc_argv);
    return i_result;
}
