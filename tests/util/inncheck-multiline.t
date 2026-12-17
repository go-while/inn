#! /bin/sh
#
# Test suite for inncheck.
#
# Runs inncheck from the source tree on small configuration files.  The script
# is run directly, without fixscript, so the test does not depend on an
# installed INN::Config; the variables inncheck reads are set here.

count=1
printcount() {
    echo "$1 $count $2"
    count=$(expr $count + 1)
}

# runtests preserves its caller's working directory.  Normalize to the test
# build directory so that the relative paths below work.
test_root=${C_TAP_BUILD:-}
if [ -z "$test_root" ]; then
    test_root=$(dirname "$0")
    test_root=$(cd "$test_root/.." && pwd)
fi
if ! cd "$test_root"; then
    echo "Bail out! cannot change to test directory $test_root"
    exit 1
fi

inncheck="${C_TAP_SOURCE:-.}/../scripts/inncheck.in"
perl=${PERL:-perl}
if [ ! -r "$inncheck" ]; then
    echo "Bail out! cannot find inncheck"
    exit 1
fi

tmp=$(mktemp -d "${TMPDIR:-/tmp}/inncheck.XXXXXXXX") || exit 1
trap 'rm -rf "$tmp"' 0

run_inncheck() {
    "$perl" -e '
        for my $name (qw(
            active badnews newsgroups ctlfile expirectl filemode groupbaseexpiry history
            inews inewsmode innconfval innd newsfeeds newslib patharchive
            patharticles pathbin pathcontrol pathetc pathincoming pathlog
            pathoutgoing pathrun pathtmp rnews rnewsmode runasgroup runasuser
        )) {
            no strict "refs";
            ${"INN::Config::$name"} = "0";
        }
        my $script = shift;
        do $script;
        die $@ || "cannot run $script: $!\n";
    ' "$inncheck" --noperm "$1=$tmp/$1"
}

# Check the configuration file named by the first argument, read from standard
# input.  inncheck must accept it silently if the second argument is empty,
# and otherwise fail with a message containing that text after the file name.
# An optional fourth argument must also appear as a whole line of the output.
check() {
    cat >"$tmp/$1"
    output=$(run_inncheck "$1" 2>&1)
    status=$?
    if [ -z "$2" ]; then
        [ "$status" -eq 0 ] && [ -z "$output" ]
    else
        [ "$status" -ne 0 ] \
            && printf '%s\n' "$output" | grep -F "$tmp/$1$2" >/dev/null \
            && { [ -z "$4" ] \
                || printf '%s\n' "$output" | grep -Fx "$4" >/dev/null; }
    fi
    if [ $? -eq 0 ]; then
        printcount "ok" "- $3"
    else
        printcount "not ok" "- $3"
        printf '%s\n' "$output" | sed 's/^/# /'
    fi
}

# Write a storage.conf whose multi-line newsgroups value has the given length.
long_value() {
    awk -v length_wanted="$1" '
        function letters(n,    s) {
            while (length(s) < n)
                s = s "a"
            return s
        }
        BEGIN {
            print "method tradspool {"
            print "    newsgroups: \"" letters(4000)
            print letters(4000)
            print letters(length_wanted - 8002) "\""
            print "    class: 0"
            print "}"
        }'
}

echo 1..11

check innfeed.conf "" "innfeed multi-line and continued values" <<'EOF'
log-file: "first
second"
bindaddress: "192.0.2.\
1"
EOF

check innfeed.conf ":1: not a valid IPv4 address" \
    "innfeed escaped backslash does not continue a line" "1'" <<'EOF'
bindaddress: "192.0.2.\\
1"
EOF

check storage.conf "" "storage multi-line value and quote inside a word" <<'EOF'
method tradspool {
    newsgroups: "comp.*,
# not a comment,
misc.*"
    class: 0
    options: a"b
}
EOF

check storage.conf ":4: not a valid number" \
    "storage line number after a multi-line value" <<'EOF'
method tradspool {
    newsgroups: "comp.*,
misc.*"
    class: x
}
EOF

check storage.conf ':2: not a valid option name: newsgroups:"comp.*,' \
    "storage quote without space does not start a string" <<'EOF'
method tradspool {
    newsgroups:"comp.*,
misc.*"
    class: 0
}
EOF

check storage.conf ":2: not a valid boolean" \
    "storage boolean ending in a newline" <<'EOF'
method tradspool {
    exactmatch: "true
"
    class: 0
}
EOF

check storage.conf ":2: possibly malformed line" \
    "storage unterminated quoted value" <<'EOF'
method tradspool {
    newsgroups: "comp.*
    class: 0
}
EOF

long_value 8187 >"$tmp/long"
check storage.conf "" "storage quoted value fitting the buffer" <"$tmp/long"

long_value 8188 >"$tmp/long"
check storage.conf ":2: quoted value too long" \
    "storage quoted value too long for the buffer" <"$tmp/long"

long_value 8187 | sed 's/: "/:  "/' >"$tmp/long"
check storage.conf ":2: quoted value too long" \
    "storage quoted value counts whitespace before the quote" <"$tmp/long"

awk 'BEGIN {
    print "method tradspool {"
    printf "    options: "
    for (i = 0; i < 8200; i++) printf "x"
    print "\n}"
}' >"$tmp/long"
check storage.conf ":2: input line too long" \
    "overlong physical line" <"$tmp/long"
