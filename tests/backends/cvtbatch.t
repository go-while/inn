#! /bin/sh
# Test backends/cvtbatch token conversion, -w formats, filtering, and errors.

. "${C_TAP_SOURCE:-.}/tap/libtap.sh"
plan 24

root=${C_TAP_BUILD:-.}/..
cvtbatch="$root/backends/cvtbatch"
sm="$root/frontends/sm"
test -x "$cvtbatch" || bail "cannot find cvtbatch"
test -x "$sm" || bail "cannot find sm"
work=$(mktemp -d "${TMPDIR:-/tmp}/cvtbatch.XXXXXXXX") || bail "mktemp failed"
trap 'rm -rf "$work"; finish' 0

mkdir "$work/etc" "$work/spool" "$work/emptyetc" || bail "mkdir failed"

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
pathspool: $work/spool
patharticles: $work/spool
EOF

cat >"$work/etc/storage.conf" <<'EOF' || bail "cannot write storage.conf"
method tradspool {
    newsgroups: *
    class: 0
}
EOF

run_cmd() {
    "${PERL:-perl}" -e 'alarm 15; exec @ARGV or die "exec $ARGV[0]: $!\n"' "$@"
}

run_cvtbatch() {
    in_file=$1
    shift
    run_cmd "$cvtbatch" "$@" <"$in_file"
}

store_article() {
    tok=$(run_cmd "$sm" -s <"$1") || bail "sm -s failed for $1"
    test -n "$tok" || bail "empty token from sm -s for $1"
    printf '%s\n' "$tok"
}

# Seed three normal articles (removing the third) plus one without Message-ID.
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

cat >"$work/art2" <<'EOF' || bail "cannot write art2"
Path: news.example.com!not-for-mail
Newsgroups: example.test
Subject: Article two
From: user@example.com
Date: Sat, 06 Mar 2004 21:39:54 -0800
Message-ID: <art2@b.example>
Xref: news.example.com example.test:2

Second test body with extra text.
EOF

cat >"$work/art3" <<'EOF' || bail "cannot write art3"
Path: news.example.com!not-for-mail
Newsgroups: example.test
Subject: Article three
From: user@example.com
Date: Sat, 06 Mar 2004 21:40:04 -0800
Message-ID: <art3@c.example>
Xref: news.example.com example.test:3

Third test body to be removed.
EOF

cat >"$work/art-nomid" <<'EOF' || bail "cannot write art-nomid"
Path: news.example.com!not-for-mail
Newsgroups: example.test
Subject: Missing Message-ID
From: user@example.com
Date: Sat, 06 Mar 2004 21:40:14 -0800
Xref: news.example.com example.test:4

Body without a Message-ID header.
EOF

tok1=$(store_article "$work/art1")
tok2=$(store_article "$work/art2")
tok3=$(store_article "$work/art3")
tok_nomid=$(store_article "$work/art-nomid")

run_cmd "$sm" -r "$tok3" || bail "sm -r failed for $tok3"

len1=$(run_cmd "$sm" -R "$tok1" | wc -c | tr -d ' \t')
len2=$(run_cmd "$sm" -R "$tok2" | wc -c | tr -d ' \t')
test -n "$len1" && test -n "$len2" || bail "could not measure wire lengths"

# Set deterministic arrival mtimes on the tradspool files and read them back.
art1_spool="$work/spool/example/test/1"
art2_spool="$work/spool/example/test/2"
test -f "$art1_spool" && test -f "$art2_spool" \
    || bail "expected tradspool files missing"
