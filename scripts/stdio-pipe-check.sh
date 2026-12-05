#!/bin/sh
# Host-driven console checks over real pipes (plan-wasi-target step 6).
#
# Runs apps/stdio-pipe and apps/stdio-smoke through out/bin/run on the lane
# named by the argument (for example --target), with the host owning both ends of the
# guest's standard input and output, and checks what came out:
#
#   idle pipe        a writer pauses longer than basic.stdio's input wait: the
#                    reader reports idle, keeps the partial token, and ends
#   fragments        a token in fragments with short pauses arrives whole,
#                    with no idle in between
#   final token      the writer sends its last token and closes before the
#                    reader polls: the token, then the end
#   full output      a reader that does not read for a while: every byte
#                    arrives, within a deadline
#   closed consumer  a reader that goes away: lost output, and it stays lost
#   stdio-smoke      the smoke's payload arrives, so a console that writes
#                    nothing cannot pass on its exit status
#
# Every run has a deadline; a run that exceeds it fails the check rather than
# hanging the caller. Both applications must already be built for the lane.
#
# Usage: scripts/stdio-pipe-check.sh [--host | --target]
#
# Pawel Wodnicki (C) 2026
# 32bitmicro LLC (C) 2026
set -u

name=stdio-pipe-check
script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$script_dir/.."

lane=${1:---target}
work=$(mktemp -d "${TMPDIR:-/tmp}/$name.XXXXXX")
trap 'rm -rf "$work"' EXIT INT TERM
failures=0

fail() {
    echo "  FAIL $1"
    if [ -f "$work/out" ]; then sed 's/^/    | /' "$work/out" | head -20; fi
    failures=$((failures + 1))
}
pass() { echo "  ok   $1"; }

# expect_output LABEL EXPECTED: the guest's output, idle lines removed unless
# the expected text has them, must be exactly EXPECTED.
expect_lines() {
    if printf '%s\n' "$2" | cmp -s - "$work/lines"; then pass "$1"; else fail "$1"; fi
}

tokens() {
    timeout "$1" out/bin/run "$lane" apps/stdio-pipe -- tokens >"$work/out" 2>"$work/err"
}

echo "$name: lane $lane"

echo "-- idle pipe: a pause longer than the input wait"
{ printf '12'; sleep 1.6; printf '34 5'; sleep 0.2; } | tokens 20
status=$?
grep -v '^idle$' "$work/out" >"$work/lines"
idles=$(grep -c '^idle$' "$work/out")
if [ "$status" -eq 0 ] && [ "$idles" -ge 1 ]; then
    expect_lines "an idle read is reported and the partial token survives" \
        "token:1234
token:5
end"
else
    fail "an idle read is reported and the partial token survives (status $status, idle $idles)"
fi

echo "-- fragments: pauses shorter than the input wait"
{ printf 'ab'; sleep 0.2; printf 'cd '; sleep 0.2; printf 'ef'; } | tokens 20
status=$?
cp "$work/out" "$work/lines"
if [ "$status" -eq 0 ]; then
    expect_lines "fragments arrive whole, with no idle read" \
        "token:abcd
token:ef
end"
else
    fail "fragments arrive whole (status $status)"
fi

echo "-- final token: the writer closes before the reader polls"
printf 'last' | tokens 20
status=$?
cp "$work/out" "$work/lines"
if [ "$status" -eq 0 ]; then
    expect_lines "the final token is read, then the end" \
        "token:last
end"
else
    fail "the final token is read, then the end (status $status)"
fi

echo "-- full output: a reader that waits before reading"
bytes=4000000
start=$(date +%s)
timeout 60 out/bin/run "$lane" apps/stdio-pipe -- flood "$bytes" 2>"$work/err" |
    { sleep 2; wc -c; } >"$work/count"
end=$(date +%s)
count=$(tr -d ' ' <"$work/count")
if [ "$count" = "$bytes" ] && [ $((end - start)) -lt 60 ]; then
    pass "all $bytes bytes arrive in $((end - start)) s, within the 60 s deadline"
else
    fail "all $bytes bytes arrive (got '$count' in $((end - start)) s)"
fi

echo "-- closed consumer: the reader goes away"
timeout 60 sh -c "out/bin/run $lane apps/stdio-pipe -- flood $bytes 2>\"$work/err\"; echo \$? >\"$work/status\"" |
    head -c 100 >/dev/null
status=$(cat "$work/status" 2>/dev/null || echo missing)
if [ "$status" = 74 ]; then
    pass "lost output is TransportError, and stays lost (exit 74)"
else
    fail "lost output is TransportError, and stays lost (exit $status)"
fi

echo "-- stdio-smoke: the payload arrives"
timeout 20 out/bin/run "$lane" apps/stdio-smoke >"$work/out" 2>"$work/err"
status=$?
cp "$work/out" "$work/lines"
if [ "$status" -eq 0 ]; then
    expect_lines "the smoke's message is delivered" "modules.cpp mm.stdio over USB CDC"
else
    fail "the smoke's message is delivered (status $status)"
fi

echo
if [ "$failures" -ne 0 ]; then
    echo "$name: $failures check(s) failed"
    exit 1
fi
echo "$name: all checks passed"
