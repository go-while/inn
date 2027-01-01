#! /bin/sh
# Test contrib/reset-cnfs file zeroing, size boundaries, and error handling.

. "${C_TAP_SOURCE:-.}/tap/libtap.sh"
plan 26

root=${C_TAP_BUILD:-.}/..
reset_cnfs="$root/contrib/reset-cnfs"
test -x "$reset_cnfs" || bail "cannot find reset-cnfs"
work=$(mktemp -d "${TMPDIR:-/tmp}/reset-cnfs.XXXXXXXX") || bail "mktemp failed"
trap 'rm -rf "$work"; finish' 0

run_reset_cnfs() {
    "${PERL:-perl}" -e 'alarm 15; exec @ARGV or die "exec $ARGV[0]: $!\n"' \
        "$reset_cnfs" "$@"
}

# ok_program combines both streams.  Check only standard output for
# succeeding cases and collect any diagnostics for a separate check.
run_ok() {
    run_reset_cnfs "$@" 2>>"$work/ok.err"
}

# Create a file of $2 bytes filled with byte $3 for the first $4 bytes (or
# the entire file if $4 is omitted) and also write byte $3 at the final byte.
make_file() {
    "${PERL:-perl}" -e '
        my ($path, $size, $fill, $prefix) = @ARGV;
        $prefix = $size if !defined $prefix || $prefix > $size;
        open my $fh, ">", $path or die "open $path: $!\n";
        binmode $fh;
        if ($prefix > 0) {
            print {$fh} ($fill x $prefix) or die "write $path: $!\n";
        }
        if ($size > $prefix) {
            seek $fh, $size - 1, 0 or die "seek $path: $!\n";
            print {$fh} $fill or die "write $path: $!\n";
        }
        close $fh or die "close $path: $!\n";
    ' "$@" || bail "cannot create $1"
}

# Verify file size equals $2, bytes [0, $3) are all NUL, and bytes [$3, $4)
# (when $4 > $3) all equal $5.
check_file() {
    "${PERL:-perl}" -e '
        my ($path, $want_size, $zero_len, $tail_end, $tail_byte) = @ARGV;
        my $size = -s $path;
        exit 1 if !defined $size || $size != $want_size;
        open my $fh, "<", $path or exit 1;
        binmode $fh;
        my $buf = q{};
        my $n = read $fh, $buf, $zero_len;
        exit 1 if !defined $n || $n != $zero_len;
        exit 1 if $buf ne ("\0" x $zero_len);
        if ($tail_end > $zero_len) {
            my $tlen = $tail_end - $zero_len;
            my $tail = q{};
            my $m = read $fh, $tail, $tlen;
            exit 1 if !defined $m || $m != $tlen;
            exit 1 if $tail ne ($tail_byte x $tlen);
        }
        close $fh or exit 1;
    ' "$@"
}

# Zero arguments: loop is skipped and status remains true.
ok_program "no arguments succeeds with no output" 0 '' run_ok

# Normal file larger than the 50-block (25600-byte) minimum write.
normal="$work/normal"
make_file "$normal" 32768 A
expected=$(printf 'File %s: 32768 50\n\t0/50' "$normal")
ok_program "reset 32 KiB file output" 0 "$expected" run_ok "$normal"
ok "reset 32 KiB file zeroes first 25600 bytes and preserves tail" \
    check_file "$normal" 32768 25600 32768 A

# Small file shorter than 25600 bytes grows to 25600 NUL bytes.
small="$work/small"
make_file "$small" 1024 B
expected=$(printf 'File %s: 1024 50\n\t0/50' "$small")
ok_program "reset 1024-byte file output" 0 "$expected" run_ok "$small"
ok "reset 1024-byte file extends to 25600 NUL bytes" \
    check_file "$small" 25600 25600 25600 B

# Empty 0-byte file also writes the 50-block minimum.
empty="$work/empty"
make_file "$empty" 0 Z
expected=$(printf 'File %s: 0 50\n\t0/50' "$empty")
ok_program "reset empty file output" 0 "$expected" run_ok "$empty"
ok "reset empty file writes 25600 NUL bytes" \
    check_file "$empty" 25600 25600 25600 Z

# Block count boundary: (st_size / (512 * 8) / 512) + 50 steps from 50 to 51
# at 2 MiB (2097152 bytes).
below="$work/below-2m"
make_file "$below" 2097151 X 26624
expected=$(printf 'File %s: 2097151 50\n\t0/50' "$below")
ok_program "2 MiB - 1 boundary writes 50 blocks" 0 "$expected" run_ok "$below"
ok "2 MiB - 1 boundary zeroes 25600 bytes and preserves offset 25600" \
    check_file "$below" 2097151 25600 26624 X

at2m="$work/at-2m"
make_file "$at2m" 2097152 Y 26624
expected=$(printf 'File %s: 2097152 51\n\t0/51' "$at2m")
ok_program "2 MiB boundary writes 51 blocks" 0 "$expected" run_ok "$at2m"
ok "2 MiB boundary zeroes 26112 bytes and preserves offset 26112" \
    check_file "$at2m" 2097152 26112 26624 Y

# Multiple valid files in one invocation.
multi1="$work/multi1"
multi2="$work/multi2"
make_file "$multi1" 32768 M
make_file "$multi2" 32768 N
expected=$(printf 'File %s: 32768 50\n\t0/50\nFile %s: 32768 50\n\t0/50' \
    "$multi1" "$multi2")
ok_program "reset multiple files output" 0 "$expected" \
    run_ok "$multi1" "$multi2"
ok "first file of pair zeroed with tail preserved" \
    check_file "$multi1" 32768 25600 32768 M
ok "second file of pair zeroed with tail preserved" \
    check_file "$multi2" 32768 25600 32768 N

ok "valid runs leave standard error empty" test ! -s "$work/ok.err"

# Missing file fails open(O_RDWR) without creating the path.
missing="$work/missing"
run_reset_cnfs "$missing" >"$work/miss.out" 2>"$work/miss.err"
status=$?
ok "missing file exits 1" test "$status" -eq 1
ok "missing file produces no standard output" test ! -s "$work/miss.out"
ok "missing file reports open error on standard error" \
    grep -Fq "Could not open file $missing: " "$work/miss.err"
ok "missing file is not created" test ! -f "$missing"

# Directory path fails open(O_RDWR) with EISDIR even when run as root.
adir="$work/adir"
mkdir "$adir" || bail "mkdir failed"
run_reset_cnfs "$adir" >"$work/dir.out" 2>"$work/dir.err"
status=$?
ok "directory path exits 1" test "$status" -eq 1
ok "directory path produces no standard output" test ! -s "$work/dir.out"
ok "directory path reports open error on standard error" \
    grep -Fq "Could not open file $adir: " "$work/dir.err"

# Valid file followed by a missing file resets the first and exits 1.
partial="$work/partial"
make_file "$partial" 32768 P
expected=$(printf 'File %s: 32768 50\n\t0/50' "$partial")
run_reset_cnfs "$partial" "$missing" >"$work/part.out" 2>"$work/part.err"
status=$?
ok "valid then missing exits 1" test "$status" -eq 1
ok "valid then missing prints first file progress" \
    test "x$(cat "$work/part.out")" = "x$expected"
ok "valid then missing reports missing file on standard error" \
    grep -Fq "Could not open file $missing: " "$work/part.err"
ok "valid then missing still resets first file" \
    check_file "$partial" 32768 25600 32768 P
