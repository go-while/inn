/* Tests for NNTPsendarticle. */

#define LIBTEST_NEW_FORMAT 1

#include "portable/system.h"

#include <signal.h>

#include "inn/libinn.h"
#include "tap/basic.h"

/* An article with a line starting with a dot and an empty line. */
static const char article[] = "first\n.dot\n\nlast\n";
static const char wire[] = "first\r\n..dot\r\n\r\nlast\r\n.\r\n";

/* An article whose first line needs dot-stuffing. */
static const char dotted[] = ".first\nsecond\n";

/* An article with a line longer than the small stdio buffer used below. */
static const char longer[] = "a\nb\nc\nthis line overflows the buffer\ne\n";


/*
 * Return a stdio stream on a pipe whose read end is closed, so that every
 * write(2) to it fails with EPIPE.  Use the given buffer of the given size, or
 * no buffer if it is NULL.
 */
static FILE *
broken_stream(char *buffer, size_t size)
{
    int fds[2];
    FILE *F;

    if (pipe(fds) < 0)
        sysbail("cannot create pipe");
    close(fds[0]);
    F = fdopen(fds[1], "w");
    if (F == NULL)
        sysbail("cannot open pipe as a stream");
    if (setvbuf(F, buffer, buffer == NULL ? _IONBF : _IOFBF, size) != 0)
        sysbail("cannot set stream buffer");
    return F;
}


/* Send an article to a working pipe and check the output. */
static void
test_success(void)
{
    char text[sizeof(article)];
    char output[256];
    size_t length = 0;
    ssize_t status;
    int fds[2];
    FILE *F;

    memcpy(text, article, sizeof(article));
    if (pipe(fds) < 0)
        sysbail("cannot create pipe");
    F = fdopen(fds[1], "w");
    if (F == NULL)
        sysbail("cannot open pipe as a stream");
    is_int(0, NNTPsendarticle(text, F, true), "send succeeds");
    fclose(F);
    while (length < sizeof(output) - 1) {
        status = read(fds[0], output + length, sizeof(output) - 1 - length);
        if (status <= 0)
            break;
        length += (size_t) status;
    }
    close(fds[0]);
    output[length] = '\0';
    is_string(wire, output, "dot-stuffed output with CRLF and terminator");
    ok(memcmp(text, article, sizeof(article)) == 0,
       "article unchanged after success");
}


int
main(void)
{
    char text[sizeof(longer)];
    char buffer[16];
    FILE *F;

    plan(7);
    xsignal(SIGPIPE, SIG_IGN);

    test_success();

    /* Unbuffered: putc of the dot-stuffing fails on the first line. */
    memcpy(text, dotted, sizeof(dotted));
    F = broken_stream(NULL, 0);
    is_int(-1, NNTPsendarticle(text, F, true), "failed dot write");
    fclose(F);
    ok(memcmp(text, dotted, sizeof(dotted)) == 0,
       "article restored after failed dot write");

    /*
     * Fully buffered: a buffered fprintf fails once stdio writes to the
     * pipe, whichever line that happens on.
     */
    memcpy(text, longer, sizeof(longer));
    F = broken_stream(buffer, sizeof(buffer));
    is_int(-1, NNTPsendarticle(text, F, true), "failed line write");
    fclose(F);
    ok(memcmp(text, longer, sizeof(longer)) == 0,
       "article restored after failed line write");

    return 0;
}
