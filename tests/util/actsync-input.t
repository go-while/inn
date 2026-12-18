#!/bin/sh
# Reject a truncated active entry before issuing any commands.

set -eu
actsync=${C_TAP_BUILD:-"$PWD"}/../backends/actsync
INNCONF=${C_TAP_SOURCE:-"$PWD"}/data/etc/inn.conf
export INNCONF
workdir=$(mktemp -d "${TMPDIR:-/tmp}/actsync.XXXXXX")
trap 'rm -rf "$workdir"' EXIT
cd "$workdir"
echo '1..2'
printf 'example.target 10 1 y\nexample.alias 10 1 =example.target\000extra\n' >bad
printf 'example.other 10 1 y\n' >good
n=0
for side in local remote; do
    n=$((n + 1))
    if [ "$side" = local ]; then
        set -- ./bad ./good
    else
        set -- ./good ./bad
    fi
    if "$actsync" -p 0 -o c "$@" >actual 2>errors; then
        echo "not ok $n - accepted a NUL in the $side alias"
    elif test ! -s actual && grep -q 'embedded NUL in line 2' errors; then
        echo "ok $n - stopped before using a truncated $side alias"
    else
        cat actual errors >&2
        echo "not ok $n - wrong diagnostic or partial output"
    fi
done
