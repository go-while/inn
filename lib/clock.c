/* Elapsed time for deadlines in single-threaded programs. */

#include "portable/system.h"

#include <errno.h>

#include "portable/clock.h"

/* Count positive wall-clock intervals on systems without a monotonic
   clock.  After a backward step the next tick advances immediately.
   errno is preserved for callers that time a system call. */
struct timeval
inn_deadline_now(void)
{
    static bool initialized;
    static int64_t previous;
    static int64_t elapsed;
    struct timeval now;
    int64_t sample;
    int oerrno = errno;
#ifdef HAVE_CLOCK_MONOTONIC
    static bool use_wall_clock;
    struct timespec ts;

    if (!use_wall_clock && clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        sample = (int64_t) ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
    } else
#endif
    {
#ifdef HAVE_CLOCK_MONOTONIC
        /* Never subtract readings from different clocks. */
        if (!use_wall_clock) {
            use_wall_clock = true;
            initialized = false;
        }
#endif
        gettimeofday(&now, NULL);
        sample = (int64_t) now.tv_sec * 1000000 + now.tv_usec;
    }
    if (initialized && sample > previous)
        elapsed += sample - previous;
    previous = sample;
    initialized = true;
    now.tv_sec = elapsed / 1000000;
    now.tv_usec = elapsed % 1000000;
    errno = oerrno;
    return now;
}