mtime1=$("${PERL:-perl}" -e '
    utime 1700000001, 1700000001, $ARGV[0] or die "utime: $!\n";
    print((stat $ARGV[0])[9]);
' "$art1_spool") || bail "cannot set mtime1"
mtime2=$("${PERL:-perl}" -e '
    utime 1700000002, 1700000002, $ARGV[0] or die "utime: $!\n";
    print((stat $ARGV[0])[9]);
' "$art2_spool") || bail "cannot set mtime2"

printf '%s\n' "$tok1" >"$work/one" || bail "cannot write input"
printf '%s\n%s\n' "$tok1" "$tok2" >"$work/two" || bail "cannot write input"
: >"$work/empty" || bail "cannot write empty input"

# 1. Default format ("nm").
ok_program "default format on single token" 0 "$tok1 <art1@a.example>" \
    run_cvtbatch "$work/one"
expected=$(printf '%s <art1@a.example>\n%s <art2@b.example>' "$tok1" "$tok2")
ok_program "default format on multiple tokens" 0 "$expected" \
    run_cvtbatch "$work/two"

# 2. Individual -w format items.
ok_program "-w n outputs token" 0 "$tok1" \
    run_cvtbatch "$work/one" -w n
ok_program "-w f outputs token" 0 "$tok1" \
    run_cvtbatch "$work/one" -w f
ok_program "-w m outputs message-id" 0 "<art1@a.example>" \
    run_cvtbatch "$work/one" -w m
ok_program "-w b outputs wire byte size" 0 "$len1" \
    run_cvtbatch "$work/one" -w b
ok_program "-w t outputs arrival timestamp" 0 "$mtime1" \
    run_cvtbatch "$work/one" -w t

# 3. Combined and reordered -w items.
ok_program "-w btmfn outputs all fields in order" 0 \
    "$len1 $mtime1 <art1@a.example> $tok1 $tok1" \
    run_cvtbatch "$work/one" -w btmfn
expected=$(printf '<art1@a.example> %s %s\n<art2@b.example> %s %s' \
    "$mtime1" "$len1" "$mtime2" "$len2")
ok_program "-w mtb on multiple tokens" 0 "$expected" \
    run_cvtbatch "$work/two" -w mtb

# 4. Empty -w string produces no output lines.
ok_program "empty -w string emits no output" 0 '' \
    run_cvtbatch "$work/one" -w ''

# 5. Unknown characters in -w warn and are ignored.
run_cvtbatch "$work/one" -w nxm >"$work/nxm.out" 2>"$work/nxm.err"
status=$?
ok "-w nxm exits 0" test "$status" -eq 0
ok "... still emits valid fields" \
    test "x$(cat "$work/nxm.out")" = "x$tok1 <art1@a.example>"
ok "... warns about ignored character" \
    grep -Fq 'ignoring x in -w flag' "$work/nxm.err"

run_cvtbatch "$work/one" -w z >"$work/z.out" 2>"$work/z.err"
status=$?
ok "-w z exits 0" test "$status" -eq 0
ok "... produces no standard output when no valid items remain" \
    test ! -s "$work/z.out"
ok "... warns about ignored z character" \
    grep -Fq 'ignoring z in -w flag' "$work/z.err"

# 6. Input parsing: trailing fields, empty input, and skipped lines.
printf '%s extra ignored fields\n%s\ttab-ignored\n' "$tok1" "$tok2" \
    >"$work/trail" || bail "cannot write trail input"
expected=$(printf '%s <art1@a.example>\n%s <art2@b.example>' "$tok1" "$tok2")
ok_program "ignores fields after whitespace" 0 "$expected" \
    run_cvtbatch "$work/trail"

ok_program "empty stdin produces no output" 0 '' \
    run_cvtbatch "$work/empty"

{
    printf '\n'
    printf ' %s\n' "$tok2"
    printf 'not-a-token\n'
    printf '%s\n' "$tok3"
    printf '%s\n' "$tok_nomid"
    printf '%s\n' "$tok1"
} >"$work/mixed" || bail "cannot write mixed input"
ok_program "skips blank, non-token, missing, and no-Message-ID lines" \
    0 "$tok1 <art1@a.example>" run_cvtbatch "$work/mixed"

# 7. Usage and storage initialization errors.
ok_program "extra positional argument exits 1" 1 "cvtbatch: usage error" \
    run_cvtbatch "$work/empty" extra

run_cvtbatch "$work/empty" -Z >"$work/badopt.out" 2>"$work/badopt.err"
status=$?
ok "unknown option exits 1" test "$status" -eq 1
ok "... reports usage error" grep -Fq 'usage error' "$work/badopt.err"

cat >"$work/emptyetc/inn.conf" <<EOF || bail "cannot write bad inn.conf"
domain: news.example.com
mta: "/usr/sbin/sendmail -oi -oem %s"
hismethod: hisv6
enableoverview: false
pathnews: $work
pathetc: $work/emptyetc
pathspool: $work/spool
patharticles: $work/spool
EOF
INNCONF="$work/emptyetc/inn.conf" run_cvtbatch "$work/empty" \
    >"$work/nosm.out" 2>"$work/nosm.err"
status=$?
ok "missing storage.conf exits 1" test "$status" -eq 1
ok "... reports storage manager init failure" \
    grep -Fq 'cannot initialize storage manager' "$work/nosm.err"
