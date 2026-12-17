/*
**  Connect to a remote site, and get news from it to offer to our local
**  server.  Read list on stdin, or get it via NEWNEWS command.  Writes
**  list of articles still needed to stdout.
*/

#include "portable/system.h"

#include "portable/socket.h"
#include <errno.h>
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
**  Read a line of input, with timeout.
*/
static bool
SITEread(SITE *sp, char *start)
{
    char *p;
    char *end;
    struct timeval t;
    fd_set rmask;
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
            if (i == 0 || !FD_ISSET(sp->Rfd, &rmask)
                || (sp->Count = read(sp->Rfd, sp->Buffer, sizeof sp->Buffer))
                       < 0)
                return false;
            if (sp->Count == 0)
                return false;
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
        i = NNTPconnect(host, NNTP_PORT, &From, &To, NULL, 0);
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
    char *Update;
    char *p;

    /* First thing, set up our identity. */
    message_program_name = "nntpget";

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

        /* With -u, record the server's own clock now, before NEWNEWS, as the
           checkpoint for the next invocation (RFC 3977 7.5).  Using the server
           time rather than this host's time at the end of the run avoids clock
           skew and loses no article that arrives while this transfer runs.  A
           server without DATE leaves server_time unset, and the checkpoint
           falls back to the local write time below. */
        if (Update) {
            if (!SITEwrite(Remote, "DATE", 4) || !SITEread(Remote, buff))
                sysdie("cannot query the date from %s", Remote->Name);
            if (atoi(buff) == NNTP_INFO_DATE) {
                char d[9], h[7];

                p = buff + 3;
                while (*p == ' ')
                    p++;
                if (strlen(p) >= 14) {
                    memcpy(d, p, 8);
                    d[8] = '\0';
                    memcpy(h, p + 8, 6);
                    h[6] = '\0';
                    server_time = parsedate_nntp(d, h, false);
                }
            }
            if (server_time == (time_t) -1)
                warn("cannot read server date; checkpoint will use local time");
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
                clean = false;
                break;
            }
            i = atoi(buff);
            if (i == NNTP_FAIL_IHAVE_DEFER) {
                /* The local server is deferring; stop and keep the
                   checkpoint so these articles are retried later. */
                syswarn("deferred by %s: %s", Local->Name, mesgid);
                printf("%s\n", mesgid);
                clean = false;
                break;
            }
            if (i != NNTP_CONT_IHAVE)
                continue;
        }

        /* Try to get the article. */
        snprintf(buff, sizeof(buff), "ARTICLE %s", mesgid);
        if (!SITEwrite(Remote, buff, (int) strlen(buff))
            || !SITEread(Remote, buff)) {
            syswarn("cannot get %s", mesgid);
            printf("%s\n", mesgid);
            clean = false;
            break;
        }
        if (atoi(buff) != NNTP_OK_ARTICLE) {
            if (atoi(buff) != NNTP_FAIL_MSGID_NOTFOUND) {
                /* Not a missing article but a transient or operational
                   failure (for example 403 or 480): stop and keep the
                   checkpoint rather than skip past the article. */
                syswarn("%s to %s", buff, mesgid);
                printf("%s\n", mesgid);
                clean = false;
                break;
            }
            if (Offer) {
                SITEwrite(Local, ".", 1);
                if (!SITEread(Local, buff)) {
                    syswarn("no reply after %s", mesgid);
                    clean = false;
                    break;
                }
            }
            continue;
        }

        if (Verbose)
            notice("%s", mesgid);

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
            } else
                printf("%s\n", buff);
            if (strcmp(buff, ".") == 0)
                break;
        }
        if (Error) {
            printf("%s\n", mesgid);
            clean = false;
            break;
        }
        STATsent++;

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
                continue;
            if (i == NNTP_FAIL_IHAVE_DEFER) {
                printf("%s\n", mesgid);
                clean = false;
                break;
            }
            syswarn("%s to %s", buff, mesgid);
            STATrejected++;
        }
    }

    /* Write rest of the list, close the input. */
    if (!feof(F))
        while (fgets(mesgid, sizeof mesgid, F) != NULL) {
            if ((p = strchr(mesgid, '\n')) != NULL)
                *p = '\0';
            printf("%s\n", mesgid);
            STATgot++;
        }
    if (ferror(F))
        clean = false;
    fclose(F);

    /* Remove our temp file. */
    if (msgidfile && unlink(msgidfile) < 0)
        syswarn("cannot remove %s", msgidfile);

    /* All done. */
    SITEquit(Remote);
    if (Offer)
        SITEquit(Local);

    /* A write error on stdout (for example a full disk) loses article data
       without any other sign, so treat it as a failed transfer. */
    if (fflush(stdout) == EOF || ferror(stdout))
        clean = false;

    /* Update the timestamp file, but only after a fully successful transfer
       (see nntpget.pod).  A partial transfer must leave the checkpoint alone
       so that the next invocation retries from where it left off. */
    if (Update && clean) {
        if ((F = fopen(Update, "w")) == NULL)
            sysdie("cannot update %s", Update);
        fprintf(F, "got %lu offered %lu sent %lu rejected %lu\n", STATgot,
                STAToffered, STATsent, STATrejected);
        if (ferror(F) || fclose(F) == EOF)
            sysdie("cannot update %s", Update);
        /* Checkpoint the server time captured before NEWNEWS, not the local
           time of this write. */
        if (server_time != (time_t) -1) {
            struct timeval tv[2];

            tv[0].tv_sec = tv[1].tv_sec = server_time;
            tv[0].tv_usec = tv[1].tv_usec = 0;
            if (utimes(Update, tv) < 0)
                syswarn("cannot set the timestamp on %s", Update);
        }
    }

    exit(clean ? 0 : 1);
    /* NOTREACHED */
}
