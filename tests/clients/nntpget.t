#! /usr/bin/env perl
#
# Test suite for nntpget (backends/nntpget): the -u checkpoint advances only
# after a fully successful transfer and is preserved across a failed one, so
# the next NEWNEWS resumes from the right point.
#
# nntpget always connects to the remote server on the NNTP port, so the fake
# server is bound to 127.0.0.1:119 and the test is skipped where that port
# cannot be bound (for example an unprivileged make check).  A scripted peer
# on the IPv4 loopback address answers DATE, NEWNEWS and ARTICLE and records
# the time argument of each NEWNEWS.  Three runs share the same checkpoint
# file: a clean run, a run whose second article fails with 403, and a run that
# only reveals the NEWNEWS time in use.  Three further runs each use their own
# checkpoint: a server with no DATE (500), whose checkpoint must come from the
# time read before NEWNEWS rather than the end of a slow transfer; a server
# whose DATE reply carries an over-long timestamp, which must be rejected
# rather than silently truncated to its first 14 digits; and a server whose
# DATE reply has text after a valid timestamp, which must be accepted.

use strict;
use warnings;

use File::Temp qw(tempdir);
use IO::Socket::INET ();
use POSIX qw(strftime);

$| = 1;

# Locate the built nntpget binary.
my $nntpget;
for my $dir ('..', '../..', '.') {
    if (-x "$dir/backends/nntpget") {
        $nntpget = "$dir/backends/nntpget";
        last;
    }
}
if (!defined $nntpget) {
    print "1..0 # skip cannot find backends/nntpget\n";
    exit 0;
}

# nntpget connects to the remote server on the NNTP port with no way to
# override it, so the fake server must own 127.0.0.1:119.
my $sock = IO::Socket::INET->new(
    LocalAddr => '127.0.0.1',
    LocalPort => 119,
    Listen    => 5,
    Proto     => 'tcp',
    ReuseAddr => 1,
);
if (!$sock) {
    print "1..0 # skip cannot bind 127.0.0.1:119"
      . " (need privilege for the NNTP port)\n";
    exit 0;
}

my $tmp = tempdir(CLEANUP => 1);

# A minimal inn.conf.  innconf_validate requires domain, mta, hismethod and
# pathnews; with enableoverview false no ovmethod is needed.  nntpget needs a
# writable pathtmp for its Message-ID list and (without -o) opens no history.
open(my $conf, '>', "$tmp/inn.conf")
  or die "cannot write $tmp/inn.conf: $!\n";
print {$conf} <<"EOF";
domain:          nntpget.test
mta:             "/usr/sbin/sendmail -oi -oem %s"
hismethod:       hisv6
enableoverview:  false
server:          127.0.0.1
pathnews:        $tmp
pathtmp:         $tmp
EOF
close($conf) or die "cannot write $tmp/inn.conf: $!\n";
$ENV{INNCONF} = "$tmp/inn.conf";

# Distinct epochs, all formatted from the epoch so the test never hard-codes a
# date string.  T1 is the server's clock on the clean run and becomes the
# checkpoint; T2 is the clock on the failing run and must never be stored.
my $m0 = 1_600_000_000;    # initial checkpoint time, before the first run
my $t1 = 1_767_225_600;    # 2026-01-01 00:00:00 UTC
my $t2 = 1_770_000_000;    # later; offered but not kept
my $date_cmd = sub { my ($t) = @_; strftime('%Y%m%d%H%M%S', gmtime($t)) };
my $since = sub { my ($t) = @_; strftime('%Y%m%d %H%M%S GMT', gmtime($t)) };

my @ids = ('<art1@nntpget.test>', '<art2@nntpget.test>');

sub getcmd {
    my ($c) = @_;
    my $line = <$c>;
    return unless defined $line;
    $line =~ s/\r?\n\z//;
    return $line;
}

sub append {
    my ($file, $text) = @_;
    open(my $fh, '>>', $file) or die "cannot append to $file: $!\n";
    print {$fh} $text;
    close($fh) or die "cannot append to $file: $!\n";
    return;
}

sub send_article {
    my ($c, $id) = @_;
    print $c "220 0 $id article\r\n";
    print $c "Path: test.invalid!not-for-mail\r\n";
    print $c "From: Tester <tester\@nntpget.test>\r\n";
    print $c "Newsgroups: fu.test\r\n";
    print $c "Subject: nntpget test\r\n";
    print $c "Message-ID: $id\r\n";
    print $c "\r\n";
    print $c "Body of $id.\r\n";
    print $c ".\r\n";
    return;
}

