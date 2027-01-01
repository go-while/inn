#! /bin/sh
# Test that shrinkfile appends a missing trailing newline.

. "${C_TAP_SOURCE:-.}/tap/libtap.sh"
plan 14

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

# Regression: a file within maxsize that lacks a trailing newline must only
# get a newline appended, never be truncated.  With the seek fix alone,
# EndsWithNewline() became accurate but the "len <= maxsize" branch fell
# through to the truncation path whenever len was not below size - 1, dropping
# leading lines (here it would keep only "keep3").
printf 'keep1\nkeep2\nkeep3' >"$work/file" || bail "cannot write file"
ok_program "under-limit file without newline is not truncated" 0 '' \
    "$shrinkfile" -m 1000 -s 6 "$work/file"
ok "... keeps every line and appends a newline" holds 'keep1\nkeep2\nkeep3\n'

# Context: an empty file needs neither a newline nor truncation, and must not
# provoke a seek warning.
printf '' >"$work/file" || bail "cannot write file"
ok_program "empty file left alone without warning" 0 '' \
    "$shrinkfile" -s 100 "$work/file"
ok "... stays empty" holds ''

# Regression: a non-empty file sitting exactly at maxsize with no trailing
# newline must be left alone.  Appending a newline would push it one byte over
# the limit, so a later run would see it as too big and truncate it, losing
# data; the operation has to be idempotent instead.
printf 'abcdef' >"$work/file" || bail "cannot write file"
ok_program "file exactly at maxsize is not grown" 0 '' \
    "$shrinkfile" -s 6 "$work/file"
ok "... keeps its bytes without a newline" holds 'abcdef'
ok_program "running it again changes nothing" 0 '' \
    "$shrinkfile" -s 6 "$work/file"
ok "... is still intact" holds 'abcdef'
