#!/usr/bin/env bash
# Restores every Linux build dependency into deps/, inside the project folder.
# Nothing is installed on the system. Versions and hashes are pinned here.
set -euo pipefail
deps="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/deps"

# name|ver|strip|kind|url|sha
packages=(
  'llvm|23.1.6|1|tar.zst|https://github.com/llvm/llvm-project/releases/download/llvmorg-23.1.6/LLVM-23.1.6-Linux-X64.tar.zst|59e14234f145927f982b50627e8bafaf2fca50151b7d973d6a0b40796ddcfe9a'
  'cmake|4.5.1|1|tar.gz|https://github.com/Kitware/CMake/releases/download/v4.5.1/cmake-4.5.1-linux-x86_64.tar.gz|83b71181fb62b4fe8f26067a9321448572e7a43bd04ff6c7f54a24c33698f16d'
  'ninja|1.13.2|0|zip|https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-linux.zip|5749cbc4e668273514150a80e387a957f933c6ed3f5f11e03fb30955e2bbead6'
  'zlib|1.3.1|1|tar.gz|https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz|9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23'
  'sysroot-linux-x86_64|bullseye|0|tar.xz|https://commondatastorage.googleapis.com/chrome-linux-sysroot/f851add76bdae472fb6c94b4f920bc4a132d85ac607951391297f636af7e934e|f851add76bdae472fb6c94b4f920bc4a132d85ac607951391297f636af7e934e'
  'cef-linux-x86_64|158.0.7|1|tar.bz2|https://cef-builds.spotifycdn.com/cef_binary_158.0.7%2Bg8900448%2Bchromium-158.0.8127.108_linux64_minimal.tar.bz2|c3000d1c405d083ecc8607908a1c211a1ea069c208a129de32d1fdf462381085'
)

mkdir -p "$deps"
for p in "${packages[@]}"; do
  IFS='|' read -r name ver strip kind url sha <<<"$p"
  dir="$deps/$name-$ver"
  if [ -e "$dir/.done" ]; then echo "ok    $name $ver"; continue; fi
  if [ -e "$dir" ]; then echo "Incomplete folder, remove it and retry: $dir" >&2; exit 1; fi
  archive="$deps/$name.$kind"
  echo "fetch $name $ver"
  curl -fL --retry 3 -o "$archive" "$url"
  got="$(sha256sum "$archive" | cut -d' ' -f1)"
  if [ "$got" != "$sha" ]; then echo "Hash mismatch for $name: $got" >&2; exit 1; fi
  mkdir "$dir"
  case "$kind" in
    tar.zst)
      # Only what build.sh and CMake use of the LLVM release (the full tree is many GB):
      # the compiler driver and its real binary, lld, the binutils-like tools, the clang resource
      # dir (headers, builtins, sanitizer runtimes), the libc++ headers and static libs, and
      # lib/ shared libs. Top-level lib/*.a (LLVM/clang static libs) are skipped.
      members=()
      if [ "$name" = llvm ]; then
        members=(--wildcards --no-wildcards-match-slash --exclude='LLVM-*/lib/*.a'
          'LLVM-*/bin/clang' 'LLVM-*/bin/clang++' 'LLVM-*/bin/clang-cpp' 'LLVM-*/bin/clang-[0-9]*'
          'LLVM-*/bin/lld' 'LLVM-*/bin/ld.lld' 'LLVM-*/bin/llvm-ar' 'LLVM-*/bin/llvm-ranlib'
          'LLVM-*/bin/llvm-nm' 'LLVM-*/bin/llvm-objcopy' 'LLVM-*/bin/llvm-strip'
          'LLVM-*/bin/llvm-readelf' 'LLVM-*/bin/llvm-objdump' 'LLVM-*/bin/llvm-symbolizer'
          'LLVM-*/lib' 'LLVM-*/include/c++' 'LLVM-*/include/x86_64-unknown-linux-gnu')
      fi
      tar --use-compress-program="zstd -d --long=31" -xf "$archive" -C "$dir" --strip-components="$strip" "${members[@]}" ;;
    tar.xz) tar -xJf "$archive" -C "$dir" --strip-components="$strip" ;;
    tar.gz) tar -xzf "$archive" -C "$dir" --strip-components="$strip" ;;
    tar.bz2) tar -xjf "$archive" -C "$dir" --strip-components="$strip" ;;
    zip) unzip -q "$archive" -d "$dir"; chmod +x "$dir/ninja" ;;
  esac
  # libcef.so is 1.49 GB with debug info, about 285 MB stripped.
  if [ "$name" = cef-linux-x86_64 ]; then "$deps/llvm-23.1.6/bin/llvm-strip" "$dir/Release/libcef.so"; fi
  touch "$dir/.done"
  rm "$archive"
done
