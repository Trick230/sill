# Builds with the toolchain in deps/ only. Usage: tools\build.ps1 [-Target name]
param([string]$Target = 'all')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$d = Join-Path $root 'deps'
$llvm = "$d\llvm-20261117\bin"
$cmake = "$d\cmake-4.5.1\bin\cmake.exe"
$build = "$root\build"
$env:PATH = "$llvm;$d\ninja-1.13.2;$env:SystemRoot\System32;$env:SystemRoot"

# CMake caches absolute paths: a copied project folder must be reconfigured.
$cmakeArgs = @('-S', $root, '-B', $build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=None',
  "-DCMAKE_CXX_COMPILER=$llvm\x86_64-w64-mingw32-clang++.exe")
$cache = "$build\CMakeCache.txt"
if (Test-Path $cache) {
  $here = "CMAKE_HOME_DIRECTORY:INTERNAL=" + $root.Replace('\', '/')
  if (-not (Select-String -Path $cache -SimpleMatch $here -Quiet)) { $cmakeArgs += "--fresh" }
}
& $cmake @cmakeArgs
if ($LASTEXITCODE) { exit $LASTEXITCODE }
& $cmake --build $build --target $Target
exit $LASTEXITCODE
