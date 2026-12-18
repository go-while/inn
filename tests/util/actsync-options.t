#!/bin/sh
# The last output format selects both the groups and their watermarks.

set -eu
actsync=${C_TAP_BUILD:-"$PWD"}/../backends/actsync
INNCONF=${C_TAP_SOURCE:-"$PWD"}/data/etc/inn.conf
export INNCONF
workdir=$(mktemp -d "${TMPDIR:-/tmp}/actsync.XXXXXX")
trap 'rm -rf "$workdir"' EXIT
cd "$workdir"

cat >left <<'ACTIVE'
example.shared 0000000020 0000000001 y
example.ignored 0000000030 0000000002 y
ACTIVE
cat >right <<'ACTIVE'
example.shared 0000000040 0000000003 m
example.new 0000000050 0000000004 y
ACTIVE
echo 'i example.ignored' >ignore

echo '1..3'
n=0
for format in a ak a1; do
    n=$((n + 1))
    if "$actsync" -p 0 -i ./ignore -o "$format" ./left ./right >expected \
        && test -s expected \
        && "$actsync" -p 0 -i ./ignore -o a1K -o "$format" ./left ./right >actual \
        && diff -u expected actual; then
        echo "ok $n - -o $format overrides -o a1K"
    else
        echo "not ok $n - -o $format overrides -o a1K"
    fi
done
