#!/bin/sh
# Keep the selected local row when a remote type repairs its alias.

set -eu
actsync=${C_TAP_BUILD:-"$PWD"}/../backends/actsync
INNCONF=${C_TAP_SOURCE:-"$PWD"}/data/etc/inn.conf
export INNCONF
workdir=$(mktemp -d "${TMPDIR:-/tmp}/actsync.XXXXXX")
trap 'rm -rf "$workdir"' EXIT
cd "$workdir"

echo '1..21'
echo 'example.x 0000000042 0000000008 =example.missing' >broken
echo 'example.x 0000000060 0000000009 n' >duplicate
echo 'example.x 0000000070 0000000007 y' >right
echo 'i example.x n' >ignore
check() {
    number=$1
    description=$2
    shift 2
    if "$actsync" -p 0 -i ./ignore "$@" ./left ./right >actual 2>errors \
        && diff -u expected actual; then
        echo "ok $number - $description"
    else
        cat errors >&2
        echo "not ok $number - $description"
    fi
}

cp broken left
echo 'ctlinnd changegroup example.x y' >expected
check 1 'change an existing broken alias in place' -o c
cat broken duplicate >left
check 2 'ignore a later excluded duplicate' -o c
cat duplicate broken >left
check 3 'ignore an earlier excluded duplicate' -o c
echo 'example.x 0000000042 0000000008 y' >expected
check 4 'keep article numbers from the eligible local entry' -o a
cp right expected
check 5 'use remote article numbers on request' -o aK
cp broken left
echo 'i example.x' >ignore
echo 'ctlinnd rmgroup example.x' >expected
check 6 'an ignored remote entry cannot repair a local alias' -I 2 -o c
: >expected
check 7 'skip an explicitly ignored alias with -k' -k -o c
echo 'i example.other' >ignore
echo 'example.x 0000000042 0000000008 =example.x' >left
echo 'ctlinnd changegroup example.x y' >expected
check 8 'repair a self reference' -o c
cp broken left
echo 'example.target 0000000001 0000000001 y' >>left
cat >right <<'ACTIVE'
example.x 0000000070 0000000007 =example.target
example.target 0000000001 0000000001 y
ACTIVE
echo 'ctlinnd changegroup example.x =example.target' >expected
check 9 'use a checked replacement alias' -o c
echo 'ctlinnd rmgroup example.x' >expected
check 10 'do not assume an unchecked replacement alias is valid' -l 1 -o c

reject() {
    reason=$3
    number=$1
    description=$2
    shift 3
    if "$actsync" -p 0 -i ./ignore "$@" ./left ./right >actual 2>errors; then
        echo "not ok $number - $description"
    elif test ! -s actual && grep -Fq "cannot repair alias example.x: $reason" errors; then
        echo "ok $number - $description"
    else
        cat actual errors >&2
        echo "not ok $number - $description"
    fi
}
echo 'i example.target' >ignore
cp broken left
reject 11 'exclude a remote target missing locally' \
    'no unique target' -o c
echo 'example.target 30 3 =example.x' >>left
reject 12 'avoid a cycle through an ignored local alias' \
    'loop or long chain' -k -o c
echo 'example.x 42 8 =example.target' >left
reject 13 'do not retain an unchanged dangling alias' \
    'no unique target' -o a
cp broken left
echo 'example.x 70 7 =other.target' >right
echo 'other.target 80 9 y' >>right
reject 14 'check new hierarchies before applying repairs' \
    'no unique target' -T -o c

cat >left <<'ACTIVE'
example.t 10 1 =example.u
example.u 10 1 =example.gone
example.x 10 1 =example.gone
ACTIVE
cat >right <<'ACTIVE'
example.t 10 1 y
example.u 10 1 y
example.x 10 1 =example.t
ACTIVE
echo 'i example.t' >ignore
cat >expected <<'COMMANDS'
ctlinnd changegroup example.u y
ctlinnd changegroup example.x =example.t
COMMANDS
check 15 'an ignored alias can resolve through another repair' -k -o c

echo 'i example.other' >ignore
cat >left <<'ACTIVE'
example.x 42 8 =example.t
example.t 10 1 q
ACTIVE
cat >right <<'ACTIVE'
example.x 70 7 =example.t
example.t 80 9 y
ACTIVE
cat >expected <<'COMMANDS'
ctlinnd rmgroup example.t
ctlinnd newgroup example.t y actsync
COMMANDS
check 16 'use a replacement for a removed target' -o c

cp broken left
echo 'example.foo.foo.foo 10 1 y' >>left
echo 'example.x 70 7 =example.foo.foo.foo' >right
echo 'example.foo.foo.foo 10 1 y' >>right
echo 'ctlinnd changegroup example.x =example.foo.foo.foo' >expected
check 17 'allow a local target retained by -b' -b 12 -o c

cp broken left
echo 'example.t 10 1 q' >>left
echo 'example.t 10 1 n' >>left
echo 'i example.t n' >ignore
echo 'example.x 70 7 =example.t' >right
echo 'example.t 80 9 n' >>right
reject 18 'a removal also drops an ignored copy' 'no unique target' -o c

cat duplicate broken >left
echo 'i example.x n' >ignore
echo 'example.x 0000000070 0000000007 y' >right
echo 'example.x 0000000042 0000000008 y' >expected
check 19 'restore no duplicate of a repaired alias' -o a1

cp broken left
echo 'example.t 10 1 y' >>left
echo 'example.t 11 1 y' >>left
echo 'example.x 70 7 =example.t' >right
echo 'example.t 80 9 y' >>right
reject 20 'a local match does not recreate a removed target' \
    'no unique target' -o c
echo 'example.x 0000000042 0000000008 =example.t' >expected
echo 'example.t 10 1 y' >>expected
check 21 'active output retains the selected target' -o a
