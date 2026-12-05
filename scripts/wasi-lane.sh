#!/bin/sh
# The WASI command lane gate (plan-wasi-target steps 7 and 8), shared by
# test-wasm32-wasip1.sh and test-wasm32-wasip2.sh.
#
# Usage: scripts/wasi-lane.sh wasm32-wasip1|wasm32-wasip2 [debug] [release]
#
# For each build named on the command line (debug and release when none is),
# configure the lane with its SDK (wasi-p1 or wasi-p2) and the Wasmtime
# runner, then:
#
#   - build and run the command smokes: target-smoke-any with and without a
#     private volume, stdio-smoke and the host pipe checks, rtc-smoke against
#     host clock samples, fs-smoke ungranted (the skip) and granted (a
#     positive pass count and no failure);
#   - run the lane's suites -- parse, json (fixture:), mdy (scratch:), the
#     WASI provider suites, and the applicable tests/basic suites, which use
#     both the real providers and stand-ins -- and compare each suite's case
#     count with the expected inventory below;
#   - require apps/mcu-blink to be unavailable (77) before compilation;
#   - run the exit matrix against the repository-built apps/exit-status and
#     compare it with the lane's documented mapping;
#   - audit every image the run built. Preview 1, with MM_WABT: the core
#     module validates, imports from wasi_snapshot_preview1 alone, and its
#     features are recorded -- production images must not use exception
#     handling, test images must. Preview 2, with MM_WASM_TOOLS: the
#     component validates, imports only wasi: interfaces, and exports exactly
#     wasi:cli/run.
#
# Every check is recorded and the run continues past a failure, so one report
# shows them all. Expected outcomes, skips, and launcher failures (a runner or
# tool that could not start, 127) are reported apart from failed checks.
#
# Environment:
#   MM_WASI_SDK     the wasi-sdk directory (required; its name encodes the host)
#   WASMTIME        the runner (default: wasmtime on PATH, then
#                   $HOME/.wasmtime/bin/wasmtime)
#   MM_WABT         optional WABT bin directory (wasm-validate, wasm-objdump),
#                   for the Preview 1 audit
#   MM_WASM_TOOLS   optional directory holding wasm-tools, for the Preview 2
#                   audit
#   MM_WASI_REPORT  optional directory: report-LANE-BUILD.txt is written there with
#                   the tool identities, effective flags and stack sizes, image
#                   digests and audit, grants, and every outcome
#
# The SDK's bin directory and Wasmtime's are appended to PATH, never
# prepended: the SDK also ships a plain clang++ that must not shadow the host
# compiler. The caller's out/config.mdy is restored when the script exits,
# whether it passes or fails. The native tools must already be built
# (./bootstrap.sh and ./build.sh).
#
# Pawel Wodnicki (C) 2026
# 32bitmicro LLC (C) 2026
set -u

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$script_dir/.."

target=${1:-}
case "$target" in
    wasm32-wasip1) sdk=wasi-p1 ;;
    wasm32-wasip2) sdk=wasi-p2 ;;
    *) echo "usage: scripts/wasi-lane.sh wasm32-wasip1|wasm32-wasip2 [debug] [release]" >&2
       exit 64 ;;
esac
shift
test_name=test-$target

if [ -z "${MM_WASI_SDK:-}" ]; then
    echo "$test_name: MM_WASI_SDK is not set; point it at a wasi-sdk directory" >&2
    exit 65
fi
if [ ! -x "$MM_WASI_SDK/bin/$target-clang++" ]; then
    echo "$test_name: no $target-clang++ in $MM_WASI_SDK/bin" >&2
    exit 65
fi
mm_wasi_sdk=$(CDPATH= cd -- "$MM_WASI_SDK" && pwd)

if [ -n "${WASMTIME:-}" ]; then
    wasmtime_dir=$(CDPATH= cd -- "$(dirname -- "$WASMTIME")" && pwd)
elif command -v wasmtime >/dev/null 2>&1; then
    wasmtime_dir=$(dirname -- "$(command -v wasmtime)")
elif [ -x "$HOME/.wasmtime/bin/wasmtime" ]; then
    wasmtime_dir=$HOME/.wasmtime/bin
else
    echo "$test_name: wasmtime not found; set WASMTIME" >&2
    exit 65
fi
PATH="$PATH:$mm_wasi_sdk/bin:$wasmtime_dir"
export PATH

