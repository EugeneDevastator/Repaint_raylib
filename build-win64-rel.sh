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
if [ -f build/win64-release/CMakeCache.txt ]; then
    current="$(pwd)"
    cached=$(grep -m1 '^CMAKE_HOME_DIRECTORY' build/win64-release/CMakeCache.txt 2>/dev/null | cut -d= -f2)
    if [ -n "$cached" ] && [ "$cached" != "$current" ] && [ "${cached,,}" = "${current,,}" ]; then
        sed -i "s|$cached|$current|g" build/win64-release/CMakeCache.txt
    fi
fi

cmake -B build/win64-release -DCMAKE_BUILD_TYPE=Release --preset win64-release
cmake --build build/win64-release --parallel

# ── Build nnserver standalone ──────────────────────────────────────────────
echo "=== Building nnserver (standalone) ==="
cd NNModelServer
cmake -B ../build/nnserver -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM=mingw32-make
cmake --build ../build/nnserver --parallel
cd ..

# ── Deploy nnserver alongside repaint.exe ─────────────────────────────────
echo "=== Deploying nnserver ==="
mkdir -p build/win64-release/bin/nnserver
cp build/nnserver/bin/nnserver.exe build/win64-release/bin/nnserver/
cp build/nnserver/bin/onnxruntime.dll build/win64-release/bin/nnserver/
cp build/nnserver/bin/model_url.txt build/win64-release/bin/nnserver/
for dll in libgomp-1.dll libwinpthread-1.dll libgcc_s_seh-1.dll libstdc++-6.dll vulkan-1.dll; do
    find /mingw64/bin -name "$dll" -exec cp {} build/win64-release/bin/nnserver/ \; 2>/dev/null || true
done
echo "=== nnserver deployed to build/win64-release/bin/nnserver/ ==="
