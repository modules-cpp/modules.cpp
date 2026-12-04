#!/bin/sh
# Reproducible WASI SDK and runner probes (plan-wasi-target step 1).
#
# Builds small programs directly with the SDK drivers, runs them under
# Wasmtime, and prints what it measured: SDK identity, driver triples and
# versions, the runner version, every compile and link command, a named module
# with a partition and a C dependency, a throw/catch case under the test
# flags, and the exit status of an ordinary return and of std::_Exit for
# 0, 1, 70, 74, 125, 126 and 255 on each lane.
#
# Everything is written to a fresh temporary directory, removed on exit. The
# caller's configuration (out/config.mdy) and build trees are never touched.
# A direct SDK success is the reference for debugging the repository
# integration; only the repository's own tools close a release gate.
#
# Environment:
#   MM_WASI_SDK   the wasi-sdk directory (required; its name encodes the host)
#   WASMTIME      the runner (default: wasmtime on PATH, then
#                 $HOME/.wasmtime/bin/wasmtime)
#   MM_WABT       optional WABT bin directory, for wasm-validate
#   MM_WASM_TOOLS optional directory holding wasm-tools, for components
#
# Pawel Wodnicki (C) 2026
# 32bitmicro LLC (C) 2026
set -eu

name=wasi-probe

if [ -z "${MM_WASI_SDK:-}" ]; then
    echo "$name: MM_WASI_SDK is not set; point it at a wasi-sdk directory" >&2
    exit 65
fi
if [ ! -d "$MM_WASI_SDK/bin" ]; then
    echo "$name: no bin directory in MM_WASI_SDK: $MM_WASI_SDK" >&2
    exit 65
fi
sdk=$(CDPATH= cd -- "$MM_WASI_SDK" && pwd)

if [ -n "${WASMTIME:-}" ]; then
    wasmtime=$WASMTIME
elif command -v wasmtime >/dev/null 2>&1; then
    wasmtime=$(command -v wasmtime)
elif [ -x "$HOME/.wasmtime/bin/wasmtime" ]; then
    wasmtime=$HOME/.wasmtime/bin/wasmtime
else
    echo "$name: wasmtime not found; set WASMTIME" >&2
    exit 65
fi

work=$(mktemp -d "${TMPDIR:-/tmp}/wasi-probe.XXXXXX")
trap 'rm -rf "$work"' EXIT INT TERM

failures=0

# run_logged LABEL COMMAND...: print the command, run it, report failure.
run_logged() {
    label=$1
    shift
    echo "  \$ $*"
    if ! "$@" >"$work/last.log" 2>&1; then
        echo "  FAIL $label"
        sed 's/^/    | /' "$work/last.log"
        failures=$((failures + 1))
        return 1
    fi
    return 0
}

echo "== identity"
echo "sdk      $sdk"
if [ -f "$sdk/VERSION" ]; then
    sed 's/^/         /' "$sdk/VERSION"
fi
echo "runner   $wasmtime"
echo "         $("$wasmtime" --version)"

production="-std=c++20 -Werror -mcpu=lime1 -fno-exceptions -fno-rtti -fno-fast-math -ffp-contract=off"
test_flags="-fwasm-exceptions -mllvm -wasm-use-legacy-eh=false -fexceptions -frtti"
production_link="--no-wasm-opt -Wl,--stack-first,-z,stack-size=65536"
test_link="--no-wasm-opt -fwasm-exceptions -Wl,--stack-first,-z,stack-size=1048576"

for lane in wasip1 wasip2; do
    cxx="$sdk/bin/wasm32-$lane-clang++"
    cc="$sdk/bin/wasm32-$lane-clang"
    out="$work/$lane"
    mkdir -p "$out/bmi"
    echo
    echo "== lane wasm32-$lane"
    if [ ! -x "$cxx" ] || [ ! -x "$cc" ]; then
        echo "  FAIL drivers missing: $cxx, $cc"
        failures=$((failures + 1))
        continue
    fi
    echo "c++ driver $(basename "$cxx"): $("$cxx" -dumpmachine) $("$cxx" -dumpversion)"
    echo "c driver   $(basename "$cc"): $("$cc" -dumpmachine) $("$cc" -dumpversion)"

    # A named module with a partition, an implementation unit, a C
    # dependency, and a main that imports the module.
    cat >"$out/part.cppm" <<'EOF'
export module demo:part;
export int part_value() { return 40; }
EOF
    cat >"$out/demo.cppm" <<'EOF'
