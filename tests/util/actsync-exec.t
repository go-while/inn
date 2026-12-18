#!/bin/sh
# Distinguish command failure from an interactive refusal.

set -eu
actsync=${C_TAP_BUILD:-"$PWD"}/../backends/actsync
INNCONF=${C_TAP_SOURCE:-"$PWD"}/data/etc/inn.conf
export INNCONF
workdir=$(mktemp -d "${TMPDIR:-/tmp}/actsync.XXXXXX")
trap 'rm -rf "$workdir"' EXIT
cd "$workdir"
cp "$INNCONF" inn.conf
INNCONF=$workdir/inn.conf
printf 'pathbin: %s\n' "$workdir" >>inn.conf
cat >ctlinnd <<'STUB'
#!/bin/sh
echo "$2 $3" >>calls
test "$3" != example.fail || exit 9
STUB
chmod +x ctlinnd
: >left
printf 'example.fail 10 1 y\nexample.work 10 1 y\n' >right
echo '1..3'
rc=0
"$actsync" -z 0 -p 0 -o x ./left ./right >out 2>err || rc=$?
if test "$rc" = 1 && grep -q 'exited with status: 9' err \
    && grep -qx 'newgroup example.fail' calls \
    && grep -qx 'newgroup example.work' calls; then
    echo 'ok 1 - report failure even when another command succeeds'
else
    cat err >&2
    echo 'not ok 1 - failed command'
fi
echo 'example.fail 10 1 y' >right
: >calls
if echo n | "$actsync" -p 0 -o xi ./left ./right >out 2>err \
    && test ! -s calls; then
    echo 'ok 2 - declining a command is successful'
else
    echo 'not ok 2 - declined command'
fi
rc=0
echo y | "$actsync" -p 0 -o xi ./left ./right >out 2>err || rc=$?
if test "$rc" = 1 && grep -q 'exited with status: 9' err; then
    echo 'ok 3 - report interactive failure'
else
    echo 'not ok 3 - interactive command'
fi
