#!/bin/sh
# runs source-based code coverage for the host test suites

# Sort, compare, and match bytes, and keep tool messages untranslated,
# whatever the caller's locale.
LC_ALL=C
export LC_ALL

set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$script_dir"

usage() {
    cat >&2 <<'EOF'
usage: coverage.sh [-v|--verbose] [--min=PCT] [manifest...]

Runs the host test suites with clang coverage instrumentation and reports
source-based line coverage for the project tree. Requires configure
--coverage --host --compiler clang++ and the llvm-cov/llvm-profdata tools.

Exit statuses: 0 success, 64 usage error, 65 missing tool or configuration,
66 coverage below --min, or the test tool's failure status.
EOF
    exit 64
}

help() {
    cat <<'EOF'
usage: coverage.sh [-v|--verbose] [--min=PCT] [manifest...]

Runs the host test suites with clang coverage instrumentation and reports
source-based line coverage for the project tree. Requires configure
--coverage --host --compiler clang++ and the llvm-cov/llvm-profdata tools.

  --min=PCT   exit 66 if aggregate line coverage over production sources
              is below PCT (integer 0..100)
  -v          pass --verbose to the test tool
  --help      print this help and exit
EOF
    exit 0
}

verbose=false
min_pct=""
targets=""
for arg in "$@"; do
    case "$arg" in
        -v|--verbose) verbose=true ;;
        --min=*)
            min_pct=${arg#--min=}
            case "$min_pct" in
                ''|*[!0-9]*) echo "coverage: --min=PCT must be an integer percentage" >&2; usage ;;
            esac
            if [ "$min_pct" -gt 100 ]; then
                echo "coverage: --min must be between 0 and 100" >&2; usage
            fi
            ;;
        --min) echo "usage: --min=PCT" >&2; usage ;;
        -h|--help) help ;;
        --host) : ;;
        --target) echo "coverage: coverage is a host-lane tool; --target is not supported" >&2; exit 64 ;;
        -*) echo "coverage: unknown option: $arg" >&2; usage ;;
        *) targets="${targets:+$targets }$arg" ;;
    esac
done

# Out/bin/test is installed by build.sh. Deliberately not built here: a
# missing tool is a real error rather than a silent rebuild.
if [ ! -x "out/bin/test" ]; then
    echo "coverage: out/bin/test not found; run ./bootstrap.sh && ./build.sh first" >&2
    exit 65
fi

if [ ! -f "out/config.mdy" ]; then
    echo "coverage: out/config.mdy not found; run ./configure --host --compiler clang++ --coverage first" >&2
    exit 65
fi

if ! grep -q -- '-fprofile-instr-generate' out/config.mdy; then
    echo "coverage: host-compile-flags carries no coverage instrumentation" >&2
    echo "coverage: run ./configure --host --compiler clang++ --coverage first" >&2
    exit 65
fi

