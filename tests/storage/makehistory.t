#! /bin/sh
#
# Test suite for makehistory.

# The count starts at 1 and is updated each time ok is printed.  printcount
# takes "ok" or "not ok".
count=1
printcount() {
    echo "$1 $count $2"
    count=$(expr $count + 1)
}

# Given two files, make sure that the first file exists and that its contents
# match the contents of the second file.
compare() {
    if [ -r "$1" ] && diff "$1" "$2"; then
        printcount "ok"
    else
        printcount "not ok"
    fi
}

make_history() {
    INNCONF="$data/$work/inn.conf" INN_TESTSUITE=1 "$makehistory" -s 10 "$@"
}

# Rebuild a hisv6 database and check the tokens written to its history file.
rebuild() {
    target=$1
    shift
    if make_history "$@" && test -s "$target"; then
        awk '{ print $3 }' "$target" | sort >"$work/tokens"
        compare spool/tokens "$work/tokens"
    else
        printcount "not ok" "rebuild $target"
    fi
}

# Check the error without depending on the system's wording for errno.
check_error() {
    diagnostic=$1
    shift
    if ! make_history "$@" 2>"$work/error" \
        && grep -F "$diagnostic" "$work/error" >/dev/null; then
        printcount "ok" "$diagnostic"
    else
        printcount "not ok" "expected $diagnostic"
        cat "$work/error" >&2
    fi
}

# Find the right directory.
sm="../../frontends/sm"
makehistory="../../expire/makehistory"
dirs='../data data tests/data'
for dir in $dirs; do
    if [ -r "$dir/articles/1" ]; then
        cd "$dir" || exit 1
        break
    fi
done
if [ ! -x "$sm" ]; then
    echo "Could not find sm" >&2
    exit 1
fi
if [ ! -x "$makehistory" ]; then
    echo "Could not find makehistory" >&2
    exit 1
fi

# Point sm at the appropriate inn.conf file and create our required directory
# structure.
INNCONF=etc/inn.conf
export INNCONF
mkdir -p spool

# Print out the number of tests
echo 18

# First, store the articles.
$sm -s <articles/1 >spool/tokens
$sm -s <articles/2 >>spool/tokens
$sm -s <articles/3 >>spool/tokens
$sm -s <articles/4 >>spool/tokens
sort <spool/tokens >spool/tokens.new
mv spool/tokens.new spool/tokens

# makehistory changes directory before opening the spool. Give it absolute
# paths to the fixtures and keep the rebuilt history separate from them.
data=$(pwd)
work=$(mktemp -d makehistory.XXXXXXXX) || exit 1
trap 'rm -rf "$work"' 0
mkdir "$work/other" || exit 1
sed -e '/^pathnews:/d' -e '/^patharticles:/d' etc/inn.conf >"$work/inn.conf"
cat >>"$work/inn.conf" <<EOF
pathnews: "$data"
patharticles: "$data/spool"
pathhistory: "$data/$work"
EOF
# A directory in place of the database makes opening it fail even as root.
mkdir "$work/history" || exit 1
check_error "cannot open $data/$work/history"
check_error "can't fopen history $data/$work/other " -f "$data/$work/other"
rmdir "$work/history" || exit 1
check_error "history path '$work/other/' has no filename" -f "$work/other/"
check_error "history path '' has no filename" -f ''
rebuild "$work/history"
rebuild "$work/alternate" -f alternate
rebuild "$work/other/relative" -f "$work/other/relative"
rebuild "$work/other/absolute" -f "$data/$work/other/absolute"

# Run makehistory on the spool to generate only the overview information and
# make sure the correct number of lines were generated.
$makehistory -x -O -S | sort >spool/overview
lines=$(wc -l spool/overview | sed -e 's/^ *//' -e 's/ .*//')
if [ "$lines" = 4 ]; then
    printcount "ok"
else
    printcount "not ok"
fi

# Check the tokens to be sure they're correct.
sed 's/ .*//' spool/overview | sort >spool/tokens-test
compare spool/tokens-test spool/tokens

# Compare the overview data and make sure that it's correct.  We trim off the
# arrival date since we can't really check it, but we leave the expires time.
sed 's/^[^ ]* [^ ]* //' <spool/overview >spool/stripped
compare spool/stripped overview/1-4

# Done with the first test.  Clean up.
rm -rf spool

# Now, we're going to build a tradspool spool containing articles without Xref
# headers except for crossposted messages and then test building overview for
# that, simulating importing an old INN spool.
mkdir -p spool/example/config
mkdir -p spool/example/test
sed '/^Xref:.*/d' articles/1 >spool/example/test/1
sed '/^Xref:.*/d' articles/2 >spool/example/config/1
sed '/^Xref:.*/d' articles/4 >spool/example/test/3
cp articles/3 spool/example/test/2
ln -s ../test/2 spool/example/config/2
# An article number that cannot be represented in a tradspool token must be
# skipped without stopping the scan of the remaining spool.
sed -e '/^Xref:.*/d' -e 's/<example-1@/<example-too-large@/' articles/1 \
    >spool/example/test/4294967297

# Run makehistory on the spool to generate only the overview information and
# make sure the correct number of lines were generated.
touch spool/tradspool.map
$makehistory -x -O -S | sort >spool/overview
lines=$(wc -l spool/overview | sed -e 's/^ *//' -e 's/ .*//')
if [ "$lines" = 4 ]; then
    printcount "ok"
else
    printcount "not ok"
fi

# Compare the overview data and make sure that it's correct.  We trim off the
# arrival date since we can't really check it, but we leave the expires time.
sed -e 's/^[^ ]* [^ ]* //' -e 's/Xref: [^ ]*/Xref:/' spool/overview \
    >spool/stripped
compare spool/stripped overview/1-4stripped

# Done.  Clean up.
rm -rf spool

# Check class selection from Expires, both on receipt and during a rebuild.
mkdir -p spool/policy
cat etc/inn.conf >spool/policy/inn.conf
echo 'pathetc: spool/policy' >>spool/policy/inn.conf
INNCONF=spool/policy/inn.conf
cat >spool/policy/storage.conf <<'EOF'
method tradspool {
    newsgroups: *
    class: 1
    expires: 1d,3d
}
method tradspool {
    newsgroups: *
    class: 2
    expires: 0s,1d
}
method tradspool {
    newsgroups: *
    class: 3
    expires: 3d
}
EOF

# The second byte of a token is the storage class.
checkclass() {
    case "$1" in
        @??"$2"*@) printcount "ok" ;;
        *) printcount "not ok" ; echo "# expected class $2, got $1" ;;
    esac
}

expires_article() {
    LC_ALL=C perl -MPOSIX=strftime -e '
        print "Expires: ", strftime("%a, %d %b %Y %H:%M:%S +0000",
                                    gmtime(time + shift)), "\n";
    ' -- "$1"
    cat articles/1
}

checkclass "$($sm -s <articles/1)" 02
rm -f spool/example/test/1
checkclass "$(expires_article 432000 | $sm -s)" 03
rm -f spool/example/test/1
checkclass "$(expires_article 172800 | $sm -s)" 01
rm -f spool/example/test/1

# Model a spool file received four days ago that expired two days ago.
# Its original two-day lifetime still selects class 1 during makehistory.
checkclass "$(expires_article -172800 | $sm -s)" 02
perl -e '$t = time - 345600; utime($t, $t, @ARGV) == 1 or die $!' \
    spool/example/test/1
rebuilt=$($makehistory -x -O -S | sed -n 's/ .*//p')
checkclass "$rebuilt" 01

rm -rf spool
