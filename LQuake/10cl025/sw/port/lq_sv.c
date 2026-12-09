/* lq_sv.c -- LQuake: the server's map name for the loading bar (lq_load.c includes the client's headers; */
/* Quake II's client and server headers do not go into one file) */
#include "server/server.h"
#include "lquake.h"

/* the map (or demo) the server runs or loads, "" while it runs none */
const char *sv_map(void)
{
/* local variables */
    const char *pc_name;

/* start values */
    pc_name = "";
    if (sv.state != ss_dead)
    {
        pc_name = sv.name;
    }
    return pc_name;
}
