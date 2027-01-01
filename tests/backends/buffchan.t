#! /bin/sh
# Test backends/buffchan routing, options, map files, and control commands.

. "${C_TAP_SOURCE:-.}/tap/libtap.sh"
plan 51

root=${C_TAP_BUILD:-.}/..
buffchan="$root/backends/buffchan"
test -x "$buffchan" || bail "cannot find buffchan"
work=$(mktemp -d "${TMPDIR:-/tmp}/buffchan.XXXXXXXX") || bail "mktemp failed"
trap 'rm -rf "$work"; finish' 0

mkdir "$work/out" "$work/log" || bail "mkdir failed"

INNCONF="$work/inn.conf"
export INNCONF
cat >"$INNCONF" <<EOF || bail "cannot write inn.conf"
domain: news.example.com
mta: "/usr/sbin/sendmail -oi -oem %s"
hismethod: hisv6
enableoverview: false
pathnews: $work
pathoutgoing: $work/out
pathlog: $work/log
EOF

run_buffchan() {
    "${PERL:-perl}" -e 'alarm 15; exec @ARGV or die "exec $ARGV[0]: $!\n"' \
        "$buffchan" "$@"
}

run_with_input() {
    in_file=$1
    shift
    run_buffchan "$@" <"$in_file"
}

holds() {
    path=$1
    shift
    # shellcheck disable=SC2059
    printf "$@" >"$work/expected"
    cmp -s "$work/expected" "$path"
}

has_mode() {
    "${PERL:-perl}" -e '
        my ($path, $want) = @ARGV;
        my @st = stat $path or exit 1;
        exit ((($st[2] & 0777) == oct($want)) ? 0 : 1);
    ' "$1" "$2"
}

# 1. Default single-field routing into pathoutgoing/<site> and 0664 on close.
cat >"$work/in" <<'EOF' || bail "cannot write input"
@tok1@ sitea siteb
@tok2@ siteb sitec
@tok3@ sitea sitec
EOF
ok_program "default single-field routing" 0 '' \
    run_with_input "$work/in" -r
ok "... writes sitea" holds "$work/out/sitea" '@tok1@\n@tok3@\n'
ok "... writes siteb" holds "$work/out/siteb" '@tok1@\n@tok2@\n'
ok "... writes sitec" holds "$work/out/sitec" '@tok2@\n@tok3@\n'
ok "... restores 0664 mode on close" has_mode "$work/out/sitea" 0664

# 2. Two leading fields (-f 2) with -d directory.
mkdir "$work/f2" || bail "mkdir failed"
cat >"$work/in" <<'EOF' || bail "cannot write input"
news.software.nntp <1@a.example> foo uunet
news.software.nntp <2@b.example> uunet munnari
comp.sources.unix <3@c.example> foo uunet munnari
EOF
ok_program "-f 2 with -d" 0 '' \
    run_with_input "$work/in" -r -d "$work/f2" -f 2
ok "... writes foo" holds "$work/f2/foo" \
    '%s\n%s\n' \
    'news.software.nntp <1@a.example>' \
    'comp.sources.unix <3@c.example>'
ok "... writes uunet" holds "$work/f2/uunet" \
    '%s\n%s\n%s\n' \
    'news.software.nntp <1@a.example>' \
    'news.software.nntp <2@b.example>' \
    'comp.sources.unix <3@c.example>'
ok "... writes munnari" holds "$work/f2/munnari" \
    '%s\n%s\n' \
    'news.software.nntp <2@b.example>' \
    'comp.sources.unix <3@c.example>'

# 3. Lines with fewer fields than -f are skipped without creating files.
mkdir "$work/skip" || bail "mkdir failed"
cat >"$work/in" <<'EOF' || bail "cannot write input"
onlyone
two fields
keep this target
EOF
ok_program "lines with fewer than -f fields are skipped" 0 '' \
    run_with_input "$work/in" -r -d "$work/skip" -f 2
ok "... writes complete line" holds "$work/skip/target" 'keep this\n'
ok "... creates no files for short lines" \
    sh -c 'test ! -f "$1/onlyone" && test ! -f "$1/fields"' sh "$work/skip"

