#! /bin/sh
# Test that reset-cnfs reports a failure even after a later success.

. "${C_TAP_SOURCE:-.}/tap/libtap.sh"
plan 3

root=${C_TAP_BUILD:-.}/..
reset_cnfs="$root/contrib/reset-cnfs"
test -x "$reset_cnfs" || bail "cannot find reset-cnfs"
work=$(mktemp -d "${TMPDIR:-/tmp}/reset-cnfs.XXXXXXXX") || bail "mktemp failed"
trap 'rm -rf "$work"; finish' 0

valid="$work/valid"
missing="$work/missing"
printf 'seed' >"$valid" || bail "cannot write test file"

# Context: resetting an existing file succeeds.
"$reset_cnfs" "$valid" >/dev/null 2>&1
status=$?
ok "existing file exits 0" test "$status" -eq 0

# Context: a single missing file fails.
"$reset_cnfs" "$missing" >/dev/null 2>&1
status=$?
ok "missing file exits 1" test "$status" -eq 1

# Regression: a failure on an earlier argument must not be cleared by a later
# argument that succeeds.  reset-cnfs used to set its status back to true for
# each file it reset, so "missing then valid" wrongly exited 0.
"$reset_cnfs" "$missing" "$valid" >/dev/null 2>&1
status=$?
ok "earlier failure survives a later success" test "$status" -eq 1
