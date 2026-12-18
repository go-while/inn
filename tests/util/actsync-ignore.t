#!/bin/sh
# Local error removals and explicitly ignored aliases.

set -eu
actsync=${C_TAP_BUILD:-"$PWD"}/../backends/actsync
INNCONF=${C_TAP_SOURCE:-"$PWD"}/data/etc/inn.conf
export INNCONF
workdir=$(mktemp -d "${TMPDIR:-/tmp}/actsync.XXXXXX")
trap 'rm -rf "$workdir"' EXIT
cd "$workdir"

echo '1..6'
echo 'example.keep 10 1 y' >right
cp right left
echo 'example.private 42 8 =example.missing' >>left
echo 'i example.private' >ignore
check() {
    "$actsync" -p 0 -o c "$@" ./left ./right >actual 2>errors
}

if check -i ./ignore && test ! -s actual; then
    echo 'ok 1 - ignored broken alias is left alone'
else
    echo 'not ok 1 - ignored broken alias'
fi
if check -i ./ignore -I 2 && grep -qx 'ctlinnd rmgroup example.private' actual; then
    echo 'ok 2 - remote ignore rules do not protect local aliases'
else
    echo 'not ok 2 - remote ignore rules'
fi
echo 'c example.private' >>ignore
if check -i ./ignore && grep -qx 'ctlinnd rmgroup example.private' actual; then
    echo 'ok 3 - last matching rule wins'
else
    echo 'not ok 3 - last matching rule'
fi

echo 'test.1.x 10 1 y' >left
: >right
n=3
for option in d1 g1 s6; do
    n=$((n + 1))
    if check -m "-$option" && grep -qx 'ctlinnd rmgroup test.1.x' actual \
        && check -m -k "-$option" && test ! -s actual; then
        echo "ok $n - -k suppresses the -$option removal under -m"
    else
        echo "not ok $n - -$option with -m and -k"
    fi
done
