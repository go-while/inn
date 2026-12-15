/* Elapsed time for deadlines in single-threaded programs. */

#ifndef PORTABLE_CLOCK_H
#define PORTABLE_CLOCK_H

#include "portable/system.h"

#ifdef HAVE_SYS_TIME_H
#    include <sys/time.h>
#endif
#include <time.h>

BEGIN_DECLS

/* Time since the first call, shared by all callers in this process.
   Use only for intervals.  Never compare with calendar timestamps. */
struct timeval inn_deadline_now(void);

/* Seconds and fractional seconds for elapsed-time statistics. */
static inline double
inn_deadline_seconds(void)
{
    struct timeval now = inn_deadline_now();

    return (double) now.tv_sec + (double) now.tv_usec / 1000000;
}

/* Split a nonnegative interval into seconds and microseconds for select. */
static inline struct timeval
inn_timeval_from_usec(int64_t usec)
{
    struct timeval tv;

    tv.tv_sec = usec / 1000000;
    tv.tv_usec = usec % 1000000;
    return tv;
}

/* Subtract before rounding, including across a second boundary. */
static inline int64_t
inn_elapsed_msec(struct timeval start, struct timeval end)
{
    int64_t usec = (int64_t) (end.tv_sec - start.tv_sec) * 1000000;

    return (usec + end.tv_usec - start.tv_usec) / 1000;
}

END_DECLS

#endif /* PORTABLE_CLOCK_H */
