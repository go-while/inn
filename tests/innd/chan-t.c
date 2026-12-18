/* Test suite for general channel handling. */

#define LIBTEST_NEW_FORMAT 1

#include "portable/system.h"

#include <fcntl.h>
#ifdef HAVE_SYS_TIME_H
#    include <sys/time.h>
#endif
#include <time.h>

#include "inn/buffer.h"
#include "inn/innconf.h"
#include "inn/libinn.h"
#include "tap/basic.h"

#include "../../innd/innd.h"

/* Prototypes. */
static void reader(CHANNEL *cp UNUSED);
static void writedone(CHANNEL *cp UNUSED);
static void wakeup(CHANNEL *cp UNUSED);
static void test_close_nntp(void);

static struct buffer original_input;

void *chan_test_realloc(void *, size_t, const char *, int);

/* Keep the old input allocation live until the test has checked which
   pointers moved.  All other channel allocations use the normal allocator. */
void *
chan_test_realloc(void *p, size_t size, const char *file, int line)
{
    char *replacement;

    if (original_input.data == NULL || p != original_input.data)
        return x_realloc(p, size, file, line);
    replacement = xmalloc(size);
    memcpy(replacement, p, original_input.used);
    return replacement;
}

/* Initialize things enough to be able to call channel functions.  This only
   has to be called once. */
static void
initialize(void)
{
    if (access("../data/etc/inn.conf", F_OK) < 0)
        if (access("data/etc/inn.conf", F_OK) == 0)
            if (chdir("innd") != 0)
                sysdie("cannot cd to innd");
    if (!innconf_read("../data/etc/inn.conf"))
        exit(1);
    Log = fopen("/dev/null", "w");
    if (Log == NULL)
        sysdie("cannot open /dev/null");
    CHANsetup(32);
    gettimeofday(&Now, NULL);
}

/* This just gets things started.  Then we call CHANreadloop, which should
   dispatch control to writedone, where we create a new channel to read what
   we just wrote and go to sleep.  The reader function verifies the data was
   written out correctly and then wakes up the first channel to test the sleep
   and wakeup functionality. */