# Handle one connection.  $conn is the 1-based connection (run) number.
sub serve_one {
    my ($c, $conn) = @_;
    print $c "200 nntpget test server ready\r\n";
    while (defined(my $line = getcmd($c))) {
        if ($line =~ /^mode\s+reader$/i) {
            print $c "200 reader mode\r\n";
        } elsif ($line =~ /^date$/i) {
            if ($conn == 4) {
                # Run 4: the server does not implement DATE.
                print $c "500 command not recognized\r\n";
            } elsif ($conn == 5) {
                # Run 5: a timestamp token longer than the 14 digits RFC 3977
                # allows, whose first 14 digits are a valid date.
                print $c '111 ' . $date_cmd->($t1) . "99\r\n";
            } elsif ($conn == 6) {
                # Run 6: a valid 14-digit timestamp followed by text, which
                # the client must accept, using only the timestamp.
                print $c '111 ' . $date_cmd->($t1) . " GMT\r\n";
            } else {
                my $t = $conn == 2 ? $t2 : $t1;
                print $c '111 ' . $date_cmd->($t) . "\r\n";
            }
        } elsif ($line =~ /^newnews\s+\S+\s+(.+)$/i) {
            append("$tmp/newnews", "$1\n");
            # Run 4 stalls here so that the clock nntpget read before sending
            # NEWNEWS is well before the end of the transfer; a checkpoint
            # taken at write time would differ by this delay.
            sleep(5) if $conn == 4;
            print $c "230 list of new articles follows\r\n";
            # The third run only needs to reveal the NEWNEWS time in use.
            if ($conn != 3) {
                print $c "$_\r\n" for @ids;
            }
            print $c ".\r\n";
        } elsif ($line =~ /^article\s+(\S+)$/i) {
            my $id = $1;
            if ($conn == 2 && $id eq $ids[1]) {
                print $c "403 archive server unavailable\r\n";
            } else {
                send_article($c, $id);
            }
        } elsif ($line =~ /^quit$/i) {
            print $c "205 closing connection\r\n";
            return;
        } else {
            print $c "500 unknown command\r\n";
        }
    }
    return;
}

my @children;
my $pid = fork;
die "cannot fork: $!\n" unless defined $pid;
if ($pid == 0) {
    $SIG{PIPE} = 'IGNORE';
    my $conn = 0;
    while (my $c = $sock->accept) {
        $c->autoflush(1);
        $conn++;
        serve_one($c, $conn);
        close($c);
    }
    POSIX::_exit(0);
}
close($sock);
push(@children, $pid);

END {
    local $?;
    kill('TERM', @children) if @children;
    waitpid($_, 0) for @children;
}

# Run nntpget once against the checkpoint file, killing it after 60 seconds.
# Returns (exit status or 'timeout', stdout).
sub run_nntpget {
    my ($checkpoint, $tag) = @_;
    my $out = "$tmp/stdout.$tag";
    my $kid = fork;
    die "cannot fork: $!\n" unless defined $kid;
    if ($kid == 0) {
        open(STDOUT, '>', $out) or POSIX::_exit(126);
        open(STDERR, '>', "$tmp/stderr.$tag") or POSIX::_exit(126);
        exec($nntpget, '-u', $checkpoint, '127.0.0.1')
          or POSIX::_exit(127);
    }
    my $status;
    for (1 .. 600) {
        last
          if waitpid($kid, POSIX::WNOHANG()) == $kid
          and defined($status = $?);
        ## no critic (ProhibitSleepViaSelect)
        select(undef, undef, undef, 0.1);
        ## use critic
    }
    if (!defined $status) {
        kill('KILL', $kid);
        waitpid($kid, 0);
        return ('timeout', '');
    }
    return (($status & 127) ? 'signal ' . ($status & 127) : $status >> 8,
        slurp($out));
}

sub slurp {
    my ($file) = @_;
    open(my $fh, '<', $file) or return '';
    local $/;
    my $content = <$fh>;
    close($fh);
    return $content;
}

sub has_bare_id {
    my ($text, $id) = @_;
    return scalar grep { $_ eq $id } split(/\n/, $text);
}

my $n = 0;
sub check {
    my ($ok, $name, $diag) = @_;
    $n++;
    print(($ok ? 'ok' : 'not ok') . " $n - $name\n");
    if (!$ok && defined $diag) {
        print "# $_\n" for grep { /\S/ } split(/\n/, $diag);
    }
    return;
}

my $checkpoint = "$tmp/checkpoint";
append($checkpoint, "start\n");
utime($m0, $m0, $checkpoint) or die "cannot set checkpoint time: $!\n";

print "1..16\n";

# Run 1: a clean transfer.
my ($st1, $out1) = run_nntpget($checkpoint, 1);
my $err1 = slurp("$tmp/stderr.1");
check($st1 eq '0', 'clean run exits 0', "status $st1\nstderr: $err1");
my $mtime1 = (stat $checkpoint)[9];
check(defined($mtime1) && $mtime1 == $t1,
    'clean run advances the checkpoint to the server time',
    "mtime " . (defined($mtime1) ? $mtime1 : 'undef') . ", want $t1");