export module demo;
export import :part;
export int value();
EOF
    cat >"$out/demo.cpp" <<'EOF'
module demo;
extern "C" int c_dependency(void);
int value() { return part_value() + c_dependency(); }
EOF
    cat >"$out/dep.c" <<'EOF'
int c_dependency(void) { return 2; }
EOF
    cat >"$out/main.cpp" <<'EOF'
import demo;
int main() { return value() == 42 ? 0 : 1; }
EOF
    echo "-- named module with a partition and a C dependency (production flags)"
    if run_logged "partition interface" "$cxx" $production -fmodule-output="$out/bmi/demo-part.pcm" \
           -fprebuilt-module-path="$out/bmi" -c "$out/part.cppm" -o "$out/part.o" &&
       run_logged "primary interface" "$cxx" $production -fmodule-output="$out/bmi/demo.pcm" \
           -fprebuilt-module-path="$out/bmi" -c "$out/demo.cppm" -o "$out/demo-interface.o" &&
       run_logged "implementation unit" "$cxx" $production -fprebuilt-module-path="$out/bmi" \
           -c "$out/demo.cpp" -o "$out/demo.o" &&
       run_logged "C dependency" "$cc" -std=gnu11 -Wall -Wextra -Werror -mcpu=lime1 \
           -c "$out/dep.c" -o "$out/dep.o" &&
       run_logged "main" "$cxx" $production -fprebuilt-module-path="$out/bmi" \
           -c "$out/main.cpp" -o "$out/main.o" &&
       run_logged "link" "$cxx" $production_link "$out/part.o" "$out/demo-interface.o" \
           "$out/demo.o" "$out/dep.o" "$out/main.o" -o "$out/modules"; then
        if run_logged "run" "$wasmtime" run "$out/modules"; then
            echo "  ok   module program ran and returned 0"
        fi
    fi

    echo "-- throw and catch (test flags)"
    cat >"$out/eh.cpp" <<'EOF'
struct failure {};
int check(int v) { if (v != 0) throw failure{}; return 0; }
int main() {
    try { check(1); } catch (const failure&) { return 0; }
    return 1;
}
EOF
    if run_logged "compile" "$cxx" $production $test_flags -c "$out/eh.cpp" -o "$out/eh.o" &&
       run_logged "link" "$cxx" $test_link "$out/eh.o" -lunwind -o "$out/eh"; then
        if run_logged "run" "$wasmtime" run "$out/eh"; then
            echo "  ok   exception caught"
        fi
    fi

    echo "-- exit status (host status from the runner)"
    cat >"$out/exit.cpp" <<'EOF'
#include <cstdlib>
int main(int argc, char** argv) {
    if (argc < 3) return 99;
    const int code = std::atoi(argv[2]);
    if (argv[1][0] == 'x') std::_Exit(code);
    return code;
}
EOF
    if run_logged "compile" "$cxx" $production -c "$out/exit.cpp" -o "$out/exit.o" &&
       run_logged "link" "$cxx" $production_link "$out/exit.o" -o "$out/exit"; then
        printf '  %-16s' "input"
        for code in 0 1 70 74 125 126 255; do printf '%5s' "$code"; done
        echo
        for mode in return _Exit; do
            flag=r
            [ "$mode" = _Exit ] && flag=x
            printf '  %-16s' "$mode"
            for code in 0 1 70 74 125 126 255; do
                set +e
                "$wasmtime" run "$out/exit" "$flag" "$code" >/dev/null 2>"$work/exit.err"
                status=$?
                set -e
                printf '%5s' "$status"
            done
            echo
        done
    fi

    if [ "$lane" = wasip1 ] && [ -n "${MM_WABT:-}" ] && [ -x "$MM_WABT/wasm-validate" ] &&
       [ -f "$out/modules" ]; then
        run_logged "wasm-validate" "$MM_WABT/wasm-validate" "$out/modules" &&
            echo "  ok   core module validates"
    fi
    if [ "$lane" = wasip2 ] && [ -n "${MM_WASM_TOOLS:-}" ] &&
       [ -x "$MM_WASM_TOOLS/wasm-tools" ] && [ -f "$out/modules" ]; then
        run_logged "wasm-tools validate" "$MM_WASM_TOOLS/wasm-tools" validate "$out/modules" &&
            echo "  ok   component validates"
    fi
done

echo
if [ "$failures" -ne 0 ]; then
    echo "$name: $failures probe(s) failed"
    exit 1
fi
echo "$name: all probes ran"
