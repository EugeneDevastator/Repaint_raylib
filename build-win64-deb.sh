#!/bin/bash
set -e
cd "$(dirname "$0")"

# Force-close any running instances so the linker can replace the executable.
if command -v taskkill >/dev/null 2>&1; then
    for exe in repaint.exe nnserver.exe tablet-calibrator.exe; do
        taskkill //F //IM "$exe" >/dev/null 2>&1 || true
    done
    for _ in 1 2 3 4 5 6 7 8 9 10; do
        tasklist //NH 2>/dev/null | grep -qiE "repaint\.exe|nnserver\.exe|tablet-calibrator\.exe" || break
        sleep 0.2
    done
fi

# fix CMake cache path case (case-insensitive FS like VirtualBox shared folders)
if [ -f build/win64-debug/CMakeCache.txt ]; then
    current="$(pwd)"
    cached=$(grep -m1 '^CMAKE_HOME_DIRECTORY' build/win64-debug/CMakeCache.txt 2>/dev/null | cut -d= -f2)
    if [ -n "$cached" ] && [ "$cached" != "$current" ] && [ "${cached,,}" = "${current,,}" ]; then
        sed -i "s|$cached|$current|g" build/win64-debug/CMakeCache.txt
    fi
fi

cmake -B build/win64-debug -DCMAKE_BUILD_TYPE=Debug --preset win64-debug
cmake --build build/win64-debug --parallel
