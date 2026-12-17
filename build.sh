#!/bin/sh
set -eu
cd "$(dirname "$0")"
run_tests=false
case "$#:${1:-}" in
    0:) ;;
    1:--test) run_tests=true ;;
    1:--static) ;;
    *) echo "Usage: $0 [--test|--static]" >&2; exit 2 ;;
esac
port=${SPORTSCOMPILED_DIR:-../WiiRecompMasterDir}
if [ ! -f "$port/runtime/startup_probe/wiimote_linux.cpp" ]; then
    echo "Set SPORTSCOMPILED_DIR to your SportsCompiled checkout." >&2
    exit 1
fi
output=${COURT_BUILD_DIR:-build}
mkdir -p "$output"
mode=${1:-}
cxx=${CXX:-c++}
set --
if [ -n "${GCC_INSTALL_DIR:-}" ]; then
    set -- "--gcc-install-dir=$GCC_INSTALL_DIR"
elif [ -z "${CXX:-}" ] && ! command -v c++ >/dev/null; then
    sdk="$port/third_party/gcc15/root/usr/lib"
    if [ "$(uname -m)" = x86_64 ] && [ -x "$sdk/llvm-21/bin/clang++" ]; then
        cxx="$sdk/llvm-21/bin/clang++"
        set -- "--gcc-install-dir=$sdk/gcc/x86_64-linux-gnu/15"
    else
        echo "Install a C++20 compiler or set CXX to its path." >&2
        exit 1
    fi
fi
if [ "$mode" = --static ]; then set -- "$@" -static; fi
"$cxx" "$@" -std=c++20 -O2 -Wall -Wextra -Wpedantic -I"$port/runtime" \
    src/court_check.cpp "$port/runtime/startup_probe/wiimote_linux.cpp" -o "$output/court-check"
if "$run_tests"; then
    for test in rest_calibration court input_timing; do
        "$cxx" "$@" -std=c++20 -O2 -Wall -Wextra -Wpedantic -I"$port/runtime" -Isrc \
            "tests/test_$test.cpp" -o "${output}/test-$test"
        "${output}/test-$test"
        printf 'PASS %s\n' "$test"
    done
fi
