#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")"
port=${SPORTSCOMPILED_DIR:-../WiiRecompMasterDir}
if [[ ! -f $port/runtime/tennis/match_mod.h ]]; then
    echo "Set SPORTSCOMPILED_DIR to a SportsCompiled checkout with Tennis mod support." >&2
    exit 1
fi
if [[ -z ${CXX:-} && $(uname -m) == x86_64 && -x $port/third_party/gcc15/root/usr/lib/llvm-21/bin/clang++ ]]; then
    sdk=$(realpath -- "$port/third_party/gcc15/root/usr/lib")
    export CXX="$sdk/llvm-21/bin/clang++" GCC_INSTALL_DIR="$sdk/gcc/x86_64-linux-gnu/15"
    export LD_LIBRARY_PATH="$sdk/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
# Renderer directories in build_startup_probe.sh are relative to the port.
exec bash "$port/scripts/build_startup_probe.sh" --tennis-mod "$PWD/src/tennis_mod.cpp" \
    --tennis-overlay "$PWD/src/tennis_overlay.cpp" "$@"
