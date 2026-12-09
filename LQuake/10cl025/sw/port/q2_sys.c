/* q2_sys.c -- LQuake: Quake II's system functions (Sys_*), the hunk, the network loopback, main */
/* */
/* The game runs as one program on the machine's CPU: no processes, no threads, the game library linked in */
/* (GAME_HARD_LINKED). Time from the microsecond counter; keys from q2_input.c; files and the folder lists */
/* through the ESP32 (q2_files.c). The hunk (models, sounds, the map) is an arena of its own (HUNK_BASE .. */
/* HUNK_END), used as the game uses it: one block at a time, freed in any order, the arena shrinking when */
/* its top blocks are free. Network: the loopback between the game's client and server only. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
#include "client/client.h"
#include "lquake.h"

/* the hunk's arena; blocks at most; their sizes in steps of a cache line */
#define HUNK_BASE 0x01800000u
#define HUNK_END 0x02000000u
#define HUNKS 64
#define HUNK_ALIGN 31
/* microseconds in a millisecond; an error message's length */
#define US_PER_MS 1000u
#define TEXT_LEN 1024
/* a found file's name */
#define FIND_NAME 64
/* the loopback's messages per direction (a power of two), its two directions */
#define MAX_LOOPBACK 4
#define LOOP_DIRS 2
/* yes / no */
#define YES 1
#define NO 0

/* a hunk block: its start, its size, freed */
typedef struct
{
    uint8_t *pui8_base;
    int32_t i32_size;
    int32_t i32_freed;
} hunk_t;
/* one loopback message, one direction */
typedef struct
{
    byte aui8_data[MAX_MSGLEN];
    int32_t i32_len;
} loopmsg_t;
typedef struct
{
    loopmsg_t as_msgs[MAX_LOOPBACK];
    int32_t i32_get;
    int32_t i32_send;
} loopback_t;

/* the hunk's blocks, the loopback */
static hunk_t g_as_hunks[HUNKS];
static loopback_t g_as_loop[LOOP_DIRS];
/* the folder search: its folder, its pattern, the path found, the next file's number */
static char g_ac_find_dir[MAX_OSPATH];
static char g_ac_find_pat[MAX_OSPATH];
static char g_ac_find_out[MAX_OSPATH];
#ifdef L_TIMEDEMO
/* the speed test: the demo as fast as it goes, no sound */
static char *g_apc_argv[] = { "quake2", "+set", "timedemo", "1", "+set", "s_initsound", "0", "+demomap", "q2demo1.dm2", NULL };
#define ARGC 9
#else
/* the game: straight to its main menu (a command on the command line: no attract demo at the start) */
static char *g_apc_argv[] = { "quake2", "+menu_main", NULL };
#define ARGC 2
#endif

/* Quake II's (names as its code uses them) */
int curtime;
unsigned sys_frame_time;
struct cvar_s *in_joystick;
/* the time's start; the folder search's next file */
static uint64_t g_ui64_base = 0;
static uint32_t g_ui32_find_n = 0;
/* the hunk: blocks in use, the arena's top, the block being filled, its limit */
static int32_t g_i32_nh = 0;
static uint8_t *g_pui8_top = (uint8_t *)HUNK_BASE;
static uint8_t *g_pui8_cur = NULL;
static int32_t g_i32_max = 0;

/* the other files' */
int q2_list(const char *pc_dir, uint32_t ui32_n, char *pc_name, uint32_t ui32_max);
void q2_input_poll(void);
void *GetGameAPI(void *p_import);

/* milliseconds since the first call */
int Sys_Milliseconds(void)
{
    if (g_ui64_base == 0u)
    {
        g_ui64_base = time_us();
    }
    curtime = (int)((time_us() - g_ui64_base) / US_PER_MS);
    return curtime;
}

/* folders: the card set has them */
void Sys_Mkdir(char *pc_path)
{
    (void)pc_path;
}

/* a fatal error: on the screen, then the machine waits (lq_con.c) */
void Sys_Error(char *pc_error, ...)
{
/* local variables */
    char ac_text[TEXT_LEN];
    va_list s_args;

/* start values */
    va_start(s_args, pc_error);
    vsnprintf(ac_text, sizeof(ac_text), pc_error, s_args);
    va_end(s_args);
    printf("Sys_Error: %s\n", ac_text);
    con_fatal(ac_text);
}

/* quit: the CPU restarts */
void Sys_Quit(void)
{
    printf("Sys_Quit\n");
    IO_REG(R_CTRL) = CTRL_RESTART;
    for (;;)
    {
    }
}

/* the game library is linked in */
void Sys_UnloadGame(void)
{
}

/* (its interface straight from the game's code) */
void *Sys_GetGameAPI(void *p_parms)
{
    return GetGameAPI(p_parms);
}

/* no text console input */
char *Sys_ConsoleInput(void)
{
    return NULL;
}

/* the game's console text to the text screen / debug register */
void Sys_ConsoleOutput(char *pc_string)
{
    printf("%s", pc_string);
}

