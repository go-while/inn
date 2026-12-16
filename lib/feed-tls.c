/* Translate buffered TLS progress to the existing feed I/O contract. */

#include "portable/system.h"

#ifdef HAVE_FEED_TLS
#    include "feed-internal.h"
#    include "inn/macros.h"
#    include "inn/messages.h"
#    include "inn/xmalloc.h"
#    include <event2/buffer.h>
#    include <event2/bufferevent.h>
#    include <event2/bufferevent_ssl.h>
#    include <openssl/err.h>

struct session {
    struct bufferevent *bev;
    struct event *deadline;
    SSL *ssl;
    size_t pending;
    bool connected;
    bool failed;
};

static struct session *sessions[FD_SETSIZE];

bool
feed_encrypted(int fd)
{
    return fd >= 0 && fd < FD_SETSIZE && sessions[fd] != NULL;
}

static void
failed(struct session *s)
{
    s->failed = true;
    evtimer_del(s->deadline);
    bufferevent_disable(s->bev, EV_READ | EV_WRITE);
}

static void
handshake_timeout(evutil_socket_t fd UNUSED, short flags UNUSED, void *data)
{
    struct session *s = data;

    warn("feed TLS handshake timed out on fd %d", bufferevent_getfd(s->bev));
    failed(s);
}

static void
state_changed(struct bufferevent *bev, short flags, void *data)
{
    struct session *s = data;
    unsigned long error;

    if (flags & BEV_EVENT_CONNECTED) {
        s->connected = true;
        evtimer_del(s->deadline);
    } else if (flags & (BEV_EVENT_ERROR | BEV_EVENT_EOF | BEV_EVENT_TIMEOUT)) {
        error = bufferevent_get_openssl_error(bev);
        while (bufferevent_get_openssl_error(bev) != 0)
            continue;
        ERR_clear_error();
        if (error != 0 || !s->connected)
            warn("feed TLS failure on fd %d: %s", bufferevent_getfd(bev),
                 error ? ERR_error_string(error, NULL) : "connection closed");
        failed(s);
    }
}

/* The channel or endpoint owns the descriptor.  Do not set
   BEV_OPT_CLOSE_ON_FREE, which would close it behind the caller's back. */
void
feed_tls_free(int fd)
{
    struct session *s = sessions[fd];

    if (s == NULL)
        return;
    sessions[fd] = NULL;
    if (s->deadline != NULL)
        event_free(s->deadline);
    if (s->bev != NULL)
        bufferevent_free(s->bev);
    if (s->connected && !s->failed)
        SSL_shutdown(s->ssl);
    SSL_free(s->ssl);
    free(s);
}

bool
feed_tls_start(int fd, const char *peer)
{
    const struct timeval limit = {30, 0};
    struct event_base *base = feed_event_base();
    struct session *s;

    if (fd < 0 || fd >= FD_SETSIZE || feed_encrypted(fd)
        || evutil_make_socket_nonblocking(fd) < 0)
        return false;
    feed_forget(fd);
    s = sessions[fd] = xcalloc(1, sizeof(*s));
    ERR_clear_error();
    s->ssl = feed_tls_session(peer);
    if (s->ssl == NULL)
        goto fail;
    s->bev = bufferevent_openssl_socket_new(
        base, fd, s->ssl,
        peer == NULL ? BUFFEREVENT_SSL_ACCEPTING : BUFFEREVENT_SSL_CONNECTING,
        0);
    if (s->bev == NULL)
        goto fail;
    s->deadline = evtimer_new(base, handshake_timeout, s);
    if (s->deadline == NULL || evtimer_add(s->deadline, &limit) < 0)
        goto fail;
    bufferevent_setcb(s->bev, NULL, NULL, state_changed, s);
    bufferevent_setwatermark(s->bev, EV_READ, 1, 65536);
    if (bufferevent_enable(s->bev, EV_READ | EV_WRITE) < 0)
        goto fail;
    return true;

fail:
    warn("cannot start feed TLS on fd %d: %s", fd, feed_tls_error());
    feed_tls_free(fd);
    return false;
}

short
feed_tls_ready(int fd, short interest)
{
    struct session *s = sessions[fd];
    short flags = 0;

    if (s->failed)
        return interest;
    if (!s->connected)
        return 0;
    if (evbuffer_get_length(bufferevent_get_input(s->bev)) > 0)
        flags |= EV_READ;
    if (evbuffer_get_length(bufferevent_get_output(s->bev)) == 0)
        flags |= EV_WRITE;
    return flags & interest;
}

ssize_t
feed_tls_read(int fd, void *buf, size_t size)
{
    struct session *s = sessions[fd];
    size_t n = bufferevent_read(s->bev, buf, size);

    if (n > 0 || s->failed)
        return n;
    errno = EAGAIN;
    return -1;
}

/* Queue up to one record from the buffers and charge the caller only once
   it has drained.  This keeps write completion, timeouts and retry
   ownership with the original code. */
ssize_t
feed_tls_writev(int fd, const struct iovec *iov, int count)
{
    struct session *s = sessions[fd];
    size_t chunk, size = 0;
    int i;

    for (i = 0; i < count; i++)
        size += iov[i].iov_len;
    if (s->failed || s->pending > size) {
        errno = EPIPE;
        return -1;
    }
    if (s->pending != 0) {
        if (evbuffer_get_length(bufferevent_get_output(s->bev)) == 0) {
            size = s->pending;
            s->pending = 0;
            return size;
        }
    } else if (s->connected) {
        for (i = 0; i < count && s->pending < 16384; i++) {
            chunk = iov[i].iov_len;
            if (chunk > 16384 - s->pending)
                chunk = 16384 - s->pending;
            if (bufferevent_write(s->bev, iov[i].iov_base, chunk) < 0) {
                failed(s);
                errno = EPIPE;
                return -1;
            }
            s->pending += chunk;
        }
    }
    errno = EAGAIN;
    return -1;
}
#endif
