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
    tar.zst) tar --use-compress-program="zstd -d --long=31" -xf "$archive" -C "$dir" --strip-components="$strip" ;;
    tar.gz) tar -xzf "$archive" -C "$dir" --strip-components="$strip" ;;
    zip) unzip -q "$archive" -d "$dir"; chmod +x "$dir/ninja" ;;
  esac
  touch "$dir/.done"
  rm "$archive"
done