wabt=""
if [ -n "${MM_WABT:-}" ]; then
    if [ ! -x "$MM_WABT/wasm-validate" ] || [ ! -x "$MM_WABT/wasm-objdump" ]; then
        echo "$test_name: MM_WABT has no wasm-validate and wasm-objdump: $MM_WABT" >&2
        exit 65
    fi
    wabt=$(CDPATH= cd -- "$MM_WABT" && pwd)
fi
wasm_tools=""
if [ -n "${MM_WASM_TOOLS:-}" ]; then
    if [ ! -x "$MM_WASM_TOOLS/wasm-tools" ]; then
        echo "$test_name: no wasm-tools in MM_WASM_TOOLS: $MM_WASM_TOOLS" >&2
        exit 65
    fi
    wasm_tools=$(CDPATH= cd -- "$MM_WASM_TOOLS" && pwd)/wasm-tools
fi

if [ ! -x out/bin/configure ] || [ ! -x out/bin/build ] || [ ! -x out/bin/test ] ||
   [ ! -x out/bin/run ]; then
    echo "$test_name: native tools not found; run ./bootstrap.sh && ./build.sh first" >&2
    exit 65
fi

builds=${*:-debug release}
for build in $builds; do
    case "$build" in
        debug|release) ;;
        *) echo "usage: scripts/wasi-lane.sh $target [debug] [release]" >&2; exit 64 ;;
    esac
done

work=$(mktemp -d "${TMPDIR:-/tmp}/$test_name.XXXXXX")
saved=""
if [ -f out/config.mdy ]; then
    saved="$work/config.mdy"
    cp out/config.mdy "$saved"
fi
restore() {
    if [ -n "$saved" ]; then cp "$saved" out/config.mdy; else rm -f out/config.mdy; fi
    rm -rf "$work"
}
trap restore EXIT INT TERM

lane=out-target-$target

# The expected case inventory of every suite the lane runs: a suite that
# loses or gains a case fails the gate until this table is updated with it.
expected_cases() {
    case "$1" in
        tests/mm/parse) echo 132 ;;
        tests/mm/json) echo 39 ;;
        tests/mm/mdy) echo 47 ;;
        tests/wasi/fs) echo 9 ;;
        tests/wasi/fs-ungranted) echo 1 ;;
        tests/wasi/rtc) echo 3 ;;
        tests/basic/runtime) echo 8 ;;
        tests/basic/basic) echo 13 ;;
        tests/basic/time) echo 13 ;;
        tests/basic/stdio) echo 46 ;;
        tests/basic/files) echo 23 ;;
        tests/basic/console) echo 23 ;;
        tests/basic/array) echo 10 ;;
        tests/basic/list) echo 12 ;;
        tests/basic/math) echo 7 ;;
        *) echo unknown ;;
    esac
}
suites="tests/mm/parse tests/mm/json tests/mm/mdy tests/wasi/fs tests/wasi/fs-ungranted
tests/wasi/rtc tests/basic/runtime tests/basic/basic tests/basic/time tests/basic/stdio
tests/basic/files tests/basic/console tests/basic/array tests/basic/list tests/basic/math"
apps="target-smoke-any stdio-pipe stdio-smoke fs-smoke rtc-smoke exit-status"

# What each run is granted (plan step 4): nothing unless its manifest or
# command line declares it.
grants() {
    case "$1" in
        tests/mm/json) echo "fixture tests/mm/json/fixtures at ." ;;
        tests/mm/mdy) echo "scratch /tmp" ;;
        tests/wasi/fs) echo "fixture tests/wasi/fs/fixtures at ." ;;
        *) echo "none" ;;
    esac
}

failures=0
report=""

# record STATE TEXT: STATE is pass, fail, expected, skip, or launcher.
record() {
    printf '  %-8s %s\n' "$1" "$2"
    printf '%-8s %s\n' "$1" "$2" >>"$report"
    if [ "$1" = fail ] || [ "$1" = launcher ]; then failures=$((failures + 1)); fi
}

# step LABEL COMMAND...: run a step, keep its output, record its outcome.
step() {
    label=$1
    shift
    "$@" >"$work/step.log" 2>&1
    status=$?
    if [ "$status" -eq 0 ]; then
        record pass "$label"
    elif [ "$status" -eq 127 ]; then
        record launcher "$label (exit 127)"
        sed 's/^/           | /' "$work/step.log" | tail -15
    else
        record fail "$label (exit $status)"
        sed 's/^/           | /' "$work/step.log" | tail -15
    fi
    return "$status"
}