find_tool() {
    for candidate in "$@"; do
        rest="${PATH:-}:"
        while [ -n "$rest" ]; do
            dir=${rest%%:*}
            rest=${rest#*:}
            [ -n "$dir" ] || dir=.
            if [ -f "$dir/$candidate" ] && [ -x "$dir/$candidate" ]; then
                printf '%s\n' "$candidate"
                return 0
            fi
        done
    done
    return 1
}

profdata_tool=""
profdata_tool=$(find_tool llvm-profdata-21 llvm-profdata) || profdata_tool=""
cov_tool=""
cov_tool=$(find_tool llvm-cov-21 llvm-cov) || cov_tool=""
if [ -z "$profdata_tool" ] || [ -z "$cov_tool" ]; then
    echo "coverage: llvm-profdata and llvm-cov are required to merge and report coverage" >&2
    exit 65
fi

suite_list="
tests/mm/build/
tests/mm/configure/
tests/mm/debug/
tests/mm/display/
tests/mm/epaper/
tests/mm/fonts/
tests/mm/gfx/
tests/mm/camera/preview/
tests/mm/flash/
tests/mm/mcu/
tests/mm/audio/
tests/mm/audio/es8311/
tests/mm/mdy/
tests/mm/parse/
tests/mm/shell/
tests/mm/shell/full/
tests/mm/shell/posix/
tests/mm/shell/mcu/
tests/mm/stdio/
tests/mm/terminal/
tests/mm/model/
tests/mm/run/
tests/mm/touch/
tests/mm/touch/cst816/
tests/mm/imu/
tests/mm/ino/
tests/mm/sketch/
tests/mm/json/
tests/mm/lcd/
tests/mm/led/
tests/mm/fs/
tests/mm/sdcard/
tests/mm/rtc/
tests/mm/usb/
tests/basic/runtime/
tests/basic/basic/
tests/basic/time/
tests/basic/stdio/
tests/basic/files/
tests/basic/console/
tests/basic/array/
tests/basic/list/
tests/basic/math/
libraries/demo/test/
libraries/c-demo/test/
tests/boards/rp2350_touch_lcd_28/
tests/target/board/
tests/target/mcu-provider/
tests/target/rp2040/
tests/target/rp2350/
"

Linux_suites="
tests/mm/linux/
tests/basic/stdio-linux/
"

case "$(uname -s)" in
    Darwin|MSYS*|MINGW*|CYGWIN*) skip_linux=true ;;
    *) skip_linux=false ;;
esac

if [ -n "$targets" ]; then
    suite_list="$targets"
    skip_linux=true
fi

mkdir -p out-host/coverage

pass=0
skipped=0
report_files=""
run_profraws=""

for suite in $suite_list; do
    [ -n "$suite" ] || continue
    case "$suite" in
        */mm.mdy) suite=${suite%mm.mdy} ;;
    esac
    if [ "$skip_linux" = true ]; then
        case "$suite" in
            tests/mm/linux/|tests/basic/stdio-linux/) continue ;;
        esac
    fi
    if [ ! -f "$suite/mm.mdy" ]; then
        echo "coverage: missing manifest: $suite/mm.mdy" >&2
        exit 64
    fi
    name=$(sed -n 's/^name: //p' "$suite/mm.mdy" | head -1)
    key=$(printf '%s' "$suite" | tr '/' '-')
    profraw="out-host/coverage/$key.profraw"
    rm -f "$profraw"
    if [ "$verbose" = true ]; then
        status=0
        LLVM_PROFILE_FILE="$PWD/$profraw" out/bin/test -v "$suite" || status=$?
    else
        status=0
        LLVM_PROFILE_FILE="$PWD/$profraw" out/bin/test "$suite" || status=$?
    fi
    if [ "$status" -eq 77 ]; then
        skipped=$((skipped + 1))
        echo "skip: $suite (unavailable in the host lane)"
        continue
    fi
    if [ "$status" -ne 0 ]; then
        echo "coverage: suite $suite failed with status $status" >&2
        exit "$status"
    fi
    if [ ! -f "$profraw" ]; then
        echo "coverage: suite $suite produced no coverage data" >&2
        echo "coverage: check that the test tool rebuilt the binary with the coverage config" >&2
        exit 65
    fi
    binary="out-host/tests/$name/$name"
    if [ ! -x "$binary" ]; then
        echo "coverage: expected test binary missing: $binary" >&2
        exit 65
    fi
    suite_merged="out-host/coverage/$key.profdata"
    rm -f "$suite_merged"
    if ! "$profdata_tool" merge "$profraw" -o "$suite_merged"; then
        echo "coverage: $profdata_tool could not merge $profraw" >&2
        exit 65
    fi
    report="out-host/coverage/$key.txt"
    rm -f "$report"
    if ! "$cov_tool" report --summary-only -instr-profile "$suite_merged" "$binary" > "$report"; then
        echo "coverage: $cov_tool could not report $suite" >&2
        exit 65
    fi
    report_files="$report_files $report"
    run_profraws="$run_profraws $profraw"
    pass=$((pass + 1))
    echo "coverage: $suite"