/* the keys, then the frame's time */
void Sys_SendKeyEvents(void)
{
    q2_input_poll();
    sys_frame_time = (unsigned)Sys_Milliseconds();
}

/* no windows, no copy protection, no clipboard */
void Sys_AppActivate(void)
{
}

/* (as above) */
void Sys_CopyProtect(void)
{
}

/* (as above) */
char *Sys_GetClipboardData(void)
{
    return NULL;
}

/* a name against a pattern of * and ? (any case) */
static int32_t glob_match(const char *pc_pat, const char *pc_name)
{
/* local variables */
    int32_t i32_match;

/* start values */
    i32_match = NO;
    if (*pc_pat == '\0')
    {
        i32_match = (*pc_name == '\0') ? YES : NO;
    }
    else if (*pc_pat == '*')
    {
/* none or more characters */
        i32_match = glob_match(pc_pat + 1, pc_name);
        if ((i32_match == NO) && (*pc_name != '\0'))
        {
            i32_match = glob_match(pc_pat, pc_name + 1);
        }
    }
    else if ((*pc_name != '\0') &&
             ((*pc_pat == '?') || (tolower((unsigned char)*pc_pat) == tolower((unsigned char)*pc_name))))
    {
/* one character */
        i32_match = glob_match(pc_pat + 1, pc_name + 1);
    }
    return i32_match;
}

/* the folder's next file that fits the pattern (its path), or NULL; only files are listed, no folders */
char *Sys_FindNext(unsigned ui_musthave, unsigned ui_canthave)
{
/* local variables */
    char ac_name[FIND_NAME];
    char *pc_found;
    int32_t i32_more;

/* start values */
    pc_found = NULL;
    i32_more = ((ui_musthave & SFF_SUBDIR) == 0u) ? YES : NO;
    (void)ui_canthave;
    while ((pc_found == NULL) && (i32_more != NO))
    {
        if (q2_list(g_ac_find_dir, g_ui32_find_n, ac_name, sizeof(ac_name)) != 0)
        {
/* no more files */
            i32_more = NO;
        }
        else
        {
            g_ui32_find_n++;
            if (glob_match(g_ac_find_pat, ac_name) != NO)
            {
                Com_sprintf(g_ac_find_out, sizeof(g_ac_find_out), "%s/%s", g_ac_find_dir, ac_name);
                pc_found = g_ac_find_out;
            }
        }
    }
    return pc_found;
}

/* a folder search: "folder/pattern" */
char *Sys_FindFirst(char *pc_path, unsigned ui_musthave, unsigned ui_canthave)
{
/* local variables */
    char *pc_slash;
    char *pc_found;

/* start values */
    pc_slash = strrchr(pc_path, '/');
    pc_found = NULL;
    if ((pc_slash != NULL) && ((size_t)(pc_slash - pc_path) < sizeof(g_ac_find_dir)))
    {
/* the folder and the pattern apart */
        memcpy(g_ac_find_dir, pc_path, (size_t)(pc_slash - pc_path));
        g_ac_find_dir[pc_slash - pc_path] = '\0';
        strncpy(g_ac_find_pat, pc_slash + 1, sizeof(g_ac_find_pat) - 1u);
        g_ac_find_pat[sizeof(g_ac_find_pat) - 1u] = '\0';
        g_ui32_find_n = 0;
        pc_found = Sys_FindNext(ui_musthave, ui_canthave);
    }
    return pc_found;
}

/* the search is over */
void Sys_FindClose(void)
{
    g_ui32_find_n = 0;
}

/* nothing to set up */
void Sys_Init(void)
{
}

/* a hunk block starts at the arena's top */
void *Hunk_Begin(int i_maxsize)
{
    if (g_i32_nh == HUNKS)
    {
        Sys_Error("Hunk_Begin: too many hunks");
    }
    g_pui8_cur = g_pui8_top;
    g_i32_max = i_maxsize;
    g_as_hunks[g_i32_nh].pui8_base = g_pui8_top;
    g_as_hunks[g_i32_nh].i32_size = 0;
    g_as_hunks[g_i32_nh].i32_freed = NO;
    g_i32_nh++;
    return g_pui8_cur;
}

/* memory from the block being filled (cleared) */
void *Hunk_Alloc(int i_size)
{
/* local variables */
    uint8_t *pui8_mem;
    hunk_t *ps_hunk;

/* start values: whole cache lines */
    ps_hunk = &g_as_hunks[g_i32_nh - 1];
    i_size = (i_size + HUNK_ALIGN) & ~HUNK_ALIGN;
    pui8_mem = g_pui8_cur + ps_hunk->i32_size;
    ps_hunk->i32_size += i_size;
    if ((ps_hunk->i32_size > g_i32_max) || ((uintptr_t)(g_pui8_cur + ps_hunk->i32_size) > HUNK_END))
    {
        Sys_Error("Hunk_Alloc overflow");
    }
    memset(pui8_mem, 0, (size_t)i_size);
    return pui8_mem;
}

