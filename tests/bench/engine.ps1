# Measures engine options on a video page: start, load, memory and CPU. Interleaved rounds, throwaway profile.
# Opens windows: run it with tests\e2e\hidden.ps1. Needs the network and no other Sill open.
# Usage: tests\e2e\hidden.ps1 tests\bench\engine.ps1 [-Rounds N] [-Only name,name] [-Exe PATH] [-Out FILE]
param([int]$Rounds = 2, [string]$Only = '', [string]$Exe = "$PSScriptRoot\..\..\build\bin\sill.exe", [string]$Out = '')
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\..\e2e\web.ps1"
if (Get-Process sill -ErrorAction SilentlyContinue) { throw 'Close Sill first.' }
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class Bench {
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowExW(IntPtr p, IntPtr a, string c, string t);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
}
'@

$Exe = (Resolve-Path $Exe).Path
$site = 'https://www.youtube.com'
$video = "$site/watch?v=jNQXAC9IVRw"
$root = Join-Path $env:TEMP ('sill-bench-' + [guid]::NewGuid().ToString('N'))
$data = "$root\profile"; $seed = "$root\seed"
# A window on a hidden desktop counts as covered, which would stop its drawing.
$covered = 'CalculateNativeWinOcclusion'
# Each variant: features to turn off, then other arguments.
$variants = [ordered]@{
  base    = @('', '')
  nospare = @('SpareRendererForSitePerProcess', '')
  nobfc   = @('BackForwardCache', '')
  lowend  = @('', '--enable-low-end-device-mode')
  jssize  = @('', '--js-flags=--optimize-for-size')
  semi    = @('', '--js-flags=--max-semi-space-size=1')
  gpucap  = @('', '--force-gpu-mem-available-mb=256')
  ingpu   = @('', '--in-process-gpu')
}
if ($Only) {
  $keep = $Only -split '[, ]+'
  foreach ($k in @($variants.Keys)) { if ($keep -notcontains $k) { $variants.Remove($k) } }
}
$work = '(() => { const t = performance.now(); let s = 0; for (let r = 0; r < 12; r++) { const a = Array.from({length: 60000}, (_, i) => ({k: (i * 7919) % 60013, v: "x" + i})); a.sort((p, q) => p.k - q.k); s += JSON.parse(JSON.stringify(a)).length + a.map(o => o.v.replace(/x(\d)/, "$1y")).join("").length } return Math.round(performance.now() - t) })()'

