/*
**  Connect to a remote site, and get news from it to offer to our local
**  server.  Read list on stdin, or get it via NEWNEWS command.  Writes
**  list of articles still needed to stdout.
*/

#include "portable/system.h"

#include "portable/socket.h"
#include <errno.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/uio.h>

#ifdef HAVE_SYS_TIME_H
#    include <sys/time.h>
#endif
#include <time.h>

/* Needed on AIX 4.1 to get fd_set and friends. */
#ifdef HAVE_SYS_SELECT_H
#    include <sys/select.h>
#endif

#include "inn/history.h"
#include "inn/innconf.h"
#include "inn/libinn.h"
#include "inn/messages.h"
#include "inn/nntp.h"
#include "inn/paths.h"

/* Let the test peer listen on an ephemeral port. */
#ifdef TESTING
#    define REMOTE_PORT innconf->port
#else
#    define REMOTE_PORT NNTP_PORT
#endif

/*
**  All information about a site we are connected to.
*/
typedef struct _SITE {
    char *Name;
    int Rfd;
    int Wfd;
    char Buffer[BUFSIZ];
    char *bp;
    int Count;
} SITE;


/*
**  Global variables.
*/
static struct iovec SITEvec[2];
static char SITEv1[] = "\r\n";
static char READER[] = "MODE READER";
static unsigned long STATgot;
static unsigned long STAToffered;
static unsigned long STATsent;
static unsigned long STATrejected;
static struct history *History;


/*
**  Prototypes.
*/
static void Usage(const char *) __attribute__((__noreturn__));


/*
**  Read a line of input, with timeout.  On failure leave errno set for
**  syswarn and sysdie, or clear it on EOF since there is no system error.
*/
static bool
SITEread(SITE *sp, char *start)
{
    char *p;
    char *end;
    struct timeval t;
    fd_set rmask;
    ssize_t count;
    int i;
    char c;

    for (p = start, end = &start[NNTP_MAXLEN_COMMAND - 1];;) {
        if (sp->Count == 0) {
            /* Fill the buffer. */
        Again:
            FD_ZERO(&rmask);
            FD_SET(sp->Rfd, &rmask);
            t.tv_sec = DEFAULT_TIMEOUT;
            t.tv_usec = 0;
            i = select(sp->Rfd + 1, &rmask, NULL, NULL, &t);
            if (i < 0) {
                if (errno == EINTR)
                    goto Again;
                return false;
            }
            if (i == 0 || !FD_ISSET(sp->Rfd, &rmask)) {
                errno = ETIMEDOUT;
                return false;
            }
            count = read(sp->Rfd, sp->Buffer, sizeof sp->Buffer);
            if (count < 0)
                return false;
            if (count == 0) {
                errno = 0;
                return false;
            }
            sp->Count = count;
            sp->bp = sp->Buffer;
        }

        /* Process next character. */
        sp->Count--;
        c = *sp->bp++;
        if (c == '\n')
            break;
        if (p < end)
            *p++ = c;
    }

    /* If last two characters are \r\n, kill the \r as well as the \n. */
    if (p > start && p < end && p[-1] == '\r')
        p--;
    *p = '\0';
    return true;
}


/*
**  Send a line to the server, adding \r\n.  Don't need to do dot-escape
**  since it's only for sending DATA to local site, and the data we got from
**  the remote site already is escaped.
*/
static bool
SITEwrite(SITE *sp, const char *p, int i)
{
    SITEvec[0].iov_base = (char *) p;
    SITEvec[0].iov_len = i;
    return xwritev(sp->Wfd, SITEvec, 2) >= 0;
}


static SITE *
SITEconnect(char *host)
{
    FILE *From;
    FILE *To;
    SITE *sp;
    int i;

    /* Connect and identify ourselves. */
    if (host)
        i = NNTPconnect(host, REMOTE_PORT, &From, &To, NULL, 0);
    else {
        host = innconf->server;
        if (host == NULL)
            die("no server specified and server not set in inn.conf");
        i = NNTPlocalopen(&From, &To, NULL, 0);
    }
    if (i < 0)
        sysdie("cannot connect to %s", host);

    if (NNTPsendpassword(host, From, To) < 0)
        sysdie("cannot authenticate to %s", host);

    /* Build the structure. */
    sp = xmalloc(sizeof(SITE));
    sp->Name = host;
    sp->Rfd = fileno(From);
    sp->Wfd = fileno(To);
    sp->bp = sp->Buffer;
    sp->Count = 0;
    return sp;
}


