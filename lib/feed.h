#ifndef INN_FEED_H
#define INN_FEED_H

/* Private readiness interface shared by innd and innfeed. */
#include <sys/time.h>
#ifdef HAVE_SYS_SELECT_H
#    include <sys/select.h>
#endif

#ifdef HAVE_LIBEVENT
int feed_wait(int, fd_set *, fd_set *, fd_set *, struct timeval *);
void feed_forget(int);
#else
#    define feed_wait       select
#    define feed_forget(fd) ((void) 0)
#endif

#ifdef HAVE_FEED_TLS
void feed_tls_server(void);
bool feed_encrypted(int);
bool feed_tls_start(int, const char *);
ssize_t feed_tls_read(int, void *, size_t);
ssize_t feed_tls_write(int, const void *, size_t);
#else
#    define feed_encrypted(fd) false
#endif

#endif
