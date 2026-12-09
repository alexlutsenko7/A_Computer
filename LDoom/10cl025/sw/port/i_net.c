/* i_net.c -- LDoom: Doom's network interface (i_net.h): one player, no network */
/* */
/* Replaces id's Linux i_net.c (not compiled): the single-player set-up of that file only. */
#include <stdlib.h>
#include <string.h>
/* Doom's headers */
#include "doomdef.h"
#include "doomstat.h"
#include "d_net.h"
#include "i_system.h"
#include "i_net.h"

/* one tic per command, one player and node */
#define TICDUP 1
#define ONE_PLAYER 1

/* the network set up for one player */
void I_InitNetwork(void)
{
    doomcom = (doomcom_t *)malloc(sizeof(*doomcom));
    if (doomcom == NULL)
    {
/* a no-memory error ends the start */
        I_Error("I_InitNetwork: no memory");
    }
    memset(doomcom, 0, sizeof(*doomcom));
/* no extra tics, one player on one node */
    doomcom->ticdup = TICDUP;
    doomcom->extratics = 0;
    netgame = false;
/* the identification, the player */
    doomcom->id = DOOMCOM_ID;
    doomcom->numplayers = ONE_PLAYER;
    doomcom->numnodes = ONE_PLAYER;
/* alone in the game */
    doomcom->deathmatch = false;
    doomcom->consoleplayer = 0;
}

/* a network command: there is no network (Doom does not call it in a single-player game) */
void I_NetCmd(void)
{
    doomcom->remotenode = -TICDUP;
}
