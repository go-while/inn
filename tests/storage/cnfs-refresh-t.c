/* Exercise the CNFS reader's header refresh with controlled clocks. */

#include "portable/system.h"
#include "portable/clock.h"

#define LIBTEST_NEW_FORMAT 1
#include "tap/basic.h"

static struct timeval elapsed;
static time_t wall = 10000;

#define inn_deadline_now_r(state) ((void) (state), elapsed)
#undef time
#define time(arg) wall
#include "../../storage/cnfs/cnfs.c"
#undef time
#undef inn_deadline_now_r

/* Ask for a different cycle so the lookup stops before reading the bitmap. */
static void
lookup(CYCBUFF *buffer, uint32_t cycle)
{
    (void) CNFSArtMayBeHere(buffer, 0, cycle);
}

int
main(void)
{
    CYCBUFF buffer = {0};
    CYCBUFFEXTERN header = {0};

    plan(6);
    SMpreopen = true;
    SMopenmode = false;
    cycbufftab = &buffer;
    buffer.bitfield = &header;
    refresh_interval = 30;
    strlcpy(header.freea, "100", sizeof(header.freea));
    strlcpy(header.updateda, "1", sizeof(header.updateda));
    strlcpy(header.cyclenuma, "2", sizeof(header.cyclenuma));
    lookup(&buffer, 100);
    is_int(2, buffer.cyclenum, "initial lookup refreshes at elapsed zero");

    strlcpy(header.cyclenuma, "3", sizeof(header.cyclenuma));
    wall += 3600;
    elapsed.tv_sec = 30;
    lookup(&buffer, 100);
    is_int(2, buffer.cyclenum, "a forward step does not expire the interval");
    strlcpy(header.cyclenuma, "4", sizeof(header.cyclenuma));
    wall -= 7200;
    elapsed.tv_sec++;
    lookup(&buffer, 100);
    is_int(4, buffer.cyclenum, "a backward step does not delay the refresh");

    strlcpy(header.cyclenuma, "6", sizeof(header.cyclenuma));
    lookup(&buffer, 5);
    is_int(6, buffer.cyclenum,
           "possible rollover still refreshes immediately");
    strlcpy(header.cyclenuma, "7", sizeof(header.cyclenuma));
    elapsed.tv_sec += 31;
    lookup(&buffer, 100);
    is_int(7, buffer.cyclenum, "periodic refresh continues");

    /* Detach the stack buffer before shutdown frees the buffer list.
       Reopen within the same refresh interval, without a rollover. */
    cycbufftab = NULL;
    cnfs_shutdown();
    cycbufftab = &buffer;
    strlcpy(header.cyclenuma, "9", sizeof(header.cyclenuma));
    lookup(&buffer, 100);
    is_int(9, buffer.cyclenum, "first lookup after shutdown refreshes");
    return 0;
}
