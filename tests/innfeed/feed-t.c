/* Verify feed readiness and the transition from TCP to implicit TLS. */

#define LIBTEST_NEW_FORMAT 1
#include "portable/system.h"
#include "portable/socket.h"

#include <signal.h>

#include "../../lib/feed.h"
#include "inn/innconf.h"
#include "tap/basic.h"

static void
test_readiness(void)
{
    int fd[2];
    fd_set reads, writes;
    struct timeval timeout = {0, 100000};
    char byte;

    if (pipe(fd) < 0 || write(fd[1], "x", 1) != 1)
        sysbail("cannot prepare pipe");
    FD_ZERO(&reads);
    FD_SET(fd[0], &reads);
    FD_ZERO(&writes);
    FD_SET(fd[1], &writes);
    is_int(2, feed_wait(fd[1] + 1, &reads, &writes, NULL, &timeout),
           "read and write ready together");
    ok(FD_ISSET(fd[0], &reads) && FD_ISSET(fd[1], &writes),
       "both descriptors returned");
    if (read(fd[0], &byte, 1) != 1)
        sysbail("cannot drain pipe");
    FD_ZERO(&writes);
    timeout.tv_usec = 10000;
    is_int(0, feed_wait(fd[1] + 1, &reads, &writes, NULL, &timeout),
           "empty pipe times out after removing write interest");
    feed_forget(fd[0]);
    feed_forget(fd[1]);
    close(fd[0]);
    close(fd[1]);
}

#if defined(HAVE_FEED_TLS) && defined(HAVE_UNIX_DOMAIN_SOCKETS)
/* Drive both halves in the same event loop.  The sender must retain
   the original data until the transport reports a completed write. */
static bool
transfer(int from, int to, const char *message)
{
    size_t sent = 0, received = 0, length = strlen(message);
    char data[4096];
    int n = (from > to ? from : to) + 1;

    while (sent < length || received < length) {
        struct timeval timeout = {1, 0};
        fd_set reads, writes;
        ssize_t count;

        FD_ZERO(&reads);
        FD_ZERO(&writes);
        if (sent < length)
            FD_SET(from, &writes);
        if (received < length)
            FD_SET(to, &reads);
        if (feed_wait(n, &reads, &writes, NULL, &timeout) < 0) {
            if (errno == EINTR)
                continue;
            sysbail("feed_wait failed");
        }
        if (FD_ISSET(to, &reads)) {
            count = feed_tls_read(to, data, sizeof(data));
            if (count <= 0 || (size_t) count > length - received
                || memcmp(data, message + received, count) != 0)
                return false;
            received += count;
        }
        if (FD_ISSET(from, &writes)) {
            count = feed_tls_write(from, message + sent, length - sent);
            if (count < 0 && errno == EAGAIN)
                continue;
            if (count <= 0 || (size_t) count > length - sent)
                return false;
            sent += count;
        }
    }
    return true;
}

static void
test_tls(const char *name, bool valid)
{
    int fd[2];
    char payload[70001];
    bool success;

    if (socketpair(AF_UNIX, SOCK_STREAM, 0, fd) < 0)
        sysbail("socketpair failed");
    if (!feed_tls_start(fd[0], NULL) || !feed_tls_start(fd[1], name))
        bail("cannot set up TLS");
    success = transfer(fd[0], fd[1], "200 ready\r\n");
    ok(success == valid, "greeting for %s", name);
    if (valid) {
        memset(payload, 'A', sizeof(payload) - 1);
        payload[sizeof(payload) - 1] = '\0';
        ok(success && transfer(fd[1], fd[0], payload),
           "client sends multiple TLS records to %s", name);
    }
    feed_forget(fd[0]);
    feed_forget(fd[1]);
    ok(!feed_encrypted(fd[0]) && !feed_encrypted(fd[1]),
       "no session left on either descriptor");
    close(fd[0]);
    close(fd[1]);
}
#endif

int
main(void)
{
    alarm(20);
    plan_lazy();
    test_readiness();
#ifdef HAVE_LIBEVENT
    {
        fd_set reads, writes;
        struct timeval timeout = {3, 0};

        FD_ZERO(&reads);
        FD_ZERO(&writes);
        errno = 0;
        ok(feed_wait(0, &reads, &writes, NULL, &timeout) < 0 && errno == EINTR,
           "the signal check does not expire the innd idle timer");
    }
#endif
#if defined(HAVE_FEED_TLS) && defined(HAVE_UNIX_DOMAIN_SOCKETS)
    {
        static struct innconf config;
        char directory[] = "feed-test-XXXXXX";

        signal(SIGPIPE, SIG_IGN);
        if (mkdtemp(directory) == NULL || chdir(directory) < 0)
            sysbail("cannot create certificate directory");
        if (system("openssl req -x509 -newkey rsa:2048 -nodes -days 1"
                   " -subj /CN=localhost -addext"
                   " subjectAltName=DNS:localhost,IP:127.0.0.1"
                   " -keyout key.pem -out cert.pem >/dev/null 2>&1")
            != 0) {
            skip(
                "cannot generate a test certificate with openssl req -addext");
        } else {
            innconf = &config;
            config.tlscertfile = config.tlscafile = (char *) "cert.pem";
            config.tlskeyfile = (char *) "key.pem";
            feed_tls_server();
            test_tls("localhost", true);
            test_tls("wrong.invalid", false);
            test_tls("127.0.0.1", true);
            test_tls("127.0.0.2", false);
        }
        unlink("key.pem");
        unlink("cert.pem");
        if (chdir("..") < 0 || rmdir(directory) < 0)
            sysbail("cannot remove certificate directory");
    }
#else
    skip("feed TLS or Unix sockets unavailable");
#endif
    test_readiness();
    return 0;
}