run_suite() {
    suite=$1
    out/bin/test --target "$suite" >"$work/suite.log" 2>&1
    status=$?
    summary=$(grep -E '^(OK|FAILED) \(' "$work/suite.log" | tail -1)
    expected=$(expected_cases "$suite")
    total=$(printf '%s\n' "$summary" | sed -n 's/^[A-Z]* ([0-9]*\/\([0-9]*\) failed.*/\1/p')
    if [ "$status" -eq 127 ]; then
        record launcher "$suite: the runner could not start"
    elif [ "$status" -ne 0 ]; then
        record fail "$suite: exit $status, $summary"
        grep '\[fail\]' "$work/suite.log" | sed 's/^/           | /' | head -10
    elif [ "$total" != "$expected" ]; then
        record fail "$suite: $total cases, the inventory expects $expected"
    else
        record pass "$suite: $summary [grants: $(grants "$suite")]"
    fi
    if printf '%s\n' "$summary" | grep -q 'expected)'; then
        record expected "$suite: $(printf '%s\n' "$summary" | sed 's/.*, \([0-9]* expected\)).*/\1/')"
    fi
}

# The exit status Wasmtime reports for status N (measured by
# scripts/wasi-probe.sh). A Preview 1 command, by return from main and by
# std::_Exit alike, preserves 0 to 125 and reports 126 and above as 1. A
# Preview 2 command reports every nonzero return as 1, and std::_Exit
# preserves 0 to 255.
expected_exit() {
    mode=$1
    code=$2
    if [ "$target" = wasm32-wasip2 ]; then
        if [ "$mode" = exit ] || [ "$code" -eq 0 ]; then echo "$code"; else echo 1; fi
    elif [ "$code" -le 125 ]; then
        echo "$code"
    else
        echo 1
    fi
}

audit_image() {
    image=$1
    kind=$2
    [ -f "$image" ] || return 0
    digest=$(sha256sum "$image" | cut -d' ' -f1)
    echo "image    $image sha256 $digest" >>"$report"
    if [ "$target" = wasm32-wasip2 ]; then
        audit_component "$image"
        return 0
    fi
    [ -n "$wabt" ] || return 0
    if ! "$wabt/wasm-validate" "$image" >"$work/validate.log" 2>&1; then
        record fail "$image does not validate"
        return 0
    fi
    "$wabt/wasm-objdump" -x -j Import "$image" >"$work/imports.log" 2>&1
    foreign=$(grep -E '^ - ' "$work/imports.log" | sed -n 's/.* <- \([^.]*\)\..*/\1/p' |
        sort -u | grep -vx wasi_snapshot_preview1)
    "$wabt/wasm-objdump" -x -j target_features "$image" >"$work/features.log" 2>&1
    features=$(sed -n 's/^  - \[+\] //p' "$work/features.log" | tr '\n' ' ')
    echo "features $image: ${features:-none}" >>"$report"
    if [ -n "$foreign" ]; then
        record fail "$image imports from $foreign"
    elif [ "$kind" = production ] && printf '%s\n' "$features" | grep -q exception-handling; then
        record fail "$image: a production image uses exception handling"
    elif [ "$kind" = test ] && ! printf '%s\n' "$features" | grep -q exception-handling; then
        record fail "$image: a test image does not use the exception-handling proposal"
    else
        record pass "$image validates; imports wasi_snapshot_preview1 only"
    fi
}

# A Preview 2 image is a component: it validates, imports nothing but wasi:
# interfaces, and exports exactly the command world's wasi:cli/run.
audit_component() {
    image=$1
    [ -n "$wasm_tools" ] || return 0
    if ! "$wasm_tools" validate "$image" >"$work/validate.log" 2>&1; then
        record fail "$image is not a valid component"
        return 0
    fi
    "$wasm_tools" component wit "$image" >"$work/wit.log" 2>&1
    sed -n '/^world root {/,/^}/p' "$work/wit.log" >"$work/world.log"
    imports=$(sed -n 's/^ *import \([^;]*\);/\1/p' "$work/world.log")
    exports=$(sed -n 's/^ *export \([^;]*\);/\1/p' "$work/world.log")
    echo "world    $image imports: $(printf '%s ' $imports)" >>"$report"
    echo "world    $image exports: $(printf '%s ' $exports)" >>"$report"
    foreign=$(printf '%s\n' $imports | grep . | grep -v '^wasi:' | tr '\n' ' ')
    if [ -n "$foreign" ]; then
        record fail "$image imports $foreign"
    elif [ "$(printf '%s\n' $exports | grep -c .)" -ne 1 ] ||
         ! printf '%s\n' $exports | grep -q '^wasi:cli/run@'; then
        record fail "$image exports $(printf '%s ' $exports), not exactly wasi:cli/run"
    else
        record pass "$image is a valid component; wasi: imports, exports wasi:cli/run"
    fi
}

