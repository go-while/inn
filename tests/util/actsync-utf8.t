#!/bin/sh
# UTF-8 group names, aliases, and byte-exact comparisons in the C locale.
set -eu
LC_ALL=C
export LC_ALL

absolute_path() {
    case $1 in
        /*) printf '%s\n' "$1" ;;
        *) printf '%s/%s\n' "$PWD" "$1" ;;
    esac
}

actsync=$(absolute_path "${C_TAP_BUILD:-$PWD}")/../backends/actsync
INNCONF=$(absolute_path "${C_TAP_SOURCE:-$PWD}")/data/etc/inn.conf
export INNCONF

workdir=$(mktemp -d "$(absolute_path "${TMPDIR:-/tmp}")/actsync-utf8.XXXXXX")
trap 'rm -rf "$workdir"' EXIT
cd "$workdir"
test_number=0

compare() {
    test_number=$((test_number + 1))
    description=$1
    diagnostic=$2
    shift 2
    if "$actsync" -p 0 "$@" ./left ./right >actual 2>errors &&
        diff -u expected actual &&
        { [ -z "$diagnostic" ] || grep -Fq "$diagnostic" errors; }; then
        printf 'ok %s - %s\n' "$test_number" "$description"
    else
        cat errors >&2
        printf 'not ok %s - %s\n' "$test_number" "$description"
    fi
}

echo '1..7'
: >left
cat >right <<'ACTIVE'
δοκιμή.test 0000000010 0000000001 y
test.ᾅ 0000000020 0000000002 m
test.𐐷 0000000030 0000000003 y
ACTIVE
cp right expected
compare 'accept multibyte names at the start and after a dot' '' -o aK

cat >left <<'ACTIVE'
test.café 0000000042 0000000008 y
ACTIVE
# cafe + U+0301 is canonically equivalent to café but has different bytes.
cat >right <<'ACTIVE'
test.café 0000000070 0000000007 n
test.café 0000000080 0000000006 m
ACTIVE
cat >expected <<'ACTIVE'
ctlinnd newgroup test.café n actsync
ctlinnd changegroup test.café m
ACTIVE
compare 'compare canonically equivalent names by their bytes' '' -o c

: >left
cat >right <<'ACTIVE'
test.ᾅ 0000000040 0000000004 y
alias.υτφ8 0000000050 0000000005 =test.ᾅ
alias.missing 0000000060 0000000006 =test.ᾆ
ACTIVE
head -n 2 right >expected
compare 'resolve a UTF-8 alias target without folding adjacent spellings' '' -o aK

cat >ignore <<'IGNORE'
i test.?
IGNORE
printf '%s\n' 'test.υτφ8 0000000050 0000000005 y' >expected
cat >right <<'ACTIVE'
test.ᾅ 0000000040 0000000004 y
test.υτφ8 0000000050 0000000005 y
ACTIVE
compare 'allow Unicode-aware ignore patterns on accepted names' '' -o aK -i ./ignore

printf '%s\n' 'test.safe 0000000010 0000000001 y' >expected
cp expected right
for malformed in '\0200' '\0302' '\0342\0202' '\0360\0220\0200' \
    '\0300\0257' '\0355\0240\0200' '\0364\0220\0200\0200' '\0370\0210\0200\0200\0200'; do
    printf 'test.%b 0000000020 0000000002 y\n' "$malformed" >>right
done
printf 'alias.invalid 0000000030 0000000003 =test.%b\n' '\0302' >>right
compare 'reject malformed UTF-8 in names and alias targets' \
    '<alias.invalid> from ./right is equivalenced to a bad name:' -o aK

cat >right <<'ACTIVE'
test.123 0000000010 0000000001 y
test.4é 0000000020 0000000002 y
test.+_- 0000000030 0000000003 y
test.é..more 0000000040 0000000004 y
test.é. 0000000050 0000000005 y
.test.é 0000000060 0000000006 y
test.é:bad 0000000070 0000000007 y
test.é.more 0000000080 0000000008 y
ACTIVE
sed -n '2,3p;8p' right >expected
compare 'preserve punctuation, dot and numeric-component rules' '' -o aK -d 2

sed -n '1,3p' right >expected
compare 'count hierarchy depth by ASCII dots as before' '' -o aK -g 1
