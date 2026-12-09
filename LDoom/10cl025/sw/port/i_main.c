/* i_main.c -- LDoom: the program's main (start.S calls it), Doom's main loop */
/* */
/* Replaces id's Linux i_main.c (not compiled). Before Doom starts: the WAD's name (ldoom_files.c), */
/* the text screen for the start-up messages, the environment Doom asks for (HOME). */
#include <stdlib.h>
#include <stdio.h>
/* Doom's headers */
#include "doomdef.h"
#include "m_argv.h"
#include "d_main.h"
/* the port */
#include "ldoom.h"

/* the arguments: the program's name only */
#define ARGC 1
/* setenv: replace */
#define REPLACE 1
/* yes */
#define YES 1u

/* the argument list */
static char *g_apc_argv[] = { "ldoom", NULL };

/* the program */
int main(void)
{
/* the text screen shows the start-up messages */
    con_enable(YES);
    printf("LDoom - id Software's Doom on the L computer\n");
    files_init();
/* Doom's settings file is $HOME/.doomrc; the game is looked for in "." */
    setenv("HOME", ".", REPLACE);
    if (files_iwad()[0] == '\0')
    {
        con_fatal("No WAD file: choose one with F12.");
    }
/* the game the WAD holds */
    printf("WAD: %s\n", files_iwad());
/* Doom's arguments */
    myargc = ARGC;
    myargv = g_apc_argv;
    D_DoomMain();
/* Doom's own main loop: it never returns */
    return 0;
}
