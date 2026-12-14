/* SDL.h -- LDuke: the few SDL names Chocolate Duke3D's kept files use (there is no SDL on the machine) */
/* */
/* The calls are answered by sw/port/dk_sdl.c: nothing to grab, no cursor, no subsystems. */
#ifndef LDUKE_SDL_H
#define LDUKE_SDL_H

/* the sized types */
#include <stdint.h>

/* SDL_WM_GrabInput's modes */
#define SDL_GRAB_QUERY (-1)
#define SDL_GRAB_OFF 0
#define SDL_GRAB_ON 1
/* SDL_QuitSubSystem's video flag */
#define SDL_INIT_VIDEO 0x00000020u

/* the screen surface (never made: the machine's frame buffer is the screen) */
typedef struct SDL_Surface
{
    int32_t i32_w;
    int32_t i32_h;
    void *p_pixels;
} SDL_Surface;

/* a mutex (one CPU, no threads: nothing to lock) */
typedef struct SDL_mutex
{
    int32_t i32_unused;
} SDL_mutex;

/* the calls */
void SDL_Quit(void);
void SDL_QuitSubSystem(uint32_t ui32_flags);
int SDL_WM_GrabInput(int i_mode);
int SDL_ShowCursor(int i_toggle);
SDL_mutex *SDL_CreateMutex(void);
void SDL_DestroyMutex(SDL_mutex *ps_mutex);
int SDL_mutexP(SDL_mutex *ps_mutex);
int SDL_mutexV(SDL_mutex *ps_mutex);

#endif
