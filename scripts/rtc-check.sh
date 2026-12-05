#!/bin/sh
# Host-side check of a guest clock reading (plan-wasi-target step 6).
#
# Samples the host's UTC clock immediately before and after running
# apps/rtc-smoke on the lane named by the argument, and requires the guest's
# reading to lie between the samples, allowing one second either side for the
# whole-second resolution of all three. It also requires the guest's weekday
# to match the host's for that instant, the reading to be trusted, and the
# write to answer unsupported. The application must already be built.
#
# Usage: scripts/rtc-check.sh [--host | --target]
#
# Pawel Wodnicki (C) 2026
# 32bitmicro LLC (C) 2026
set -u

name=rtc-check
script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$script_dir/.."
lane=${1:---target}

before=$(date -u +%s)
line=$(timeout 30 out/bin/run "$lane" apps/rtc-smoke)
status=$?
after=$(date -u +%s)
echo "$name: $line"
if [ "$status" -ne 0 ]; then
    echo "$name: rtc-smoke exited $status" >&2
    exit 1
fi

# rtc: YYYY-MM-DD HH:MM:SS weekday W trusted yes write unsupported
set -- $line
if [ "$#" -ne 9 ] || [ "$1" != "rtc:" ] || [ "$4" != weekday ] || [ "$6" != trusted ] ||
   [ "$8" != write ]; then
    echo "$name: unexpected line: $line" >&2
    exit 1
fi
guest=$(date -u -d "$2 $3" +%s) || { echo "$name: not a time: $2 $3" >&2; exit 1; }
host_weekday=$(date -u -d "@$guest" +%w)

failures=0
if [ "$guest" -lt $((before - 1)) ] || [ "$guest" -gt $((after + 1)) ]; then
    echo "$name: FAIL guest $guest is outside the host samples [$before, $after]"
    failures=$((failures + 1))
else
    echo "$name: ok   guest $guest within host samples [$before, $after]"
fi
if [ "$5" != "$host_weekday" ]; then
    echo "$name: FAIL weekday $5, host says $host_weekday"
    failures=$((failures + 1))
else
    echo "$name: ok   weekday $5 matches the host"
fi
if [ "$7" != yes ]; then
    echo "$name: FAIL the reading is not trusted"
    failures=$((failures + 1))
else
    echo "$name: ok   trusted"
fi
if [ "$9" != unsupported ]; then
    echo "$name: FAIL write answered $9, not unsupported"
    failures=$((failures + 1))
else
    echo "$name: ok   setting the clock is unsupported"
fi
[ "$failures" -eq 0 ] || exit 1
echo "$name: all checks passed"