/*
**  Send "quit" to a site, and get its reply.
*/
static void
SITEquit(SITE *sp)
{
    char buff[NNTP_MAXLEN_COMMAND];

    SITEwrite(sp, "QUIT", 4);
    SITEread(sp, buff);
}


static bool
HIShaveit(char *mesgid)
{
    return HIScheck(History, mesgid);
}


static void
Usage(const char *p)
{
    warn("%s", p);
    fprintf(stderr, "Usage: nntpget"
                    " [-ov] [-f file] [-n grps] [-t time] [-u file] host\n");
    exit(1);
}


int
main(int ac, char *av[])
{
    char buff[NNTP_MAXLEN_COMMAND];
    char mesgid[NNTP_MAXLEN_MSGID + 10];
    char tbuff[SMBUF];
    char *msgidfile = NULL;
    int msgidfd;
    const char *Groups;
    char *Since;
    char *path;
    int i;
    struct tm *gt;
    time_t server_time = (time_t) -1;
    struct stat Sb;
    SITE *Remote;
    SITE *Local = NULL;
    FILE *F;
    bool Offer;
    bool Error;
    bool Verbose = false;
    bool clean = true;
    bool LocalBusy = false;
    bool localclosed = false;
    char *Update;
    char *p;

    /* First thing, set up our identity. */
    message_program_name = "nntpget";

    /* A peer that drops the connection must not kill us with SIGPIPE before
       we flush the retry IDs and leave the checkpoint alone. */
    xsignal(SIGPIPE, SIG_IGN);

    /* Let a file-size limit surface as a write error rather than a signal, so
       the checkpoint's temporary file reaches the cleanup path below. */
#ifdef SIGXFSZ
    xsignal(SIGXFSZ, SIG_IGN);
#endif

    /* Set defaults. */
    Groups = NULL;
    Since = NULL;
    Offer = false;
    Update = NULL;
    if (!innconf_read(NULL))
        exit(1);

    umask(NEWSUMASK);

    /* Parse JCL. */
    while ((i = getopt(ac, av, "f:n:t:ou:v")) != EOF)
        switch (i) {
        default:
            Usage("bad flag");
            /* NOTREACHED */
        case 'u':
            Update = optarg;
            goto fallthrough;
        case 'f':
        fallthrough:
            if (Since)
                Usage("only one of -f, -t, or -u may be given");
            if (stat(optarg, &Sb) < 0)
                sysdie("cannot stat %s", optarg);
            gt = gmtime(&Sb.st_mtime);
            snprintf(tbuff, sizeof(tbuff), "%04d%02d%02d %02d%02d%02d GMT",
                     gt->tm_year + 1900, gt->tm_mon + 1, gt->tm_mday,
                     gt->tm_hour, gt->tm_min, gt->tm_sec);
            Since = tbuff;
            break;
        case 'n':
            Groups = optarg;
            break;
        case 'o':
            /* Open the history file. */
            path = concatpath(innconf->pathhistory, INN_PATH_HISTORY);
            History = HISopen(path, innconf->hismethod, HIS_RDONLY);
            if (!History)
                sysdie("cannot open history");
            free(path);
            Offer = true;
            break;
        case 't':
            if (Since)
                Usage("only one of -f, -t, or -u may be given");
            Since = optarg;
            break;
        case 'v':
            Verbose = true;
            break;
        }
    ac -= optind;
    av += optind;
    if (ac != 1)
        Usage("no host given");

    /* Set up the scatter/gather vectors used by SITEwrite. */
    SITEvec[1].iov_base = SITEv1;
    SITEvec[1].iov_len = strlen(SITEv1);

    /* Connect to the remote server. */
    if ((Remote = SITEconnect(av[0])) == NULL)
        sysdie("cannot connect to %s", av[0]);
    if (!SITEwrite(Remote, READER, (int) strlen(READER))
        || !SITEread(Remote, buff))
        sysdie("cannot start reading");

    if (Since == NULL) {
        F = stdin;
        if (Groups)
            Usage("-n flag not allowed when reading stdin");
    } else {
        /* Ask the server for a list of what's new. */
        if (Groups == NULL)
            Groups = "*";

        /* With -u, record a timestamp now, before NEWNEWS, as the checkpoint
           for the next invocation (RFC 3977 7.5).  Using the server's own
           clock (DATE) rather than this host's time at the end of the run
           avoids clock skew and loses no article that arrives while this
           transfer runs.  A server that does not implement DATE (500 or 501)
           falls back to this host's clock captured here, before NEWNEWS: this
           avoids advancing the checkpoint by the duration of the transfer, but
           an article can still be missed if this host's clock is ahead of the
           server's (news.pod and nntpget(8) note this).  An operational
           failure fails the run rather than risk a checkpoint that skips
           articles. */
        if (Update) {
            if (!SITEwrite(Remote, "DATE", 4) || !SITEread(Remote, buff))
                sysdie("cannot query the date from %s", Remote->Name);
            i = atoi(buff);
            if (i == NNTP_INFO_DATE) {
                char d[9], h[7];

                p = buff + 3;
                while (*p == ' ')
                    p++;
                /* RFC 3977 7.1 specifies a 14-digit timestamp.  Accept the
                   first token only when it is exactly 14 characters, so a
                   longer digit run is rejected rather than silently truncated
                   to a wrong checkpoint, while any text after the timestamp is
                   ignored; parsedate_nntp then rejects a non-digit or an
                   out-of-range date. */
                if (strcspn(p, " ") == 14) {
                    memcpy(d, p, 8);
                    d[8] = '\0';
                    memcpy(h, p + 8, 6);
                    h[6] = '\0';
                    server_time = parsedate_nntp(d, h, false);
                }
                if (server_time == (time_t) -1)
                    die("malformed DATE response from %s: %s", Remote->Name,
                        buff);
            } else if (i == NNTP_ERR_COMMAND || i == NNTP_ERR_SYNTAX) {
                /* No DATE: fall back to this host's clock captured now,
                   before NEWNEWS, so the next run resumes from about the
                   start of this transfer rather than its end.  An article
                   can still be missed if this host's clock is ahead of the
                   server's. */
                server_time = time(NULL);
                warn(
                    "%s does not support DATE; checkpoint will use local time",
                    Remote->Name);
            } else {
                die("cannot query the date from %s: %s", Remote->Name, buff);
            }
        }

        snprintf(buff, sizeof(buff), "NEWNEWS %s %s", Groups, Since);
        if (!SITEwrite(Remote, buff, (int) strlen(buff))
            || !SITEread(Remote, buff))
            sysdie("cannot start list");
        if (buff[0] != NNTP_CLASS_OK) {
            SITEquit(Remote);
            die("protocol error from %s, got %s", Remote->Name, buff);
        }

        /* Create a temporary file. */
        msgidfile = concatpath(innconf->pathtmp, "nntpgetXXXXXX");
        msgidfd = mkstemp(msgidfile);
        if (msgidfd < 0)
            sysdie("cannot create a temporary file");
        F = fopen(msgidfile, "w+");
        if (F == NULL)
            sysdie("cannot open %s", msgidfile);
        /* Unlink it now; the open handle keeps the file until exit, so no
           error path (including a file-size limit, now that SIGXFSZ is
           ignored) can leave it behind in pathtmp. */
        if (unlink(msgidfile) < 0)
            syswarn("cannot unlink %s", msgidfile);

        /* Read and store the Message-ID list. */
        for (;;) {
            if (!SITEread(Remote, buff)) {
                syswarn("cannot read from %s", Remote->Name);
                fclose(F);
                SITEquit(Remote);
                exit(1);
            }
            if (strcmp(buff, ".") == 0)
                break;
            if (Offer && HIShaveit(buff))
                continue;
            if (fprintf(F, "%s\n", buff) == EOF || ferror(F)) {
                syswarn("cannot write %s", msgidfile);
                fclose(F);
                SITEquit(Remote);
                exit(1);
            }
        }
        if (fflush(F) == EOF) {
            syswarn("cannot flush %s", msgidfile);
            fclose(F);
            SITEquit(Remote);
            exit(1);
        }
        if (fseeko(F, 0, SEEK_SET) < 0)
            sysdie("cannot rewind the Message-ID list");
    }

    if (Offer) {
        /* Connect to the local server. */
        if ((Local = SITEconnect((char *) NULL)) == NULL) {
            syswarn("cannot connect to local server");
            fclose(F);
            exit(1);
        }
    }

    /* Loop through the list of Message-ID's. */
    while (fgets(mesgid, sizeof mesgid, F) != NULL) {
        STATgot++;
        if ((p = strchr(mesgid, '\n')) != NULL)
            *p = '\0';

        if (Offer) {
            /* See if the local server wants it. */
            STAToffered++;
            snprintf(buff, sizeof(buff), "IHAVE %s", mesgid);
            if (!SITEwrite(Local, buff, (int) strlen(buff))
                || !SITEread(Local, buff)) {
                syswarn("cannot offer %s", mesgid);
                printf("%s\n", mesgid);
                clean = false;
                break;
            }
            i = atoi(buff);
            if (i == NNTP_FAIL_IHAVE_REFUSE)
                /* 435: the local server does not want it; move on. */
                continue;
            if (i != NNTP_CONT_IHAVE) {
                /* Anything but 335 (send it) or 435 (unwanted) is a deferral
                   (436) or an operational failure (for example 403, 480 or
                   502).  Stop and keep the checkpoint so these articles are
                   retried later (RFC 3977 6.3.2). */
                warn("%s to %s", buff, mesgid);
                printf("%s\n", mesgid);
                clean = false;
                break;
            }
            /* The local server accepted the offer (335) and now waits for the
               article; it is left in that state if we break off below. */
            LocalBusy = true;
        }

        /* Try to get the article. */
        snprintf(buff, sizeof(buff), "ARTICLE %s", mesgid);
        if (!SITEwrite(Remote, buff, (int) strlen(buff))
            || !SITEread(Remote, buff)) {
            syswarn("cannot get %s", mesgid);
            if (Offer)
                printf("%s\n", mesgid);
            clean = false;
            break;
        }
        if (atoi(buff) != NNTP_OK_ARTICLE) {
            if (atoi(buff) != NNTP_FAIL_MSGID_NOTFOUND) {
                /* Not a missing article but a transient or operational
                   failure (for example 403 or 480): stop and keep the
                   checkpoint rather than skip past the article. */
                warn("%s to %s", buff, mesgid);
                if (Offer)
                    printf("%s\n", mesgid);
                clean = false;
                break;
            }
            if (Offer) {
                /* We told the local server to send it but the remote no
                   longer has it; end the offer with an empty article so the
                   local server releases it, then move on. */
                if (!SITEwrite(Local, ".", 1)) {
                    syswarn("cannot abort the offer of %s", mesgid);
                    clean = false;
                    break;
                }
                if (!SITEread(Local, buff)) {
                    syswarn("no reply after %s", mesgid);
                    clean = false;
                    break;
                }
                i = atoi(buff);
                if (i != NNTP_FAIL_IHAVE_REJECT && i != NNTP_OK_IHAVE) {
                    /* A deferral or an operational failure (for example 436
                       or 403) while aborting: stop and keep the checkpoint
                       rather than treat the offer as settled. */
                    warn("%s to %s", buff, mesgid);
                    clean = false;
                    break;
                }
                LocalBusy = false;
            }
            continue;
        }

        if (Verbose) {
            notice("%s", mesgid);
            if (ferror(stdout)) {
                clean = false;
                break;
            }
        }

        /* Read each line in the article and write it. */
        for (Error = false;;) {
            if (!SITEread(Remote, buff)) {
                syswarn("cannot read %s from %s", mesgid, Remote->Name);
                Error = true;
                break;
            }
            if (Offer) {
                if (!SITEwrite(Local, buff, (int) strlen(buff))) {
                    syswarn("cannot send %s", mesgid);
                    Error = true;
                    break;
                }
            } else if (printf("%s\n", buff) < 0) {
                /* Stop at once on a stdout write error (for example a reader
                   that closed the pipe); with SIGPIPE ignored the loop would
                   otherwise fetch and discard the rest of the list. */
                Error = true;
                break;
            }
            if (strcmp(buff, ".") == 0)
                break;
        }
        if (Error) {
            if (Offer)
                printf("%s\n", mesgid);
            clean = false;
            break;
        }
        STATsent++;
        /* The whole article, terminator included, reached the local server;
           it is no longer waiting on us. */
        LocalBusy = false;

        /* How did the local server respond? */
        if (Offer) {
            if (!SITEread(Local, buff)) {
                syswarn("no reply after %s", mesgid);
                printf("%s\n", mesgid);
                clean = false;
                break;
            }
            i = atoi(buff);
            if (i == NNTP_OK_IHAVE)
                /* 235: accepted. */
                continue;
            if (i == NNTP_FAIL_IHAVE_REJECT) {
                /* 437: permanently rejected.  The article is settled. */
                warn("%s to %s", buff, mesgid);
                STATrejected++;
                continue;
            }
            /* A deferral (436) or any other reply (for example 403 or 480):
               stop and keep the checkpoint. */
            warn("%s to %s", buff, mesgid);
            printf("%s\n", mesgid);
            clean = false;
            break;
        }
    }

    /* If we broke off while offering an article, release the local server now,
       before the leftover-list drain below can block on a slow stdin producer.
       Close the connection rather than send QUIT, which the server would read
       as article data and act on only after its transfer timeout. */
    if (Offer && LocalBusy) {
        close(Local->Wfd);
        if (Local->Rfd != Local->Wfd)
            close(Local->Rfd);
        localclosed = true;
    }

    /* Only -o writes retry IDs.  Flush each one before reading from a
       possibly open-ended stdin, including the ID of the failed offer.
       With SIGPIPE ignored, a failed write must stop the drain explicitly. */
    if (Offer && !clean) {
        while (!ferror(stdout)) {
            if (F == stdin && fflush(stdout) == EOF)
                break;
            if (fgets(mesgid, sizeof mesgid, F) == NULL)
                break;
            if ((p = strchr(mesgid, '\n')) != NULL)
                *p = '\0';
            if (printf("%s\n", mesgid) < 0)
                break;
            STATgot++;
        }
    }
    /* Report output failures before closing the input or talking to either
       server can change errno. */
    if (ferror(stdout) || fflush(stdout) == EOF) {
        syswarn("cannot write to stdout");
        clean = false;
    }
    if (ferror(F))
        clean = false;
    fclose(F);

    /* All done.  The local connection, if any, was already closed above when
       an offer was left unfinished; otherwise end it cleanly. */
    SITEquit(Remote);
    if (Offer && !localclosed)
        SITEquit(Local);

    /* Update the timestamp file, but only after a fully successful transfer
       (see nntpget.pod).  A partial transfer must leave the checkpoint alone
       so that the next invocation retries from where it left off. */
    if (Update && clean) {
        char *tmpupdate;
        int updatefd;
        FILE *U;
        struct stat ust;
        mode_t newmode;

        /* Write the new checkpoint to a temporary file in the same directory
           and rename it into place.  A failed write or a size limit then
           leaves the previous checkpoint and its timestamp intact rather than
           truncating it. */
        xasprintf(&tmpupdate, "%s.XXXXXX", Update);
        updatefd = mkstemp(tmpupdate);
        if (updatefd < 0)
            sysdie("cannot create a temporary file for %s", Update);
        /* Preserve the existing checkpoint's permissions rather than widen
           them to the umask default; use that default only for a file that
           does not exist yet, and fail on any other stat() error rather than
           fall open to a broader mode. */
        if (stat(Update, &ust) == 0)
            newmode = ust.st_mode & 07777;
        else if (errno == ENOENT)
            newmode = (mode_t) (0666 & ~NEWSUMASK);
        else {
            unlink(tmpupdate);
            sysdie("cannot stat %s", Update);
        }
        if (fchmod(updatefd, newmode) < 0)
            syswarn("cannot set the mode of %s", tmpupdate);
        U = fdopen(updatefd, "w");
        if (U == NULL) {
            unlink(tmpupdate);
            sysdie("cannot open the temporary file for %s", Update);
        }
        fprintf(U, "got %lu offered %lu sent %lu rejected %lu\n", STATgot,
                STAToffered, STATsent, STATrejected);
        if (ferror(U) || fclose(U) == EOF) {
            unlink(tmpupdate);
            sysdie("cannot write the checkpoint for %s", Update);
        }
        /* Checkpoint the time captured before NEWNEWS (the server's clock, or
           this host's if the server has no DATE), not the local time of this
           write. */
        if (server_time != (time_t) -1) {
            struct timeval tv[2];

            tv[0].tv_sec = tv[1].tv_sec = server_time;
            tv[0].tv_usec = tv[1].tv_usec = 0;
            if (utimes(tmpupdate, tv) < 0) {
                /* Without the server timestamp the next run would resume from
                   this write's local time and could skip articles that
                   arrived during the transfer; fail and keep the previous
                   checkpoint rather than commit a wrong time. */
                unlink(tmpupdate);
                sysdie("cannot set the timestamp on %s", tmpupdate);
            }
        }
        if (rename(tmpupdate, Update) < 0) {
            unlink(tmpupdate);
            sysdie("cannot rename %s onto %s", tmpupdate, Update);
        }
        free(tmpupdate);
    }

    exit(clean ? 0 : 1);
    /* NOTREACHED */
}
