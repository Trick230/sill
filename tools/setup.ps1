# Restores every build dependency into deps/, inside the project folder.
# Nothing is installed on the system. Versions and hashes are pinned here.
# -Linux also fetches the Linux cross-build pieces (about 2.3 GB download).
param([switch]$Linux)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$deps = Join-Path (Split-Path $PSScriptRoot) 'deps'
$tar = Join-Path $env:SystemRoot 'System32\tar.exe'

$packages = @(
  @{ name='llvm'; ver='20261117'; strip=1
     url='https://github.com/mstorsjo/llvm-mingw/releases/download/20261117/llvm-mingw-20261117-ucrt-x86_64.zip'
     sha='4d002e330a0f703625aa5ccbc37e96f8f824413e163bfc7336774aabd2c3a412' }
  @{ name='cmake'; ver='4.5.1'; strip=1
     url='https://github.com/Kitware/CMake/releases/download/v4.5.1/cmake-4.5.1-windows-x86_64.zip'
     sha='bfe6eadb245dc8213e0d3feea316b520cb2aae92f5667ffd76059ba6b05c430c' }
  @{ name='ninja'; ver='1.13.2'; strip=0
     url='https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-win.zip'
     sha='07fc8261b42b20e71d1720b39068c2e14ffcee6396b76fb7a795fb460b78dc65' }
  @{ name='webview2'; ver='1.0.4370.26'; strip=0
     url='https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/1.0.4370.26'
     sha='1c0dacac84b70109b3fd42f90c53a0ba942abc3a87590d7a4e0ccd86e4a06cf4' }
  # Source of the zip reader's inflate; built by CMake, never installed.
  @{ name='zlib'; ver='1.3.1'; strip=1
     url='https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz'
     sha='9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23' }
  # Linux cross build: sysroot (glibc 2.31) and LLVM libc++, only the pieces needed from the 1 GB release.
  @{ name='sysroot-linux-x86_64'; ver='bullseye'; strip=0
     url='https://commondatastorage.googleapis.com/chrome-linux-sysroot/f851add76bdae472fb6c94b4f920bc4a132d85ac607951391297f636af7e934e'
     sha='f851add76bdae472fb6c94b4f920bc4a132d85ac607951391297f636af7e934e' }
  # The .tar.zst of tools/setup.sh needs zstd --long=31, which tar.exe cannot pass.
  @{ name='libcxx-linux-x86_64'; ver='23.1.6'; strip=1
     url='https://github.com/llvm/llvm-project/releases/download/llvmorg-23.1.6/LLVM-23.1.6-Linux-X64.tar.xz'
     sha='bd4d1c434ff69ef06d19e7934c04708da677e5f2eb51f5bcf052ab91818f0094'
     only=@('include/c++', 'include/x86_64-unknown-linux-gnu', 'lib/x86_64-unknown-linux-gnu/libc++.a',
            'lib/x86_64-unknown-linux-gnu/libc++abi.a', 'lib/x86_64-unknown-linux-gnu/libunwind.a') }
  # Chromium Embedded Framework, minimal distribution; libcef.so is stripped after extraction.
  @{ name='cef-linux-x86_64'; ver='158.0.7'; strip=1
     url='https://cef-builds.spotifycdn.com/cef_binary_158.0.7%2Bg8900448%2Bchromium-158.0.8127.108_linux64_minimal.tar.bz2'
     sha='c3000d1c405d083ecc8607908a1c211a1ea069c208a129de32d1fdf462381085'
     stripSo='Release/libcef.so' }
)

if (-not $Linux) { $packages = @($packages | Where-Object { $_.name -notlike '*-linux-*' }) }

New-Item -ItemType Directory -Force $deps | Out-Null
foreach ($p in $packages) {
  $dir = Join-Path $deps "$($p.name)-$($p.ver)"
  $done = Join-Path $dir '.done'
  if (Test-Path $done) { "ok    $($p.name) $($p.ver)"; continue }
  if (Test-Path $dir) { throw "Incomplete folder, remove it and retry: $dir" }
  $zip = Join-Path $deps "$($p.name).zip"
  "fetch $($p.name) $($p.ver)"
  Invoke-WebRequest -UseBasicParsing $p.url -OutFile $zip
  $got = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
  if ($got -ne $p.sha) { throw "Hash mismatch for $($p.name): $got" }
  New-Item -ItemType Directory $dir | Out-Null
  # 'only' paths sit under the LLVM release's top folder.
  $only = if ($p.only) { @($p.only | ForEach-Object { "LLVM-$($p.ver)-Linux-X64/$_" }) } else { @() }
  & $tar -xf $zip -C $dir "--strip-components=$($p.strip)" @only
  if ($LASTEXITCODE -ne 0) {
    $hint = if ($p.name -like 'sysroot-*') { ' (it has symlinks: run as admin or turn on Developer Mode)' } else { '' }
    throw "Extraction failed: $($p.name)$hint"
  }
  if ($p.stripSo) {
    & (Join-Path $deps 'llvm-20261117\bin\llvm-strip.exe') (Join-Path $dir $p.stripSo)
    if ($LASTEXITCODE -ne 0) { throw "llvm-strip failed: $($p.name)" }
  }
  New-Item -ItemType File $done | Out-Null
  Remove-Item $zip
}