echo "$test_name: SDK $mm_wasi_sdk"
echo "$test_name: $(wasmtime --version)"

for build in $builds; do
    echo
    echo "== $build"
    if [ -n "${MM_WASI_REPORT:-}" ]; then
        mkdir -p "$MM_WASI_REPORT"
        report="$MM_WASI_REPORT/report-$target-$build.txt"
    else
        report="$work/report-$target-$build.txt"
    fi
    {
        echo "$test_name report: $target $build"
        echo "sdk      $mm_wasi_sdk"
        sed 's/^/sdk      /' "$mm_wasi_sdk/VERSION" 2>/dev/null
        echo "runner   $(wasmtime --version)"
        if [ -n "$wabt" ]; then echo "wabt     $("$wabt/wasm-validate" --version)"; fi
        if [ -n "$wasm_tools" ]; then echo "tools    $("$wasm_tools" --version)"; fi
    } >"$report"

    if ! step "configure $target $build" \
         out/bin/configure --target "$target" --sdk "$sdk" --runner wasmtime --build "$build"; then
        continue
    fi
    {
        grep -E '^cross-(compile|link)-flags:' out/config.mdy | sed 's/^/flags    /'
        echo "stack    production 65536 bytes, test 1048576 bytes"
    } >>"$report"

    for app in $apps; do
        step "build apps/$app" out/bin/build --target "apps/$app"
    done

    # Availability: hardware stays unavailable before compilation.
    out/bin/build --target apps/mcu-blink >"$work/step.log" 2>&1
    status=$?
    if [ "$status" -eq 77 ]; then
        record pass "apps/mcu-blink is unavailable (77)"
    else
        record fail "apps/mcu-blink: exit $status, not 77"
    fi

    step "run target-smoke-any, no grant" out/bin/run --target apps/target-smoke-any
    step "run target-smoke-any, private volume" \
        out/bin/run --target --private-volume apps/target-smoke-any

    for suite in $suites; do
        run_suite "$suite"
    done

    step "stdio pipe checks" scripts/stdio-pipe-check.sh --target
    step "rtc against host clock samples" scripts/rtc-check.sh --target

    skipped=$(out/bin/run --target apps/fs-smoke 2>&1)
    if [ "$skipped" = "fs-smoke: no local storage; skip" ]; then
        record skip "fs-smoke ungranted: $skipped"
    else
        record fail "fs-smoke ungranted printed: $skipped"
    fi
    granted=$(out/bin/run --target --private-volume apps/fs-smoke 2>&1)
    case "$granted" in
        "fs-smoke: 0 passed"*) record fail "fs-smoke granted passed nothing: $granted" ;;
        "fs-smoke: "*" passed, 0 failed") record pass "fs-smoke granted: $granted [grants: private volume at .]" ;;
        *) record fail "fs-smoke granted printed: $granted" ;;
    esac

    matrix=""
    matrix_ok=yes
    for mode in return exit; do
        for code in 0 1 70 74 125 126 255; do
            out/bin/run --target apps/exit-status -- "$mode" "$code" >/dev/null 2>&1
            got=$?
            matrix="$matrix $mode:$code->$got"
            [ "$got" = "$(expected_exit "$mode" "$code")" ] || matrix_ok=no
        done
    done
    echo "exits   $matrix" >>"$report"
    if [ "$matrix_ok" = yes ]; then
        record pass "exit matrix matches the lane mapping:$matrix"
    else
        record fail "exit matrix differs from the lane mapping:$matrix"
    fi

    for app in $apps; do
        audit_image "$lane/apps/$app/$app" production
    done
    for suite in $suites; do
        # A test's image is named by its manifest, not by its directory.
        test_image=$(sed -n 's/^name: //p' "$suite/mm.mdy" | head -1)
        audit_image "$lane/tests/$test_image/$test_image" test
    done
done

echo
if [ "$failures" -ne 0 ]; then
    echo "$test_name: $failures check(s) failed"
    exit 1
fi
echo "$test_name: passed"
