/* dk_sdl.c -- LDuke: the SDL calls of Chocolate Duke3D's kept files (compat/SDL.h): nothing to do */
/* */
/* There is no SDL on the machine. Grabbing the mouse, the cursor and the video subsystem have no meaning */
/* here; the reverb's mutex guards nothing (one CPU, the mixer runs with the tick interrupt off, */
/* dk_sound.c). SDL_Quit is the game's way out: the machine starts the program again (dk_files.c _exit). */
#include <stdint.h>
#include <stdlib.h>
/* the names */
#include "SDL.h"

/* the one mutex there is */
static SDL_mutex g_s_mutex;

/* the end of the game: nothing to close */
void SDL_Quit(void)
{
}

/* (nothing to close) */
void SDL_QuitSubSystem(uint32_t ui32_flags)
{
    (void)ui32_flags;
}

/* the input is always the machine's */
int SDL_WM_GrabInput(int i_mode)
{
    (void)i_mode;
    return SDL_GRAB_ON;
}

/* no cursor */
int SDL_ShowCursor(int i_toggle)
{
    (void)i_toggle;
    return 0;
}

/* a mutex: always the same one */
SDL_mutex *SDL_CreateMutex(void)
{
    return &g_s_mutex;
}

/* (nothing to free) */
void SDL_DestroyMutex(SDL_mutex *ps_mutex)
{
    (void)ps_mutex;
}

/* (nothing to lock) */
int SDL_mutexP(SDL_mutex *ps_mutex)
{
    (void)ps_mutex;
    return 0;
}

/* (nothing to unlock) */
int SDL_mutexV(SDL_mutex *ps_mutex)
{
    (void)ps_mutex;
    return 0;
}
