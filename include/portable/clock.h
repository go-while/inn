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

END_DECLS

#endif /* PORTABLE_CLOCK_H */
