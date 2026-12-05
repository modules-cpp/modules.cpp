#!/bin/sh
# The WASI Preview 2 component lane gate, wasm32-wasip2:
# scripts/wasi-lane.sh for that lane.
#
# Usage: test-wasm32-wasip2.sh [debug] [release]
#
# scripts/wasi-lane.sh documents the checks and the environment: MM_WASI_SDK
# (required), WASMTIME, MM_WABT and MM_WASM_TOOLS for the image audit, and
# MM_WASI_REPORT for the report. .github/workflows/build-wasi.yml runs it.
#
# Pawel Wodnicki (C) 2026
# 32bitmicro LLC (C) 2026
script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec sh "$script_dir/scripts/wasi-lane.sh" wasm32-wasip2 "$@"
