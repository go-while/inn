/* Test suite for the file descriptor bound of the innd channel table. */

#include "portable/system.h"

#include <fcntl.h>
#ifdef HAVE_SYS_TIME_H
#    include <sys/time.h>
#endif
#include <sys/wait.h>

#include "inn/innconf.h"
#include "inn/libinn.h"
#include "inn/messages.h"
#include "tap/basic.h"

#include "../../innd/innd.h"

static void
reader(CHANNEL *cp UNUSED)
{
}

/* Initialize things enough to be able to call channel functions. */
static void
initialize(void)
{
    if (access("../data/etc/inn.conf", F_OK) < 0)
        if (access("data/etc/inn.conf", F_OK) == 0)
            if (chdir("innd") != 0)
                sysbail("cannot cd to innd");
    if (!innconf_read("../data/etc/inn.conf"))
        bail("cannot read inn.conf");
    Log = fopen("/dev/null", "w");
    if (Log == NULL)
        sysbail("cannot open /dev/null");
    gettimeofday(&Now, NULL);
}

/* Test the startup calculation without changing this process's limits. */
static void
check_size(int fdlimit, int selectlimit, int expected, bool lower)
{
    bool capped;
    int size;

    size = CHANtablesize(fdlimit, selectlimit, &capped);
    is_int(expected, size, "table size for process limit %d, select limit %d",
           fdlimit, selectlimit);
    is_int(lower, capped, "%s process limit of %d with select limit %d",
           lower ? "lower" : "keep", fdlimit, selectlimit);
}

/* Distinguish the expected die() from other failures in the child. */
static int
refused(void)
{
    return 42;
}

/* Create a channel for fd in a child process and return how it ended: its
   exit status, or -1 if it did not exit normally. */
static int
create_in_child(int fd)
{
    pid_t pid;
    int status;

    fflush(stdout);
    fflush(stderr);
    pid = fork();
    if (pid < 0)
        sysbail("cannot fork");
    if (pid == 0) {
        message_fatal_cleanup = refused;
        CHANcreate(fd, CTany, CSwaiting, reader, NULL);
        _exit(0);
    }
    if (waitpid(pid, &status, 0) != pid)
        sysbail("cannot wait for child");
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

int
main(void)
{
    int low, high;
    CHANNEL *cp;

    plan(19);
    initialize();
    message_handlers_notice(0);
    alarm(30);

    /* A high process limit alone must not restrict files or children. */
    innconf->maxconnections = 50;
    MaxOutgoing = 0;
    check_size(512, 1024, 512, false);
    check_size(1024, 1024, 1024, false);
    check_size(4096, 1024, 1024, false);

    /* Only an allocation cap below both limits requires a lower limit. */
    check_size(5000, 8192, 5000, false);
    check_size(8192, 8192, 5000, true);
    innconf->maxconnections = 6000;
    MaxOutgoing = 10;
    check_size(8192, 8192, 6030, true);
    check_size(5500, 8192, 5500, false);
    innconf->maxconnections = 9000;
    check_size(16384, 8192, 8192, false);

    /* Two descriptors, low < high.  A table of high entries has room for low
       but not for high, which is one past its last entry. */
    low = open("/dev/null", O_RDWR);
    if (low < 0)
        sysbail("cannot open /dev/null");
    high = fcntl(low, F_DUPFD, low + 1);
    if (high < 0)
        sysbail("cannot duplicate descriptor");
    CHANsetup(high);

    /* A descriptor inside the table is used as before. */
    cp = CHANcreate(low, CTany, CSwaiting, reader, NULL);
    is_int(low, cp->fd, "channel created for descriptor inside the table");
    is_int(CTany, cp->Type, "channel type set");

    /* A descriptor one past the end must stop innd, not be written there. */
    is_int(42, create_in_child(high),
           "descriptor one past the table end is refused");

    /* CHANshutdown() also closes low, whose channel is still open. */
    CHANshutdown();
    close(high);
    return 0;
}