function Write-Line([string]$text) { $text; if ($Out) { Add-Content $Out $text -Encoding utf8 } }
function Get-Set {
  @(Get-CimInstance Win32_Process -Filter "Name='msedgewebview2.exe' or Name='sill.exe'" |
    Where-Object { $_.CommandLine -and $_.CommandLine.Contains($root) })
}
function Get-FreePort {
  $l = New-Object Net.Sockets.TcpListener ([Net.IPAddress]::Loopback), 0
  $l.Start(); $p = $l.LocalEndpoint.Port; $l.Stop(); $p
}
# Opens the video and returns the milliseconds until the window shows.
function Start-It($variant) {
  $script:port = Get-FreePort
  $off = (@($covered) + @($variant[0] | Where-Object { $_ })) -join ','
  $env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=* --mute-audio --disable-features=$off $($variant[1])"
  $script:window = [IntPtr]::Zero
  $script:started = [DateTimeOffset]::UtcNow
  $script:process = Start-Process $Exe -ArgumentList "--data-dir=$data", '--no-blocking', $video -PassThru
  $end = (Get-Date).AddSeconds(15)
  while ($window -eq [IntPtr]::Zero -and (Get-Date) -lt $end) {
    $h = [IntPtr]::Zero
    while (($h = [Bench]::FindWindowExW([IntPtr]::Zero, $h, 'SillWindow', [NullString]::Value)) -ne [IntPtr]::Zero) {
      $owner = 0; [void][Bench]::GetWindowThreadProcessId($h, [ref]$owner)
      if ($owner -eq $process.Id -and [Bench]::IsWindowVisible($h)) { $script:window = $h; break }
    }
    if ($window -eq [IntPtr]::Zero) { Start-Sleep -Milliseconds 2 }
  }
  if ($window -eq [IntPtr]::Zero) { throw 'window did not appear' }
  return [int]([DateTimeOffset]::UtcNow - $started).TotalMilliseconds
}
function Stop-It {
  if ($script:process) {
    [void][Bench]::PostMessageW($window, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
    if (-not $process.WaitForExit(10000)) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
    $script:process = $null
  }
  $end = (Get-Date).AddSeconds(10)
  while (@(Get-Set).Count -and (Get-Date) -lt $end) { Start-Sleep -Milliseconds 250 }
  Get-Set | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
}
function Get-Cpu { $sum = 0; foreach ($p in Get-Set) { $sum += ($p.KernelModeTime + $p.UserModeTime) / 1e4 }; $sum }
# CPU milliseconds per second.
function Measure-Cpu([int]$seconds) {
  $before = Get-Cpu; $watch = [Diagnostics.Stopwatch]::StartNew()
  Start-Sleep $seconds
  [Math]::Round(((Get-Cpu) - $before) / $watch.Elapsed.TotalSeconds, 1)
}
function Invoke-Site([string]$script) { try { Invoke-Page $port $site $script } catch { 'ERR' } }
function Get-Mb($table, [string]$kind) { [int]($table[$kind] / 1MB) }

try {
  New-Item -ItemType Directory $root | Out-Null
  # The seed profile holds the consent cookie, so every run opens the video itself.
  [void](Start-It @('', '')); Start-Sleep 12
  foreach ($u in 'https://consent.youtube.com', $site) {
    try { [void](Invoke-Page $port $u "document.cookie = 'SOCS=CAI; domain=.youtube.com; path=/; secure; max-age=99999999'; location.href = '$video'") } catch { }
  }
  Start-Sleep 12; Stop-It
  Copy-Item -Recurse $data $seed
  foreach ($round in 1..$Rounds) {
    foreach ($name in $variants.Keys) {
      Remove-Item -Recurse -Force $data; Copy-Item -Recurse $seed $data
      $shown = Start-It $variants[$name]
      Start-Sleep 18
      $load = Invoke-Site '(() => { const n = performance.getEntriesByType("navigation")[0]; return Math.round(performance.timeOrigin + n.loadEventEnd) })()'
      if ("$load" -match '^\d+$') { $load = [int64]$load - $started.ToUnixTimeMilliseconds() }
      [void](Invoke-Site 'document.querySelectorAll("video").forEach(v => { v.loop = true; v.muted = true; v.play() })')
      Start-Sleep 3
      $play = Measure-Cpu 10
      [void](Invoke-Site 'document.querySelectorAll("video").forEach(v => v.pause())')
      Start-Sleep 20
      $idle = Measure-Cpu 15
      $perf = @{}
      Get-CimInstance Win32_PerfRawData_PerfProc_Process | ForEach-Object { $perf[[int]$_.IDProcess] = $_ }
      $ws = @{}; $commit = @{}; $set = Get-Set
      foreach ($q in $set) {
        $kind = if ($q.Name -eq 'sill.exe') { 'sill' } elseif ($q.CommandLine -match '--type=(\S+)') { $matches[1] } else { 'browser' }
        $ws[$kind] += $perf[[int]$q.ProcessId].WorkingSetPrivate
        $commit[$kind] += $q.PrivatePageCount
      }
      $js = Invoke-Site $work
      Write-Line ('{0,-8} r{1} ws={2,4} commit={3,4} | renderer={4,3} gpu={5,3} browser={6,3} sill={7,2} procs={8} | shown={9}ms load={10}ms js={11}ms | cpu play={12} idle={13} ms/s' -f `
        $name, $round, [int](($ws.Values | Measure-Object -Sum).Sum / 1MB), [int](($commit.Values | Measure-Object -Sum).Sum / 1MB),
        (Get-Mb $ws 'renderer'), (Get-Mb $ws 'gpu-process'), (Get-Mb $ws 'browser'), (Get-Mb $ws 'sill'), $set.Count, $shown, $load, $js, $play, $idle)
      Stop-It
    }
  }
} finally {
  Stop-It
  Start-Sleep 1
  Remove-Item -Recurse -Force $root -ErrorAction SilentlyContinue
}