check(index($out1, "Body of $ids[0].") >= 0
      && index($out1, "Body of $ids[1].") >= 0,
    'clean run writes both article bodies to stdout', $out1);
check(!has_bare_id($out1, $ids[0]) && !has_bare_id($out1, $ids[1]),
    'clean run writes no bare Message-ID among the article data', $out1);

# Run 2: the second article fails with 403.
my ($st2, $out2) = run_nntpget($checkpoint, 2);
my $err2 = slurp("$tmp/stderr.2");
check($st2 eq '1', 'failed run exits 1', "status $st2\nstderr: $err2");
my $mtime2 = (stat $checkpoint)[9];
check(defined($mtime2) && $mtime2 == $t1,
    'failed run leaves the checkpoint unchanged',
    "mtime " . (defined($mtime2) ? $mtime2 : 'undef') . ", want $t1");
check(index($out2, "Body of $ids[0].") >= 0
      && !has_bare_id($out2, $ids[1]),
    'failed run writes no bare retry Message-ID to stdout', $out2);

# Run 3: reveal the NEWNEWS time now in use.
run_nntpget($checkpoint, 3);
my @newnews = split(/\n/, slurp("$tmp/newnews"));
check(@newnews >= 3
      && $newnews[1] eq $since->($t1)
      && $newnews[2] eq $since->($t1),
    'NEWNEWS resumes from the stored server time after success and failure',
    join("\n", 'NEWNEWS since:', @newnews, 'want ' . $since->($t1)));

# Run 4: the server does not implement DATE.  nntpget must fall back to this
# host's clock read before NEWNEWS, so with a deliberately slow transfer the
# checkpoint is stamped near the start, not at the end of the write.
my $checkpoint4 = "$tmp/checkpoint4";
append($checkpoint4, "start\n");
utime($m0, $m0, $checkpoint4) or die "cannot set checkpoint time: $!\n";
my $start4 = time;
my ($st4, undef) = run_nntpget($checkpoint4, 4);
my $end4 = time;
my $err4 = slurp("$tmp/stderr.4");
check($st4 eq '0', 'no-DATE run exits 0', "status $st4\nstderr: $err4");
check(index($err4, 'does not support DATE') >= 0,
    'no-DATE run warns that the checkpoint uses local time', $err4);
my $mtime4 = (stat $checkpoint4)[9];
check(defined($mtime4) && $mtime4 >= $start4 - 1 && $mtime4 <= $end4 - 3,
    'no-DATE run checkpoints the time read before NEWNEWS, not the write time',
    "mtime " . (defined($mtime4) ? $mtime4 : 'undef')
      . ", start $start4, end $end4");

# Run 5: the server's DATE reply carries a timestamp longer than 14 digits.
# nntpget must reject it rather than keep the first 14 digits, so the run fails
# and the checkpoint is left untouched.
my $checkpoint5 = "$tmp/checkpoint5";
append($checkpoint5, "start\n");
utime($m0, $m0, $checkpoint5) or die "cannot set checkpoint time: $!\n";
my ($st5, undef) = run_nntpget($checkpoint5, 5);
my $err5 = slurp("$tmp/stderr.5");
check($st5 eq '1', 'over-long DATE run exits 1', "status $st5\nstderr: $err5");
check(index($err5, 'malformed DATE') >= 0,
    'over-long DATE run reports a malformed DATE response', $err5);
my $mtime5 = (stat $checkpoint5)[9];
check(defined($mtime5) && $mtime5 == $m0,
    'over-long DATE run leaves the checkpoint unchanged',
    "mtime " . (defined($mtime5) ? $mtime5 : 'undef') . ", want $m0");

# Run 6: the DATE reply is a valid 14-digit timestamp followed by text.
# nntpget must use the timestamp and ignore the trailing text, so the run
# succeeds and the checkpoint advances to that server time.
my $checkpoint6 = "$tmp/checkpoint6";
append($checkpoint6, "start\n");
utime($m0, $m0, $checkpoint6) or die "cannot set checkpoint time: $!\n";
my ($st6, undef) = run_nntpget($checkpoint6, 6);
my $err6 = slurp("$tmp/stderr.6");
check($st6 eq '0', 'trailing-text run exits 0', "status $st6\nstderr: $err6");
my $mtime6 = (stat $checkpoint6)[9];
check(defined($mtime6) && $mtime6 == $t1,
    'trailing-text DATE run checkpoints the parsed server time',
    "mtime " . (defined($mtime6) ? $mtime6 : 'undef') . ", want $t1");
