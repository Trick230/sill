# Builds with the toolchain in deps/ only. Usage: tools\build.ps1 [-Target name] [-Sanitize] [-Linux]
param([string]$Target = 'all', [switch]$Sanitize, [switch]$Linux)
$ErrorActionPreference = 'Stop'
if ($Linux -and $Sanitize) { throw '-Sanitize is Windows-only' }
$root = Split-Path $PSScriptRoot
$d = Join-Path $root 'deps'
$llvm = "$d\llvm-20261117\bin".Replace('\', '/')
$cmake = "$d\cmake-4.5.1\bin\cmake.exe"
$build = if ($Linux) { "$root\build\linux" } elseif ($Sanitize) { "$root\build\sanitize" } else { "$root\build" }
$env:PATH = "$llvm;$d\ninja-1.13.2;$env:SystemRoot\System32;$env:SystemRoot"

# CMake caches absolute paths: a copied project folder must be reconfigured.
$cmakeArgs = @('-S', $root, '-B', $build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=None',
  "-DCMAKE_C_COMPILER=$llvm/x86_64-w64-mingw32-clang.exe", "-DCMAKE_CXX_COMPILER=$llvm/x86_64-w64-mingw32-clang++.exe",
  "-DCMAKE_RC_COMPILER=$llvm/x86_64-w64-mingw32-windres.exe")
if ($Linux) {
  foreach ($need in 'sysroot-linux-x86_64-bullseye', 'libcxx-linux-x86_64-23.1.6', 'cef-linux-x86_64-158.0.7') {
    if (-not (Test-Path "$d\$need\.done")) { throw "Missing deps\${need}: run tools\setup.ps1 -Linux" }
  }
  $cmakeArgs = @('-S', $root, '-B', $build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=None',
    "-DCMAKE_C_COMPILER=$llvm/clang.exe", "-DCMAKE_CXX_COMPILER=$llvm/clang++.exe",
    "-DCMAKE_TOOLCHAIN_FILE=$root/cmake/linux-x86_64.cmake")
}
$cmakeArgs += "-DSILL_SANITIZE=$(if ($Sanitize) { 'ON' } else { 'OFF' })"
$cache = "$build\CMakeCache.txt"
if (Test-Path $cache) {
  $here = "CMAKE_HOME_DIRECTORY:INTERNAL=" + $root.Replace('\', '/')
  if (-not (Select-String -Path $cache -SimpleMatch $here -Quiet)) { $cmakeArgs += "--fresh" }
}
& $cmake @cmakeArgs
if ($LASTEXITCODE) { exit $LASTEXITCODE }
& $cmake --build $build --target $Target
exit $LASTEXITCODE
