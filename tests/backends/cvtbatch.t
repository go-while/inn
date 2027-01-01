#! /bin/sh
# Test that cvtbatch accepts a repeated -w flag without aborting.

. "${C_TAP_SOURCE:-.}/tap/libtap.sh"
plan 2

root=${C_TAP_BUILD:-.}/..
cvtbatch="$root/backends/cvtbatch"
sm="$root/frontends/sm"
test -x "$cvtbatch" || bail "cannot find cvtbatch"
test -x "$sm" || bail "cannot find sm"
work=$(mktemp -d "${TMPDIR:-/tmp}/cvtbatch.XXXXXXXX") || bail "mktemp failed"
trap 'rm -rf "$work"; finish' 0

mkdir "$work/etc" "$work/db" "$work/spool" || bail "mkdir failed"

INNCONF="$work/etc/inn.conf"
export INNCONF
cat >"$INNCONF" <<EOF || bail "cannot write inn.conf"
domain: news.example.com
mta: "/usr/sbin/sendmail -oi -oem %s"
hismethod: hisv6
enableoverview: false
wireformat: true
pathnews: $work
pathetc: $work/etc
pathdb: $work/db
pathspool: $work/spool
patharticles: $work/spool
EOF

cat >"$work/db/active" <<'EOF' || bail "cannot write active"
example.test 0000000000 0000000001 y
EOF

cat >"$work/etc/storage.conf" <<'EOF' || bail "cannot write storage.conf"
method tradspool {
    newsgroups: *
    class: 0
}
EOF

# Store one article and keep its storage token.
cat >"$work/art1" <<'EOF' || bail "cannot write art1"
Path: news.example.com!not-for-mail
Newsgroups: example.test
Subject: Article one
From: user@example.com
Date: Sat, 06 Mar 2004 21:39:44 -0800
Message-ID: <art1@a.example>
Xref: news.example.com example.test:1

First test body.
EOF

tok1=$("$sm" -s <"$work/art1") || bail "sm -s failed"
test -n "$tok1" || bail "empty token from sm -s"
printf '%s\n' "$tok1" >"$work/one" || bail "cannot write input"

run_cvtbatch() {
    in_file=$1
    shift
    "$cvtbatch" "$@" <"$in_file"
}

# Context: the default format prints the token and the Message-ID.
ok_program "default format" 0 "$tok1 <art1@a.example>" \
    run_cvtbatch "$work/one"

# Regression: a repeated -w freed the argv string of the previous -w, which
# aborted the process.  The last -w wins, so -w n -w m prints the Message-ID.
ok_program "repeated -w does not abort" 0 "<art1@a.example>" \
    run_cvtbatch "$work/one" -w n -w m