# 4. Multiple spaces separating site names.
mkdir "$work/ws" || bail "mkdir failed"
printf '@tok@   alpha   beta\n' >"$work/in" || bail "cannot write input"
ok_program "multiple spaces between sites" 0 '' \
    run_with_input "$work/in" -r -d "$work/ws"
ok "... writes alpha" holds "$work/ws/alpha" '@tok@\n'
ok "... writes beta" holds "$work/ws/beta" '@tok@\n'

# 5. Doubled leading exclamation mark writes a literal leading '!'.
mkdir "$work/esc" || bail "mkdir failed"
printf '!!bang-token esc1\n' >"$work/in" || bail "cannot write input"
ok_program "doubled leading exclamation mark" 0 '' \
    run_with_input "$work/in" -r -d "$work/esc"
ok "... strips one exclamation mark" holds "$work/esc/esc1" '!bang-token\n'

# 6. Custom filename format (-s), after and before -d.
mkdir "$work/fmt" || bail "mkdir failed"
printf '@t1@ peer1\n' >"$work/in" || bail "cannot write input"
ok_program "-d followed by -s format" 0 '' \
    run_with_input "$work/in" -r -d "$work/fmt" -s 'batch.%s.out'
ok "... writes formatted filename" \
    holds "$work/fmt/batch.peer1.out" '@t1@\n'

printf '@t2@ peer2\n' >"$work/in" || bail "cannot write input"
ok_program "-s before -d preserves format" 0 '' \
    run_with_input "$work/in" -r -s 'pre.%s' -d "$work/fmt"
ok "... writes pre-formatted filename" holds "$work/fmt/pre.peer2" '@t2@\n'

# 7. Site-to-filename map (-m) with comments, blank lines, and unmapped sites.
mkdir "$work/mapped" || bail "mkdir failed"
cat >"$work/map" <<'EOF' || bail "cannot write map"
# comment line

ignored_without_colon
short1:long.one.example
short2:long.two.example
EOF
cat >"$work/in" <<'EOF' || bail "cannot write input"
@m1@ short1 unmapped
@m2@ short2
EOF
ok_program "-m map file routing" 0 '' \
    run_with_input "$work/in" -r -d "$work/mapped" -m "$work/map"
ok "... maps short1 to long.one.example" \
    holds "$work/mapped/long.one.example" '@m1@\n'
ok "... does not create unmapped short1 file" test ! -f "$work/mapped/short1"
ok "... maps short2 to long.two.example" \
    holds "$work/mapped/long.two.example" '@m2@\n'
ok "... keeps unmapped site name" holds "$work/mapped/unmapped" '@m1@\n'

# 8. PID file (-p).
mkdir "$work/pid" || bail "mkdir failed"
: >"$work/empty" || bail "cannot write empty input"
ok_program "-p writes pid file" 0 '' \
    run_with_input "$work/empty" -r -d "$work/pid" -p "$work/buffchan.pid"
ok "... pid file contains a numeric pid" \
    grep -Eq '^[0-9]+$' "$work/buffchan.pid"

# 9. Buffered (-b) with -c and -l schedules, and unbuffered (-u).
mkdir "$work/modes" "$work/unbuf" || bail "mkdir failed"
cat >"$work/in" <<'EOF' || bail "cannot write input"
l1 s1
l2 s1
l3 s1
l4 s1
l5 s1
EOF
ok_program "-b -c 2 -l 1 buffered close and flush" 0 '' \
    run_with_input "$work/in" -r -d "$work/modes" -b -c 2 -l 1
ok "... preserves all lines across close and reopen" \
    holds "$work/modes/s1" 'l1\nl2\nl3\nl4\nl5\n'

cat >"$work/in" <<'EOF' || bail "cannot write input"
u1 s2
u2 s2
EOF
ok_program "-u unbuffered output" 0 '' \
    run_with_input "$work/in" -r -d "$work/unbuf" -u
ok "... writes unbuffered lines" holds "$work/unbuf/s2" 'u1\nu2\n'