done

if [ "$pass" -eq 0 ]; then
    echo "coverage: no suites ran" >&2
    exit 65
fi

$profdata_tool merge $run_profraws -o out-host/coverage/merged.profdata

# Per-suite reports are printed verbatim; the aggregate is computed over
# production sources (test suites and the test harness excluded), counting
# each file once with the union of coverage across suites.
summary="out-host/coverage/summary.txt"
clean_reports="out-host/coverage/.reports.tmp"
raw_rows="out-host/coverage/.raw.tmp"
sorted_rows="out-host/coverage/.rows.tmp"

sed '/^[[:space:]]*$/d' $report_files > "$clean_reports"
: > "$raw_rows"
while read -r filename c2 c3 c4 c5 c6 c7 lines missed rest; do
    case "$filename" in
        ''|Filename|TOTAL|-*|tests/*|modules/mm/test/*) continue ;;
    esac
    case "$lines" in
        ''|*[!0-9]*) continue ;;
    esac
    case "$missed" in
        ''|*[!0-9]*) continue ;;
    esac
    printf '%s %s %s\n' "$filename" "$lines" "$((lines - missed))"
done < "$clean_reports" > "$raw_rows"
sort -k1,1 "$raw_rows" > "$sorted_rows"
rm -f "$clean_reports" "$raw_rows"

total_lines=0
total_covered=0
file_count=0
cur_file=""
cur_lines=0
cur_covered=0

if [ -s "$sorted_rows" ]; then
    while read -r file lines covered; do
        if [ "$file" = "$cur_file" ]; then
            if [ "$lines" -gt "$cur_lines" ]; then
                cur_lines=$lines
            fi
            if [ "$covered" -gt "$cur_covered" ]; then
                cur_covered=$covered
            fi
        else
            if [ -n "$cur_file" ]; then
                total_lines=$((total_lines + cur_lines))
                total_covered=$((total_covered + cur_covered))
                file_count=$((file_count + 1))
            fi
            cur_file=$file
            cur_lines=$lines
            cur_covered=$covered
        fi
    done < "$sorted_rows"
    if [ -n "$cur_file" ]; then
        total_lines=$((total_lines + cur_lines))
        total_covered=$((total_covered + cur_covered))
        file_count=$((file_count + 1))
    fi
fi
rm -f "$sorted_rows"

scaled=0
aggregate_pct="0.00"
if [ "$total_lines" -eq 0 ]; then
    aggregate="0.00% (0/0 lines)"
else
    scaled=$(((20000 * total_covered + total_lines) / (2 * total_lines)))
    pct_whole=$((scaled / 100))
    pct_frac=$((scaled % 100))
    if [ "$pct_frac" -lt 10 ]; then
        aggregate_pct="${pct_whole}.0${pct_frac}"
    else
        aggregate_pct="${pct_whole}.${pct_frac}"
    fi
    aggregate="${aggregate_pct}% (${total_covered}/${total_lines} lines)
production files: ${file_count}"
fi

{
    echo "modules.cpp coverage report"
    echo "  suites run          $pass"
    echo "  suites skipped      $skipped (unavailable in the host lane)"
    echo
    for report in $report_files; do
        echo "[suite] $(basename "$report" .txt)"
        cat "$report"
        echo
    done
    echo "Aggregate (production sources, union over suites)"
    echo
    echo "$aggregate"
} > "$summary"

printf 'coverage: %s\n' "$aggregate"

if [ -n "$min_pct" ]; then
    if [ "$scaled" -lt $((min_pct * 100)) ]; then
        echo "coverage: aggregate $aggregate_pct% is below --min=$min_pct" >&2
        exit 66
    fi
fi

echo "coverage: summary written to $summary"