/* the block is done: the arena's top behind it */
int Hunk_End(void)
{
    g_pui8_top = g_pui8_cur + g_as_hunks[g_i32_nh - 1].i32_size;
    return g_as_hunks[g_i32_nh - 1].i32_size;
}

/* a block freed; the arena shrinks over the free blocks at its top */
void Hunk_Free(void *p_buf)
{
/* local variables */
    int32_t i32_index;

/* start values */
    i32_index = 0;
    for (i32_index = 0; i32_index < g_i32_nh; i32_index++)
    {
        if (g_as_hunks[i32_index].pui8_base == p_buf)
        {
            g_as_hunks[i32_index].i32_freed = YES;
        }
    }
    while ((g_i32_nh > 0) && (g_as_hunks[g_i32_nh - 1].i32_freed != NO))
    {
        g_i32_nh--;
        g_pui8_top = g_as_hunks[g_i32_nh].pui8_base;
    }
}

/* ---- the network: the loopback only (one player) ---- */
/* every address is the loopback's */
qboolean NET_CompareAdr(netadr_t s_a, netadr_t s_b)
{
    return (s_a.type == s_b.type) ? true : false;
}

/* (as above) */
qboolean NET_CompareBaseAdr(netadr_t s_a, netadr_t s_b)
{
    return (s_a.type == s_b.type) ? true : false;
}

/* (as above) */
char *NET_AdrToString(netadr_t s_a)
{
    (void)s_a;
    return "loopback";
}

/* (as above) */
qboolean NET_StringToAdr(char *pc_s, netadr_t *ps_a)
{
    (void)pc_s;
    memset(ps_a, 0, sizeof(*ps_a));
    ps_a->type = NA_LOOPBACK;
    return true;
}

/* (as above) */
qboolean NET_IsLocalAddress(netadr_t s_adr)
{
    return (s_adr.type == NA_LOOPBACK) ? true : false;
}

/* the next message to this side, if one waits */
qboolean NET_GetPacket(netsrc_t e_sock, netadr_t *ps_from, sizebuf_t *ps_message)
{
/* local variables */
    loopback_t *ps_loop;
    int32_t i32_slot;
    qboolean b_got;

/* start values */
    ps_loop = &g_as_loop[e_sock];
    i32_slot = 0;
    b_got = false;
/* messages that were overwritten are lost */
    if ((ps_loop->i32_send - ps_loop->i32_get) > MAX_LOOPBACK)
    {
        ps_loop->i32_get = ps_loop->i32_send - MAX_LOOPBACK;
    }
    if (ps_loop->i32_get < ps_loop->i32_send)
    {
        i32_slot = ps_loop->i32_get & (MAX_LOOPBACK - 1);
        ps_loop->i32_get++;
        memcpy(ps_message->data, ps_loop->as_msgs[i32_slot].aui8_data, (size_t)ps_loop->as_msgs[i32_slot].i32_len);
        ps_message->cursize = ps_loop->as_msgs[i32_slot].i32_len;
        memset(ps_from, 0, sizeof(*ps_from));
        ps_from->type = NA_LOOPBACK;
        b_got = true;
    }
    return b_got;
}

/* a message to the other side */
void NET_SendPacket(netsrc_t e_sock, int i_length, void *p_data, netadr_t s_to)
{
/* local variables */
    loopback_t *ps_loop;
    int32_t i32_slot;

/* start values */
    ps_loop = &g_as_loop[e_sock ^ 1];
    i32_slot = ps_loop->i32_send & (MAX_LOOPBACK - 1);
    (void)s_to;
    ps_loop->i32_send++;
    memcpy(ps_loop->as_msgs[i32_slot].aui8_data, p_data, (size_t)i_length);
    ps_loop->as_msgs[i32_slot].i32_len = i_length;
}

/* nothing to set up, change, wait for or shut down */
void NET_Init(void)
{
}

/* (as above) */
void NET_Config(qboolean b_multiplayer)
{
    (void)b_multiplayer;
}

/* (as above) */
void NET_Sleep(int i_msec)
{
    (void)i_msec;
}

/* (as above) */
void NET_Shutdown(void)
{
}

/* the program: the game's start, then its frames */
int main(void)
{
/* local variables */
    int32_t i32_now;
    int32_t i32_old;

/* start values */
    i32_now = 0;
    i32_old = 0;
    con_enable(YES);
    printf("Quake II on L\n");
    Qcommon_Init(ARGC, g_apc_argv);
    i32_old = Sys_Milliseconds();
    for (;;)
    {
/* at least a millisecond per frame */
        do
        {
            i32_now = Sys_Milliseconds();
        } while ((i32_now - i32_old) < 1);
        Qcommon_Frame(i32_now - i32_old);
        i32_old = i32_now;
    }
    return 0;
}

#ifndef L_SND
/* no sound: the tick does nothing */
void sound_tick(void)
{
}
#endif
