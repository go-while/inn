#! /bin/sh
# Test shrinkfile truncation on line boundaries, -m, -n, -s and -v.

. "${C_TAP_SOURCE:-.}/tap/libtap.sh"
plan 25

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

# Four lines of six bytes each, 24 bytes in total.
reset() {
    printf 'line1\nline2\nline3\nline4\n' >"$work/file" \
        || bail "cannot write test file"
}

# Check that the file holds exactly the expected bytes.  The argument is a
# printf format so that newlines are compared too.
holds() {
    printf "$1" >"$work/expected"
    cmp -s "$work/expected" "$work/file"
}

# Keeping the tail.  The kept part starts after the first newline found at or
# after (length - size).
reset
ok_program "cut inside a line" 0 '' "$shrinkfile" -s 15 "$work/file"
ok "... keeps the following whole lines" holds 'line3\nline4\n'

reset
ok_program "cut on a newline" 0 '' "$shrinkfile" -s 13 "$work/file"
ok "... keeps everything after it" holds 'line3\nline4\n'

reset
ok_program "cut at the start of a line" 0 '' "$shrinkfile" -s 12 "$work/file"
ok "... drops that line too" holds 'line4\n'

reset
ok_program "size shorter than the last line" 0 '' \
    "$shrinkfile" -s 3 "$work/file"
ok "... empties the file" holds ''

# Files that are already small enough are left alone and not reported.
reset
ok_program "size equal to the length" 0 '' "$shrinkfile" -v -s 24 "$work/file"
ok "... leaves the file unchanged" holds 'line1\nline2\nline3\nline4\n'

# -m sets the length above which the file is shrunk to the -s size.
reset
ok_program "length equal to maxsize" 0 '' \
    "$shrinkfile" -v -m 24 -s 13 "$work/file"
ok "... leaves the file unchanged" holds 'line1\nline2\nline3\nline4\n'
ok_program "length above maxsize" 0 "shrinkfile: shrunk $work/file" \
    "$shrinkfile" -v -m 23 -s 13 "$work/file"
ok "... shrinks to size" holds 'line3\nline4\n'

# The default size is zero.
reset
ok_program "no size" 0 "shrinkfile: shrunk $work/file" \
    "$shrinkfile" -v "$work/file"
ok "... empties the file" holds ''
ok_program "empty file" 0 '' "$shrinkfile" -v "$work/file"

# A k suffix, with more data to keep than one stdio buffer usually holds.
# Lines are ten bytes long and offset 30000 - 20480 starts line 953.
awk 'BEGIN { for (i = 1; i <= 3000; i++) printf "%09d\n", i }' >"$work/file"
awk 'BEGIN { for (i = 954; i <= 3000; i++) printf "%09d\n", i }' \
    >"$work/expected"
ok_program "k suffix" 0 '' "$shrinkfile" -s 20k "$work/file"
ok "... keeps the expected tail" cmp -s "$work/expected" "$work/file"

# Several files in one run.
reset
cp "$work/file" "$work/second" || bail "cannot copy test file"
ok_program "two files" 0 "shrinkfile: shrunk $work/file
shrinkfile: shrunk $work/second" \
    "$shrinkfile" -v -s 13 "$work/file" "$work/second"
ok "... shrinks both" cmp -s "$work/file" "$work/second"

# -n only reports through the exit status.  Unlike truncation, it counts a
# length equal to maxsize as too large.
reset
ok_program "-n at the limit" 0 "shrinkfile: $work/file is too large" \
    "$shrinkfile" -n -v -s 24 "$work/file"
ok_program "-n below the limit" 1 \
    "shrinkfile: did not find a file that was too large" \
    "$shrinkfile" -n -v -s 25 "$work/file"
ok "-n never changes the file" holds 'line1\nline2\nline3\nline4\n'

ok_program "no file arguments" 1 \
    "Usage: shrinkfile [-nv] [-m maxsize] [-s size] file [file ...]" \
    "$shrinkfile"