# 10. Control commands: !begin, !flush, !drop + reopen, !readmap, warnings.
mkdir "$work/ctrl" "$work/ctrlwarn" || bail "mkdir failed"
cat >"$work/in" <<'EOF' || bail "cannot write input"
!begin
@c1@ alpha beta
!flush alpha
!flush
!drop alpha
!flush
@c2@ alpha beta
!readmap
!drop
EOF
ok_program "control commands (!begin/!flush/!drop/!readmap)" 0 '' \
    run_with_input "$work/in" -r -d "$work/ctrl" -m "$work/map"
ok "... alpha has lines before and after !drop" \
    holds "$work/ctrl/alpha" '@c1@\n@c2@\n'
ok "... beta has both lines" holds "$work/ctrl/beta" '@c1@\n@c2@\n'

cat >"$work/in" <<'EOF' || bail "cannot write input"
!drop nosuch
!boguscmd
EOF
run_buffchan -r -d "$work/ctrlwarn" <"$work/in" \
    >"$work/warn.out" 2>"$work/warn.err"
status=$?
ok "warning commands exit 0" test "$status" -eq 0
ok "... warns on !drop of unknown site" \
    grep -Fq 'drop nosuch unknown site' "$work/warn.err"
ok "... warns on unknown control command" \
    grep -Fq 'unknown message boguscmd' "$work/warn.err"

# 11. Default stderr redirection without -r writes to pathlog/errlog.
mkdir "$work/redir" || bail "mkdir failed"
printf '!bogusredir\n' >"$work/in" || bail "cannot write input"
run_buffchan -d "$work/redir" <"$work/in" \
    >"$work/redir.out" 2>"$work/redir.err"
status=$?
ok "without -r exits 0" test "$status" -eq 0
ok "... leaves standard error empty" test ! -s "$work/redir.err"
ok "... writes diagnostic to pathlog/errlog" \
    grep -Fq 'unknown message bogusredir' "$work/log/errlog"

# 12. Appending to a pre-existing 0444 file recovers permissions and appends.
mkdir "$work/append" || bail "mkdir failed"
printf 'old\n' >"$work/append/s1" || bail "cannot write seed file"
chmod 0444 "$work/append/s1" || bail "chmod failed"
printf 'new s1\n' >"$work/in" || bail "cannot write input"
ok_program "append to existing 0444 file" 0 '' \
    run_with_input "$work/in" -r -d "$work/append"
ok "... appends new line after existing content" \
    holds "$work/append/s1" 'old\nnew\n'
ok "... restores 0664 mode on exit" has_mode "$work/append/s1" 0664

# 13. Four site names hashing to the same bucket (110) trigger bucket growth.
mkdir "$work/hash" || bail "mkdir failed"
printf '@h1@ am ei ie ma\n' >"$work/in" || bail "cannot write input"
ok_program "hash-bucket collision growth" 0 '' \
    run_with_input "$work/in" -r -d "$work/hash"
ok "... writes all four colliding sites" \
    sh -c '
        for s in am ei ie ma; do
            printf "@h1@\n" >"$1/exp"
            cmp -s "$1/exp" "$1/$s" || exit 1
        done
    ' sh "$work/hash"

# 14. Usage and startup errors.
ok_program "extra positional argument exits 1" 1 "buffchan: usage error" \
    run_with_input "$work/empty" -r extra

run_buffchan -r -m "$work/no-such-map" <"$work/empty" \
    >"$work/badmap.out" 2>"$work/badmap.err"
status=$?
ok "missing -m map file exits 1" test "$status" -eq 1
ok "... reports missing map file" \
    grep -Fq "Can't open $work/no-such-map" "$work/badmap.err"

run_buffchan -r -d "$work/no-such-dir" <"$work/empty" \
    >"$work/baddir.out" 2>"$work/baddir.err"
status=$?
ok "missing -d directory exits 1" test "$status" -eq 1
ok "... reports chdir failure" \
    grep -Fq "cannot chdir to $work/no-such-dir" "$work/baddir.err"