int
main(void)
{
    int fd;
    CHANNEL *cp;

    plan(36);
    initialize();
    message_handlers_notice(0);

    /* If we lose on waking up a sleeping channel, this will finish off
       matters before we wake up anyway. */
    alarm(5);

    fd = open("output", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        sysdie("cannot create output");
    if (!isvalidfd(fd))
        sysdie("file descriptor %d too high (see rlimitnofile in inn.conf)",
               fd);
    cp = CHANcreate(fd, CTany, CSwriting, reader, writedone);
    is_int(fd, cp->fd, "channel descriptor");
    is_int(CTany, cp->Type, "channel type");
    is_int(CSwriting, cp->State, "initial writer state");
    ok(!CHANsleeping(cp), "writer starts awake");
    WCHANset(cp, "some output", strlen("some output"));
    WCHANadd(cp);
    CHANreadloop();

    /* NOTREACHED */
    /* CHANreadloop should never return. */
    die("fell through main");
    return 1;
}

static void
writedone(CHANNEL *cp)
{
    CHANNEL *newcp;
    int fd;
    time_t now;

    ok(true, "writer callback ran");
    is_int(0, cp->Out.left, "writer drained the output buffer");
    close(cp->fd);
    cp->fd = -1;
    fd = open("output", O_RDONLY | O_EXCL);
    if (fd < 0)
        sysdie("cannot open output");
    if (!isvalidfd(fd))
        sysdie("file descriptor %d too high (see rlimitnofile in inn.conf)",
               fd);
    newcp = CHANcreate(fd, CTany, CSgetbody, reader, NULL);
    RCHANadd(newcp);
    ok(!CHANsleeping(newcp), "new channel starts awake");
    now = time(NULL);
    SCHANadd(cp, now + 60, &Now, wakeup, xstrdup("some random text"));
    ok(CHANsleeping(cp), "original channel remains asleep");
}

static void
reader(CHANNEL *cp)
{
    static char external_header[] = "generated";

    ok(true, "input is ready to read");
    is_int(strlen("some output"), CHANreadtext(cp),
           "read the complete message");
    is_int(strlen("some output"), cp->In.used, "record the input length");
    /* FIXME: As long as the In buffer does not use the normal meanings of
       .used and .left, we cannot use buffer_append.
       buffer_append(&cp->In, "", 1); */
    memcpy(cp->In.data + cp->In.used, "", 1);
    cp->In.used++;
    cp->In.left--;
    is_string("some output", cp->In.data, "preserve the input text");

    /* Force the input buffer to grow while parsed header pointers refer into
       it.  Their offsets must survive, while generated data stays external. */
    cp->State = CSgetheader;
    cp->Data.BytesHeader = cp->In.data + 2;
    cp->Data.HdrContent[HDR__SUBJECT].Value = cp->In.data + 5;
    cp->Data.HdrContent[HDR__KEYWORDS].Value = external_header;
    memset(cp->In.data + cp->In.used, 0, cp->In.size - cp->In.used);
    cp->In.used = cp->In.size;
    original_input = cp->In;
    cp->Data.HdrContent[HDR__ORGANIZATION].Value =
        original_input.data + original_input.used;
    is_int(0, CHANreadtext(cp), "no further data available");
    ok(cp->In.size > original_input.size && cp->In.data != original_input.data,
       "move the input buffer when growing it");
    ok(cp->Data.BytesHeader == cp->In.data + 2, "relocate the Bytes header");
    ok(cp->Data.HdrContent[HDR__SUBJECT].Value == cp->In.data + 5,
       "relocate the Subject header");
    ok(cp->Data.HdrContent[HDR__KEYWORDS].Value == external_header,
       "leave an external header alone");
    ok(cp->Data.HdrContent[HDR__ORGANIZATION].Value
           == original_input.data + original_input.used,
       "leave a pointer just beyond the input alone");
    cp->Data.HdrContent[HDR__ORGANIZATION].Value = NULL;
    free(original_input.data);
    original_input.data = NULL;
    SCHANwakeup(&Now);
}

/* Exercise NCproc through its normal reader.  Four consumed bytes precede
   the retained data, and one more byte arrives before compaction. */
static void
test_compaction(void)
{
    static char generated[] = "generated";
    CHANNEL *cp;
    char *end;
    int fds[2];

    if (pipe(fds) < 0)
        sysdie("cannot create pipe");
    cp = NCcreate(fds[0], false, true);
    cp->State = CSgetbody;
    memcpy(cp->In.data, "skipbody", 8);
    cp->In.used = 8;
    cp->Start = 4;
    cp->Next = cp->In.used;
    cp->Data.CurHeader = cp->Data.Body = cp->Start;
    cp->Data.HdrContent[HDR__SUBJECT].Value = cp->In.data + cp->Start;
    cp->Data.HdrContent[HDR__KEYWORDS].Value = generated;
    end = cp->In.data + cp->In.used + 1;
    cp->Data.BytesHeader = end;
    cp->Data.HdrContent[HDR__ORGANIZATION].Value = end;
    innconf->datamovethreshold = 1;

    if (write(fds[1], "!", 1) != 1)
        sysdie("cannot write to pipe");
    cp->Reader(cp);
    ok(cp->Start == 0 && cp->Next == 5 && cp->In.used == 5,
       "adjust offsets after moving the body");
    ok(memcmp(cp->In.data, "body!", 5) == 0, "preserve the remaining body");
    ok(cp->Data.CurHeader == 0 && cp->Data.Body == 0,
       "reset header and body positions");
    ok(cp->Data.HdrContent[HDR__SUBJECT].Value == cp->In.data,
       "move Subject with the input");
    ok(cp->Data.HdrContent[HDR__KEYWORDS].Value == generated,
       "preserve a generated header");
    ok(cp->Data.BytesHeader == end, "preserve the Bytes pointer at the end");
    ok(cp->Data.HdrContent[HDR__ORGANIZATION].Value == end,
       "preserve an end pointer in the header table");

    close(fds[1]);
    cp->Reader(cp);
}

static void
send_input(CHANNEL *cp, int fd, const char *input)
{
    if (xwrite(fd, input, strlen(input)) < 0)
        sysdie("cannot send channel input");
    cp->Reader(cp);
}

/* The stored size belongs only to the batch currently being received. */
static void
test_xbatch_size(void)
{
    CHANNEL *cp;
    int sockets[2];
    char *incoming = innconf->pathincoming;
    char no_spool[] = "/dev/null";

    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) < 0)
        sysdie("cannot create socket pair");
    cp = NCcreate(sockets[0], false, true);
    send_input(cp, sockets[1], "XBATCH 4\r\n");
    ok(cp->State == CSgetcmd && cp->XBatchSize == 0,
       "reject XBATCH when disabled");
    cp->Xbatch = true;
    send_input(cp, sockets[1], "XBATCH -1\r\n");
    ok(cp->State == CSgetcmd && cp->XBatchSize == 0,
       "reject a negative batch size");
    send_input(cp, sockets[1], "XBATCH 4\r\n");
    ok(cp->State == CSgetxbatch && cp->XBatchSize == 4,
       "accept a four-byte batch");
    /* Complete the transfer without creating a spool file. */
    innconf->pathincoming = no_spool;
    send_input(cp, sockets[1], "test");
    innconf->pathincoming = incoming;
    ok(cp->State == CSgetcmd && cp->XBatchSize == 0,
       "reset the batch after a spool error");
    send_input(cp, sockets[1], "XBATCH 2\r\n");
    ok(cp->State == CSgetxbatch && cp->XBatchSize == 2,
       "accept another batch after the error");
    CHANclose(cp, "xbatch");
    close(sockets[1]);
}

__attribute__((__noreturn__)) static void
wakeup(CHANNEL *cp)
{
    ok(true, "the wakeup callback ran");
    is_string("some random text", cp->Argument,
              "preserve the wakeup argument");
    CHANclose(cp, CHANname(cp));
    is_int(CTfree, cp->Type, "release the channel");
    test_compaction();
    test_xbatch_size();
    test_close_nntp();
    CHANshutdown();
    unlink("output");
    exit(0);
}

/* ARTstore fills the header buffer of an NNTP channel when a feed uses the
   H item of the W flag.  Closing the channel must free it, as CHANcreate
   overwrites the channel when its slot is reused. */
static void
test_close_nntp(void)
{
    CHANNEL *cp;
    int fd;

    fd = open("/dev/null", O_RDONLY);
    if (fd < 0)
        sysdie("cannot open /dev/null");
    if (!isvalidfd(fd))
        sysdie("file descriptor %d too high (see rlimitnofile in inn.conf)",
               fd);
    cp = CHANcreate(fd, CTnntp, CSgetcmd, reader, NULL);
    buffer_set(&cp->Data.Headers, "Path: test\n", strlen("Path: test\n"));
    ok(cp->Data.Headers.data != NULL, "allocate the header buffer");
    CHANclose(cp, "test nntp");
    ok(cp->Data.Headers.data == NULL, "release the header buffer");
    ok(cp->Data.Headers.size == 0 && cp->Data.Headers.used == 0
           && cp->Data.Headers.left == 0,
       "clear the header buffer counters");
}
