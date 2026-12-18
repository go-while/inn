#!/bin/sh
# Check newgroup limits before running any commands.

set -eu
actsync=${C_TAP_BUILD:-"$PWD"}/../backends/actsync
INNCONF=${C_TAP_SOURCE:-"$PWD"}/data/etc/inn.conf
export INNCONF
workdir=$(mktemp -d "${TMPDIR:-/tmp}/actsync.XXXXXX")
trap 'rm -rf "$workdir"' EXIT
cd "$workdir"

echo '1..8'
cp "$INNCONF" inn.conf
INNCONF=$workdir/inn.conf
printf 'pathbin: %s\n' "$workdir" >>inn.conf
cat >ctlinnd <<'STUB'
#!/bin/sh
echo "$2" >>calls
STUB
chmod +x ctlinnd
name=$(printf 'test.%0491dq' 0)
echo 'example.old 10 1 y' >left
echo "$name 10 1 y" >right
run() {
    "$actsync" -z 0 -p 0 "$@" ./left ./right >actual 2>errors
}
reject() {
    : >calls
    if run -o "$1" </dev/null; then
        return 1
    fi
    test ! -s actual && test ! -s calls && grep -q 'exceeds 497 bytes' errors
}

if run -o c && grep -qx "ctlinnd newgroup $name y actsync" actual; then
    echo 'ok 1 - allow 497 bytes'
else
    echo 'not ok 1 - 497 byte name'
fi
echo "${name}x 10 1 y" >right
n=1
for mode in c x xi; do
    n=$((n + 1))
    if reject "$mode"; then
        echo "ok $n - reject a 498 byte name before any action with -o $mode"
    else
        echo "not ok $n - oversized group with -o $mode"
    fi
done
if run -o a && grep -q "^${name}x " actual; then
    echo 'ok 5 - active output has no implicit length filter'
else
    echo 'not ok 5 - active output'
fi
if run -s 497 -m -o c && test ! -s actual; then
    echo 'ok 6 - skip a remote group with an explicit length filter'
else
    echo 'not ok 6 - length filter'
fi
echo "$name 10 1 y" >left
cp left right
echo "example.alias 10 1 =$name" >>right
if run -o c && grep -qx "ctlinnd newgroup example.alias =$name actsync" actual; then
    echo 'ok 7 - allow a 497 byte alias target'
else
    echo 'not ok 7 - 497 byte alias target'
fi
echo "${name}x 10 1 y" >left
cp left right
echo "example.alias 10 1 =${name}x" >>right
if reject c; then
    echo 'ok 8 - reject a 498 byte alias target'
else
    echo 'not ok 8 - oversized target'
fi
