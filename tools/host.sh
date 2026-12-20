#!/bin/sh
# Build and test the host-side harness (computer only; nothing here ships).
# Needs a C++17 host compiler driver and Python 3. On the Windows machine this
# was written on, set ZIG and PY to the paths in docs/status.md, or run the
# PowerShell commands listed there.
set -e
cd "$(dirname "$0")/.."
ZIG="${ZIG:-.devtools/ziglang/ziglang/zig.exe}"
PY="${PY:-python3}"
CXXFLAGS="-std=c++17 -O1 -Wall -Wextra -Iruntime"
mkdir -p out
"$PY" tools/check_rules.py
"$ZIG" c++ $CXXFLAGS host/tests.cpp runtime/pd_parse.cpp runtime/pd_build.cpp runtime/pd_run.cpp -o out/tests.exe
./out/tests.exe
"$ZIG" c++ $CXXFLAGS host/main.cpp runtime/pd_parse.cpp runtime/pd_build.cpp runtime/pd_run.cpp -o out/pdgo-host.exe
echo "built out/pdgo-host.exe (render: out/pdgo-host.exe patch.pd --out out.wav)"
