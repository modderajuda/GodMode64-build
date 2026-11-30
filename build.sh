#!/usr/bin/env bash
# Build libGodMode64.so (arm64) with the Android NDK or with Termux's clang.
#   NDK:    NDK=/path/to/android-ndk-rXX ./build.sh
#   Termux: pkg install clang  &&  ./build.sh
set -euo pipefail
cd "$(dirname "$0")"

API=24
if [ -n "${NDK:-}" ]; then
  CXX="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android${API}-clang++"
elif command -v clang++ >/dev/null 2>&1; then
  CXX="clang++ --target=aarch64-linux-android${API}"
else
  echo "Set NDK=/path/to/ndk or install clang (Termux: pkg install clang)" >&2; exit 1
fi

# flags mirror what the original .so shows: 16 KB page alignment, BIND_NOW, sha1 build-id,
# both hash tables, only libdl + liblog as dependencies, no C++ runtime.
$CXX -std=c++17 -O2 -shared -fPIC \
     -fno-exceptions -fno-rtti -fvisibility=hidden -nostdlib++ \
     -Wall -Wextra \
     -Wl,-z,now -Wl,-z,max-page-size=16384 -Wl,--build-id=sha1 -Wl,--hash-style=both \
     -Wl,--exclude-libs,ALL \
     -o libGodMode64.so main.cpp -ldl -llog

echo "built: $(pwd)/libGodMode64.so"
command -v llvm-readelf >/dev/null && llvm-readelf -d libGodMode64.so | grep NEEDED || true
