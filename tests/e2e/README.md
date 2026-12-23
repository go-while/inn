# End-to-end tests of feed TLS

These tests run `innd` and `innfeed` as separate processes and talk to them over
real TCP connections. They complement the TAP suite in `tests/`, which tests
functions and libraries from the inside.

Each test builds a throwaway INN site in a temporary directory: an `inn.conf`
with `pathnews` pointing there, `innd` listening on a free port of 127.0.0.1, a
small `active` file and an empty history database. The test starts `innd -f`,
talks to it, and stops it with `ctlinnd shutdown`. Nothing outside the temporary
directory is touched, and the sites of different tests don't share anything.

The tests are written in Go and use the
[nntp-testkit](https://github.com/go-while/nntp-testkit) library, which only
needs the Go standard library:

- `client`: a strict NNTP client that fails on bare LF line ends, bad
  dot-stuffing, a missing `.` terminator, or stray bytes after a reply.
- `fakeserver`: fake peers and upstream servers for INN's own clients. They can
  defer or reject articles, refuse streaming, drop the connection in the middle
  of a reply, send replies slowly, or behave like specific real-world servers.
- `proc`: starts and stops `innd`, and prints its output when a test fails.

## What is covered

| test | INN programs | what it checks |
|---|---|---|
| `TestFeedTLSPeer` | innd, nnrpd | feedtlsport: a peer that verifies the certificate gets 200 over TLS 1.2 or later, feeds with IHAVE, CHECK and TAKETHIS; nnrpd serves the articles; MODE READER gets 501 there and the feed goes on |
| `TestFeedTLSOldVersionRefused` | innd | feedtlsport refuses a client limited to TLS 1.1 with a protocol version alert and goes on serving; a subtest records whether the system OpenSSL refuses TLS 1.1 on its own |
| `TestFeedTLSPlaintextRefused` | innd | plaintext NNTP on feedtlsport gets no plaintext reply and is closed; TLS on the plain port fails; the plain port keeps serving |
| `TestFeedTLSHandshakeDeadline` | innd, nnrpd | a silent and a dribbling ClientHello are closed at the 30s handshake deadline; a feed and a reader work meanwhile |
| `TestFeedTLSAbortedHandshakes` | innd | 50 abandoned handshakes leave innd's descriptor count as before (Linux) and exactly one "feed TLS failure" syslog line each |
| `TestFeedTLSPlaintextAfterClientHello` | innd, nnrpd | an IHAVE sent in plaintext behind the ClientHello is not executed |
| `TestFeedTLSIncomingRules` | innd, nnrpd | an unlisted host is closed on feedtlsport before any TLS byte; a `require-tls` peer gets 502 on the plain port and is served over TLS |
| `TestFeedTLSKeyChecks` | innd | innd refuses to start with a tlskeyfile of mode 0644, a directory, a missing key, or feedtlsport equal to port; 0640 starts |
| `TestFeedTLSCertificateRenewal` | innd, ctlinnd | a replaced certificate is served after `ctlinnd xexec innd`, not after `ctlinnd reload all` |
| `TestFeedTLSControlResetUnderActiveFeed` | innd, ctlinnd | SIGUSR1 restores the missing control channel while the same TLS peer continues to feed articles |
| `TestFeedTLSPeerCloseGetsCloseNotify` | innd | innd answers the peer's TLS close alert with its own `close_notify` |
| `TestFeedTLSConnectionLimits` | innd, ctlinnd | with `ctlinnd param H 1` and `X 60`, a second TLS connection from a peer is closed or reset within 5s, before the handshake and without a reply; on the plain port the same rejection gets 400 |
| `TestFeedTLSLargeArticle` | innd, nnrpd | a 5 MB article fed with TAKETHIS over TLS is stored intact |
| `TestFeedTLSStalledPeer` | innd, nnrpd | a peer that stops reading replies is closed by peertimeout over TLS as over plaintext (while another peer keeps innd busy; its channel followed with `ctlinnd name`) and innd logs the timeout; others are served meanwhile |
| `TestFeedTLSPeerClosesMidArticle` | innd, nnrpd | a TAKETHIS or IHAVE cut by a close in the body leaves no partial article: both are wanted, absent, and stored when sent again |
| `TestFeedTLSMaxConnections` | innd | a TLS connection over `max-connections` gets 400 over TLS and is closed |
| `TestFeedTLSInnfeedVerified` | innd, innfeed | innfeed with `tls: true` verifies a certificate from tlscafile, sends no SNI for an IP address and delivers |
| `TestFeedTLSInnfeedUntrusted` | innd, innfeed | innfeed refuses a self-signed certificate and delivers the queued articles once the peer presents a trusted certificate. Separate subtests compare the server-side error with `openssl s_client` when available and check the cause in syslog when readable |
| `TestFeedTLSInnfeedName` | innd, innfeed | wrong IP or DNS names and a common name alone are refused with the same server-side error as `openssl s_client`, a wildcard matches, a partial wildcard does not (skipped where the name does not resolve); after a refusal a matching certificate on the same address is accepted |
| `TestFeedTLSInnfeedValidity` | innd, innfeed | expired and not yet valid certificates are refused with the same server-side error as `openssl s_client`; a valid one on the same address is then accepted |
| `TestFeedTLSInnfeedHandshakeStall` | innd, innfeed | a peer that never answers the ClientHello is given up after 30s and retried, without a leaked socket (Linux) |
| `TestFeedTLSInnfeedPeerCloses` | innd, innfeed | peers that close after the handshake or at the first CHECK lose no article |
| `TestFeedTLSInnfeedOldVersion` | innd, innfeed | a peer limited to TLS 1.1 is refused (innfeed offers no older version, as `openssl s_client` with the same minimum) and the same certificate limited to TLS 1.2 is accepted; a subtest records whether the system OpenSSL refuses TLS 1.1 on its own |
| `TestFeedTLSInnfeedToInnd` | innd, innfeed, nnrpd | an article posted on one site reaches another through innfeed `tls: true` and feedtlsport |
| `TestFeedTLSInnfeedPortChange` | innd, innfeed | after a port-number change and SIGHUP, innfeed connects to the new port |
| `TestFeedTLSInnfeedRejectedReload` | innd, innfeed | after SIGHUP with a non-boolean `tls`, innfeed writes to the reopened log and delivers to the original peer |
| `TestFeedTLSInnfeedNamedTLS` | innd, innfeed | a group and a peer named tls are accepted by `innfeed -C` and fed |
| `TestFeedTLSRefusedWithoutBuild` | innd, innfeed | without feed TLS built, innd refuses feedtlsport and innfeed refuses `tls: true`; skipped when it is built |

## Running

You need an installed INN and Go 1.26 or later. The tests must run as the user
INN was configured for (`--with-news-user`), not as root:

```sh
./configure --prefix=$HOME/inn-e2e --with-news-user=$(id -un) --with-news-group=$(id -gn)
make && make install          # as yourself: innbind is not installed setuid, which is fine here
cd tests/e2e
INN_PREFIX=$HOME/inn-e2e go test ./...
```

Without `INN_PREFIX` every test is skipped. `NNTP_TEST_DEADLINE` (default `60s`)
bounds every blocking step of nntp-testkit (dial, read, write) and every run of
an INN program, so a hung server fails the test instead of hanging it; the
`TestFeedTLS` tests give their other waits limits of their own.
`INN_E2E_FEED_TLS=1` or `0` says whether INN was built with feed TLS
(`HAVE_FEED_TLS`); unset, the `TestFeedTLS` tests that need TLS read it from
`include/config.h` of the source tree and fail when there is none (a separate
build directory). With `1` they fail unless `innconfval` knows `feedtlsport` and
`innfeed -C` accepts `tls: true`; with `0` they skip, and
`TestFeedTLSRefusedWithoutBuild` checks the refusals instead.
`TestFeedTLSInnfeedPortChange`, `TestFeedTLSInnfeedRejectedReload` and
`TestFeedTLSInnfeedNamedTLS` need no TLS and run either way.
The syslog subtests of the `TestFeedTLS` tests skip when the
syslog cannot be read (no journal access or `INN_E2E_SYSLOG` file, or no answer
from `journalctl` within 10 seconds); `INN_E2E_REQUIRE_SYSLOG=1` makes them fail
instead. Where the innfeed tests compare a refused handshake with
`openssl s_client` (subtests "as openssl", skipped without the `openssl`
command), the server speaks at most TLS 1.2 and the reference uses innfeed's
minimum (`-min_protocol TLSv1.2`): with TLS 1.3 the Go server sees "bad record
MAC" for both clients. A completed TLS 1.2 handshake of the same reference with
an accepting server is the control. The comparison covers the server-side
handshake error; the reason of the refusal is checked in innfeed's syslog line.

The tests need a Linux or other Unix system where 127.0.0.2 can be used as a
source address (Linux routes the whole 127.0.0.0/8 to the loopback interface).
Elsewhere, such as on BSD or macOS without `ifconfig lo0 alias 127.0.0.2`, the
`TestFeedTLS` tests that need it skip and say why.

## When a test fails

INN programs log their notices to syslog. When a test fails, the harness prints:

- the files in the site's `log` directory;
- what `innd` wrote to stdout and stderr;
- the syslog messages of `innd`, `nnrpd`, `innfeed`, `innxmit`, `ctlinnd` and
  `pullnews` since the site started, read with `journalctl`.

The user running the tests needs read access to the journal for the last one,
e.g. membership in the `systemd-journal` group. Some tests read these messages
too, and are skipped when they are not readable.

On systems without journald, such as Alpine with BusyBox `syslogd` or a
container running `rsyslogd`, set `INN_E2E_SYSLOG` to the file the syslog daemon
writes, for instance `/var/log/messages`; the user running the tests needs read
access to it. The messages are then read from that file instead of the journal.
The file should not be rotated during the run: BusyBox `syslogd` rotates it at
200 KB unless started with `-s 0`.

## Writing a test

```go
func TestSomething(t *testing.T) {
	s := NewSite(t, SiteOptions{})             // innd with DefaultGroups, readers and a peer
	ids := s.Inject(t, "e2e.test", 2)          // two articles fed by IHAVE from 127.0.0.2
	c := s.Reader(t)                           // nnrpd, through innd
	expect(t, c, 211, "GROUP e2e.test")
	expect(t, c, 223, "STAT %s", ids[0])
}
```

`SiteOptions` replaces `readers.conf`, `incoming.conf`, `newsfeeds` or any
other file in `etc` (`@bindir@` and `@etcdir@` in them become pathbin and the
site's etc directory), adds `inn.conf` parameters, and with `TLS` writes a
self-signed certificate for STARTTLS (`Site.CertPool` trusts it). With `FeedTLS` it sets up feedtlsport and the TLS files
for feeds (`Site.FeedTLS`, `Site.TLSPeer`) and skips the test when INN was built without feed
TLS. Other INN programs run with the site's `INNCONF` through `s.Run`
and `s.Ctlinnd`.
