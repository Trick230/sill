#!/usr/bin/env bash
# Builds with the toolchain in deps/ only. Usage: tools/build.sh [--target NAME] [--sanitize]
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
d="$root/deps"
llvm="$d/llvm-23.1.6/bin"
cmake="$d/cmake-4.5.1/bin/cmake"
target=all
sanitize=OFF
build="$root/build/linux"
while [ $# -gt 0 ]; do
  case "$1" in
    --target) target="$2"; shift 2 ;;
    --sanitize) sanitize=ON; build="$root/build/linux-sanitize"; shift ;;
    *) echo "Usage: tools/build.sh [--target NAME] [--sanitize]" >&2; exit 2 ;;
  esac
done
export PATH="$llvm:$d/ninja-1.13.2:/usr/bin:/bin"

# CMake caches absolute paths: a copied project folder must be reconfigured.
args=(-S "$root" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=None
  "-DCMAKE_C_COMPILER=$llvm/clang" "-DCMAKE_CXX_COMPILER=$llvm/clang++"
  "-DSILL_SANITIZE=$sanitize"
  "-DCMAKE_SYSROOT=$d/sysroot-linux-x86_64-bullseye" "-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld -unwindlib=none")
cache="$build/CMakeCache.txt"
if [ -f "$cache" ] && ! grep -qxF "CMAKE_HOME_DIRECTORY:INTERNAL=$root" "$cache"; then
  args+=(--fresh)
fi
"$cmake" "${args[@]}"
"$cmake" --build "$build" --target "$target"
