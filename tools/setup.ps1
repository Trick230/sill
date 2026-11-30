# Restores every build dependency into deps/, inside the project folder.
# Nothing is installed on the system. Versions and hashes are pinned here.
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
)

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
  & $tar -xf $zip -C $dir "--strip-components=$($p.strip)"
  if ($LASTEXITCODE -ne 0) { throw "Extraction failed: $($p.name)" }
  New-Item -ItemType File $done | Out-Null
  Remove-Item $zip
}
