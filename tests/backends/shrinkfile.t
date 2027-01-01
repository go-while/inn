#! /bin/sh
# Test that shrinkfile appends a missing trailing newline.

. "${C_TAP_SOURCE:-.}/tap/libtap.sh"
plan 6

root=${C_TAP_BUILD:-.}/..
shrinkfile="$root/backends/shrinkfile"
test -x "$shrinkfile" || bail "cannot find shrinkfile"
work=$(mktemp -d "${TMPDIR:-/tmp}/shrinkfile.XXXXXXXX") || bail "mktemp failed"
trap 'rm -rf "$work"; finish' 0

# shrinkfile reads inn.conf and creates its temporary file in pathtmp.
INNCONF="$work/inn.conf"
export INNCONF
cat >"$INNCONF" <<EOF || bail "cannot write inn.conf"
domain: news.example.com
mta: "/usr/sbin/sendmail -oi -oem %s"
hismethod: hisv6
enableoverview: false
pathnews: $work
pathtmp: $work
EOF

# Check that the file holds exactly the expected bytes.  The argument is a
# printf format so that embedded newlines are compared too.
holds() {
    printf "$1" >"$work/expected"
    cmp -s "$work/expected" "$work/file"
}

# Context: a file longer than the size is truncated on a line boundary, and
# the kept tail already ends with a newline.
printf 'line1\nline2\nline3\nline4\n' >"$work/file" || bail "cannot write file"
ok_program "truncate on a line boundary" 0 '' "$shrinkfile" -s 13 "$work/file"
ok "... keeps the whole trailing lines" holds 'line3\nline4\n'

# Context: a file that is small enough and already ends with a newline is
# left untouched.
printf 'line1\n' >"$work/file" || bail "cannot write file"
ok_program "small file with newline left alone" 0 '' \
    "$shrinkfile" -s 100 "$work/file"
ok "... is unchanged" holds 'line1\n'

# Regression: a file that is small enough but lacks a trailing newline must
# have one appended.  Before the EndsWithNewline() seek fix, the last byte was
# never read, EndsWithNewline() always returned true, and no newline was added.
printf 'partial' >"$work/file" || bail "cannot write file"
ok_program "small file without newline" 0 '' \
    "$shrinkfile" -s 100 "$work/file"
ok "... gets a trailing newline appended" holds 'partial\n'
