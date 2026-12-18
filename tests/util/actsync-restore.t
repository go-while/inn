#!/bin/sh
# Restore missing local names without breaking the selected alias graph.

set -eu
actsync=${C_TAP_BUILD:-"$PWD"}/../backends/actsync
INNCONF=${C_TAP_SOURCE:-"$PWD"}/data/etc/inn.conf
export INNCONF
workdir=$(mktemp -d "${TMPDIR:-/tmp}/actsync.XXXXXX")
trap 'rm -rf "$workdir"' EXIT
cd "$workdir"

echo '1..6'
echo 'i example.a' >ignore
merge() {
    "$actsync" -p 0 -i ./ignore "$@" ./left ./right >actual 2>errors
}

cat >left <<'ACTIVE'
example.a 0000000042 0000000008 =example.b
example.b 0000000030 0000000003 y
ACTIVE
cat >right <<'ACTIVE'
example.a 0000000070 0000000007 y
example.b 0000000080 0000000009 =example.a
ACTIVE

if merge -o a1; then
    echo 'not ok 1 - emitted a cycle through the restored alias'
elif test ! -s actual && grep -q 'loop or long alias chain' errors; then
    echo 'ok 1 - detect mixed-source cycle before writing'
else
    echo 'not ok 1 - missing cycle diagnostic or partial output'
fi

cat >expected <<'ACTIVE'
example.b 0000000030 0000000003 =example.a
example.a 0000000000 0000000001 y
ACTIVE
if merge -I 1 -o a1 && diff -u expected actual; then
    echo 'ok 2 - use the remote row once with new group defaults'
else
    echo 'not ok 2 - remote selection'
fi
cat >expected <<'ACTIVE'
example.b 0000000030 0000000003 =example.a
example.a 0000000070 0000000007 y
ACTIVE
if merge -I 1 -o a1k && diff -u expected actual; then
    echo 'ok 3 - copy remote article numbers only for new groups'
else
    echo 'not ok 3 - remote new group numbers'
fi
cat >expected <<'ACTIVE'
example.b 0000000080 0000000009 =example.a
example.a 0000000070 0000000007 y
ACTIVE
if merge -I 1 -o a1K && diff -u expected actual; then
    echo 'ok 4 - copy remote article numbers for all groups'
else
    echo 'not ok 4 - remote article numbers'
fi

echo 'example.b 0000000080 0000000009 y' >right
if merge -o a1 && diff -u left actual; then
    echo 'ok 5 - retain a valid restored alias and local numbers'
else
    echo 'not ok 5 - valid restoration'
fi
: >right
if merge -o a1; then
    echo 'not ok 6 - emitted a dangling restored alias'
elif test ! -s actual && grep -q 'missing alias target' errors; then
    echo 'ok 6 - detect removed target before writing'
else
    echo 'not ok 6 - missing target diagnostic or partial output'
fi
