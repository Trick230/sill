# End-to-end tests: drives the real browser on local pages, with a throwaway profile.
# Usage: tests\e2e\run.ps1 [-Shots DIR] [-NoLimits] [-Only asks]   Exit code 0 when every check passes.
param([string]$Exe = "$PSScriptRoot\..\..\build\bin\sill.exe", [string]$Shots = '', [switch]$NoLimits, [string]$Only = '')
$ErrorActionPreference = 'Stop'

Add-Type -ReferencedAssemblies System.Drawing @'
using System;
using System.Runtime.InteropServices;
public static class Native {
  public delegate bool EnumProc(IntPtr hwnd, IntPtr lparam);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, string l);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowExW(IntPtr p, IntPtr a, string c, string t);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out Rect r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out Rect r);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int command);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref Point p);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  public struct Point { public int X, Y; }
  public struct Rect { public int L, T, R, B; }
}
'@
[void][Native]::SetProcessDPIAware()
. "$PSScriptRoot\web.ps1"

$Exe = (Resolve-Path $Exe).Path
$work = Join-Path $env:TEMP ("sill-e2e-" + [guid]::NewGuid().ToString('N'))
$data = Join-Path $work 'profile'
New-Item -ItemType Directory -Force $data | Out-Null
$script:failures = 0
$script:process = $null
$script:hwnd = [IntPtr]::Zero

# Mirrors enum Command in main_window.h and TestQuery in browser_window.cpp.
$cmd = @{ NewTab = 0; CloseTab = 1; ReopenTab = 2; NextTab = 3; PrevTab = 4; FocusField = 5; Reload = 6; ToggleBlocking = 8; Back = 9; Forward = 10; History = 11; Downloads = 12; Settings = 13; Bookmarks = 14; ToggleBookmark = 15; ShowHistory = 16; ShowDownloads = 17; ShowBookmarks = 18; Find = 19; FindNext = 20; FindPrevious = 21; DevTools = 22; ZoomReset = 23; IgnoreProblem = 24; ShowExtensions = 25; AddExtension = 26; Private = 27; SelectSpace = 28; SelectTab = 37 }
$qry = @{ Tabs = 0; Live = 1; Suspended = 2; Active = 3; CommitMb = 4; Field = 5; Status = 6; Rules = 7; Popover = 8; Found = 9; Tools = 10; Menu = 11; Dialog = 12; Link = 13; ZoomSign = 14; Notices = 15; Values = 16; Space = 17; Extension = 18; PageButton = 19; Frames = 20; ToolsStage = 21; Blocked = 22; SidePanel = 23; ToggleSidePanel = 24; AddLocalExtension = 25; ClickExtension = 26; RunShortcut = 27 }
$WM_TESTQUERY = 0x8000 + 100; $WM_LOWMEM = 0x8000 + 101

function Test-That([string]$name, [bool]$ok, $detail = '') {
  if ($ok) { "  ok    $name $detail" } else { "  FAIL  $name $detail"; $script:failures++ }
}
function Wait-For([scriptblock]$condition, [int]$seconds = 20) {
  $end = (Get-Date).AddSeconds($seconds)
  while ((Get-Date) -lt $end) { if (& $condition) { return $true }; Start-Sleep -Milliseconds 100 }
  return $false
}
function Get-State([string]$what) { [int64][Native]::SendMessageW($hwnd, $WM_TESTQUERY, [IntPtr]$qry[$what], [IntPtr]::Zero) }
# One that arrives while Sill handles a message is put off until it has.
function Send-Command([int]$id) {
  [void][Native]::SendMessageW($hwnd, 0x111, [IntPtr]$id, [IntPtr]::Zero)
  Start-Sleep -Milliseconds 60
}
function Send-LowMemory { [void][Native]::SendMessageW($hwnd, $WM_LOWMEM, [IntPtr]::Zero, [IntPtr]::Zero) }
function Get-Engine { @(Get-CimInstance Win32_Process -Filter "Name='msedgewebview2.exe'" | Where-Object { $_.CommandLine -and $_.CommandLine.Contains($data) }) }
function Start-Sill([string[]]$extra = @('--no-blocking')) {
  $script:process = Start-Process $Exe -ArgumentList (@("--data-dir=$data", '--test-hooks') + $extra) -PassThru
  $script:hwnd = [IntPtr]::Zero
  $found = Wait-For {
    $h = [IntPtr]::Zero
    while (($h = [Native]::FindWindowExW([IntPtr]::Zero, $h, 'SillWindow', [NullString]::Value)) -ne [IntPtr]::Zero) {
      $owner = 0; [void][Native]::GetWindowThreadProcessId($h, [ref]$owner)
      if ($owner -eq $process.Id) { $script:hwnd = $h; return $true }
    }
    return $false
  }
  if (-not $found) { throw 'window did not appear' }
}
function Stop-Sill {
  [void][Native]::PostMessageW($hwnd, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
  if (-not $process.WaitForExit(10000)) { return $false }
  return $process.ExitCode -eq 0
}
function Set-Session([string[]]$lines) {
  $text = "sill-session 1`n" + (($lines | ForEach-Object { $_ + "`n" }) -join '')
  [IO.File]::WriteAllText("$data\session.txt", $text, (New-Object Text.UTF8Encoding $false))
}
function New-Page([string]$name, [string]$body) {
  $path = Join-Path $work "$name.html"
  [IO.File]::WriteAllText($path, "<!doctype html><title>$name</title><body>$body</body>")
  return ([Uri]$path).AbsoluteUri
}
# Client coordinates in device-independent pixels.
function Get-ClientColor([int]$x, [int]$y) {
  $r = New-Object Native+Rect; [void][Native]::GetWindowRect($hwnd, [ref]$r)
  $p = New-Object Native+Point; [void][Native]::ClientToScreen($hwnd, [ref]$p)
  $dpi = [Native]::GetDpiForWindow($hwnd) * 1.08  # Appearance::scale
  $bitmap = New-Object Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T)
  $g = [Drawing.Graphics]::FromImage($bitmap); $dc = $g.GetHdc()
  [void][Native]::PrintWindow($hwnd, $dc, 2); $g.ReleaseHdc($dc)
  $color = $bitmap.GetPixel(($p.X - $r.L) + [int]($x * $dpi / 96), ($p.Y - $r.T) + [int]($y * $dpi / 96))
  $g.Dispose(); $bitmap.Dispose()
  return $color.ToArgb() -band 0xFFFFFF
}
function Send-Mouse([int]$message, [int]$x, [int]$y, [int]$buttons = 0) {
  $dpi = [Native]::GetDpiForWindow($hwnd) * 1.08  # Appearance::scale
  $position = ([int]($y * $dpi / 96) -shl 16) -bor [int]($x * $dpi / 96)
  [void][Native]::SendMessageW($hwnd, $message, [IntPtr]$buttons, [IntPtr]$position)
}
# Middle of a tab row, see ui\sidebar.cpp.
# Of a tab of the column: under the caption, the address and a gap, a row and its gap apart.
function Get-RowY([int]$index) { 78 + 32 * $index + 15 }
function Get-PageColor {
  $r = New-Object Native+Rect; [void][Native]::GetWindowRect($hwnd, [ref]$r)
  $bitmap = New-Object Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T)
  $g = [Drawing.Graphics]::FromImage($bitmap); $dc = $g.GetHdc()
  [void][Native]::PrintWindow($hwnd, $dc, 2); $g.ReleaseHdc($dc)
  $color = $bitmap.GetPixel([int]($bitmap.Width * 0.7), [int]($bitmap.Height * 0.7))
  $g.Dispose(); $bitmap.Dispose()
  return $color.ToArgb() -band 0xFFFFFF
}
# In device-independent pixels, as Send-Mouse.
function Get-ClientHeight {
  $r = New-Object Native+Rect; [void][Native]::GetClientRect($hwnd, [ref]$r)
  return $r.B * 96 / ([Native]::GetDpiForWindow($hwnd) * 1.08)
}
function Save-Shot([string]$name, [IntPtr]$hwnd = $script:hwnd) {
  if (-not $Shots) { return }
  New-Item -ItemType Directory -Force $Shots | Out-Null
  $r = New-Object Native+Rect; [void][Native]::GetWindowRect($hwnd, [ref]$r)
  $bitmap = New-Object Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T)
  $g = [Drawing.Graphics]::FromImage($bitmap); $dc = $g.GetHdc()
  [void][Native]::PrintWindow($hwnd, $dc, 2)
  $g.ReleaseHdc($dc); $bitmap.Save((Join-Path $Shots "$name.png")); $g.Dispose(); $bitmap.Dispose()
}
function Send-Input([string]$text) {
  $edit = [Native]::FindWindowExW($hwnd, [IntPtr]::Zero, 'Edit', [NullString]::Value)
  [void][Native]::SendMessageW($edit, 0xC, [IntPtr]::Zero, $text)
  [void][Native]::SendMessageW($edit, 0x100, [IntPtr]13, [IntPtr]::Zero)
}

try {
  if ($Only) {
    Start-Sill
    . "$PSScriptRoot\$Only.ps1"
    "$script:failures failed checks"
    exit [int]($script:failures -ne 0)
  }

  'blank start'
  Start-Sill
  Start-Sleep -Seconds 2
  $process.Refresh()
  Test-That 'one blank tab' ((Get-State Tabs) -eq 1 -and (Get-State Status) -eq 0)
  Test-That 'field is open' ((Get-State Field) -eq 1)
  Test-That 'no engine process' ((Get-Engine).Count -eq 0)
  $mb = [math]::Round($process.PrivateMemorySize64 / 1MB, 1)
  Test-That 'shell under 12 MB private' ($NoLimits -or $mb -lt 12) "($mb MB)"
  $cpu = $process.TotalProcessorTime.TotalMilliseconds
  Start-Sleep -Seconds 5; $process.Refresh()
  $cpu = $process.TotalProcessorTime.TotalMilliseconds - $cpu
  Test-That 'no CPU while blank' ($cpu -lt 50) "($cpu ms in 5 s)"
  Save-Shot 'blank'
  Test-That 'clean exit' (Stop-Sill)

  'warming up'
  Start-Sill
  Start-Sleep -Seconds 1
  $edit = [Native]::FindWindowExW($hwnd, [IntPtr]::Zero, 'Edit', [NullString]::Value)
  [void][Native]::SendMessageW($edit, 0xC, [IntPtr]::Zero, 'x')
  Test-That 'typing starts the engine' (Wait-For { (Get-Engine).Count -gt 0 } 5)
  Start-Sleep -Seconds 2
  Test-That 'the field stays open on a blank tab' ((Get-State Field) -eq 1 -and (Get-State Status) -eq 0 -and (Get-State Tabs) -eq 1)
  Test-That 'an engine left unused goes away' (Wait-For { (Get-Engine).Count -eq 0 } 45)
  [void][Native]::ShowWindow($hwnd, 6); Start-Sleep -Milliseconds 500; [void][Native]::ShowWindow($hwnd, 9); Start-Sleep -Seconds 2
  Test-That 'focus alone does not start it again' ((Get-Engine).Count -eq 0)
  [void][Native]::SendMessageW($edit, 0xC, [IntPtr]::Zero, 'xy')
  Start-Sleep -Seconds 2
  Send-Input (New-Page 'warm' 'warm')
  Test-That 'the warmed page loads' (Wait-For { (Get-State Status) -eq 2 })
  Test-That 'and shows' (Wait-For { (Get-PageColor) -eq 0xFFFFFF })
  Start-Sleep -Seconds 32
  Test-That 'and stays' ((Get-State Status) -eq 2)
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })

  'restore and discard'
  $tall = New-Page 'tall' '<div style="height:9000px">tall</div>'
  $plain = New-Page 'plain' 'plain'
  $dirty = New-Page 'dirty' '<input id=i><script>setTimeout(()=>i.value="typed",50)</script>'
  $last = New-Page 'last' 'last'
  Set-Session @("0`t1200`t$tall`ttall", "0`t0`t$plain`tplain", "0`t0`t$dirty`tdirty", "1`t0`t$last`tlast")
  Start-Sill
  Test-That 'four tabs restored' ((Get-State Tabs) -eq 4)
  Test-That 'active page goes live' (Wait-For { (Get-State Status) -eq 2 })
  Start-Sleep -Seconds 1
  Test-That 'only the active page is live' ((Get-State Live) -eq 1)
  foreach ($i in 0, 1, 2) {
    Send-Command ($cmd.SelectTab + $i)
    [void](Wait-For { (Get-State Status) -eq 2 })
    Start-Sleep -Milliseconds 1500
  }
  Test-That 'visited pages are live' ((Get-State Live) -eq 4)
  Save-Shot 'page'
  Send-Command ($cmd.SelectTab + 3)
  foreach ($i in 1..4) { Send-LowMemory; Start-Sleep -Milliseconds 1500 }
  Test-That 'unsent text and the active page survive' ((Get-State Live) -eq 2) "(live $(Get-State Live))"
  Send-Command ($cmd.SelectTab + 0)
  Test-That 'discarded page comes back' (Wait-For { (Get-State Status) -eq 2 })
  Start-Sleep -Seconds 2
  Send-Command ($cmd.SelectTab + 3)
  foreach ($i in 1..3) { Send-LowMemory; Start-Sleep -Milliseconds 1500 }
  Start-Sleep -Seconds 3
  $saved = [IO.File]::ReadAllText("$data\session.txt")
  Test-That 'scroll kept across two discards' ($saved -match "0`t1200`t[^`t]*tall")

  'tabs and field'
  Send-Mouse 0x201 80 (Get-RowY 0) 1
  foreach ($step in 1..8) { Send-Mouse 0x200 80 ((Get-RowY 0) + 9 * $step) 1 }
  Save-Shot 'drag'
  Send-Mouse 0x202 80 (Get-RowY 2)
  Test-That 'dragging moves a tab' ((Get-State Active) -eq 2) "(index $(Get-State Active))"
  Send-Mouse 0x201 80 (Get-RowY 3) 1
  Send-Mouse 0x200 80 ((Get-RowY 3) + 3) 1
  Send-Mouse 0x202 80 ((Get-RowY 3) + 3)
  Test-That 'a small move is only a click' ((Get-State Active) -eq 3)
  Send-Command $cmd.NewTab
  Test-That 'new tab opens the field' ((Get-State Tabs) -eq 5 -and (Get-State Field) -eq 1)
  Send-Command $cmd.NewTab
  Test-That 'one blank tab is enough' ((Get-State Tabs) -eq 5)
  Send-Input $plain
  Test-That 'typed address loads' (Wait-For { (Get-State Status) -eq 2 })
  Test-That 'page canvas is white' (Wait-For { (Get-PageColor) -eq 0xFFFFFF })
  Test-That 'field closes' ((Get-State Field) -eq 0)
  Send-Command $cmd.FocusField
  Start-Sleep -Milliseconds 500
  Save-Shot 'field-in-column'
  Test-That 'field opens in the column' ((Get-State Field) -eq 1)
  Send-Command $cmd.CloseTab
  Test-That 'close tab' ((Get-State Tabs) -eq 4 -and (Get-State Field) -eq 0)
  Send-Command $cmd.ReopenTab
  Test-That 'reopen tab' ((Get-State Tabs) -eq 5)

  'second process'
  $second = Start-Process $Exe -ArgumentList "--data-dir=$data", 'https://example.com/' -PassThru
  Test-That 'second process exits' ($second.WaitForExit(10000))
  Test-That 'its address opens here' (Wait-For { (Get-State Tabs) -eq 6 })

  'engine crash'
  [void](Wait-For { (Get-State Status) -eq 2 })
  Get-Engine | Where-Object { $_.CommandLine -notmatch '--type=' } | ForEach-Object { Stop-Process -Id $_.ProcessId -Force }
  Test-That 'window survives' (Wait-For { (Get-State Status) -eq 3 })
  Save-Shot 'stopped'
  Send-Command $cmd.Reload
  Test-That 'page comes back' (Wait-For { (Get-State Status) -eq 2 })

  'pages that must not be lost'
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
  $red = New-Object Drawing.Bitmap 32, 32
  $g = [Drawing.Graphics]::FromImage($red); $g.Clear([Drawing.Color]::FromArgb(255, 0, 0)); $g.Dispose()
  $png = New-Object IO.MemoryStream; $red.Save($png, [Drawing.Imaging.ImageFormat]::Png)
  $pages = @{
    '/form'  = '<title>form</title><form method=post action=/answer><input name=a value=1></form>'
    '/answer' = '<title>answer {METHOD}</title>answer'
    '/sound' = '<title>sound</title>sound'
    '/open'  = '<title>open</title><script>onmessage = (e) => document.title = "got " + e.data</script>'
    '/popup' = '<title>popup</title><script>if (opener) opener.postMessage("login", "*")</script>'
    '/frame' = '<title>frame</title><iframe src=/inner></iframe>'
    '/inner' = '<iframe src="data:text/html,<input id=i><script>i.value=1</script>"></iframe>'
    '/plain' = '<title>plain</title>plain'
    '/list' = "[Adblock Plus 2.0]`n/banner/*`n@@/banner/ok`n||ads.test^`n/stand-in.js`$script,redirect=noopjs`n||localhost^`$urlskip=?to_page`nlocalhost##+js(set, sillFlag, true)`nlocalhost##+js(aopr, sillTrap)`n##.sill-generic`n*`$removeparam=sill_track`n||127.0.0.1^`$popup`nlocalhost##.sill-site`n"
    '/script' = '<script>window.first = String(window.sillFlag); try { sillTrap; first += " read" } catch (e) { first += " stopped" }</script><title>script</title>'
    '/echo' = '<title>gpc {GPC} query {QUERY}</title>echo'
    '/banner/x' = 'x'
    '/banner/ok' = 'x'
    '/ads' = '<title>ads</title><link rel=icon href="data:image/png;base64,{ICON}"><p class=sill-generic>a<p class=sill-site>b<p class=kept>c<script>
      const get = (u) => fetch(u, { mode: "no-cors", cache: "no-store" }).then(() => 1, () => 0);
      (async () => document.title = "banner " + await get("/banner/x") + " exception " + await get("/banner/ok") +
        " domain " + await get("http://ads.test:" + location.port + "/x") + " plain " + await get("/plain"))();
      </script>'
  }
  $pages['/ads'] = $pages['/ads'].Replace('{ICON}', [Convert]::ToBase64String($png.ToArray()))
  $server = Start-WebServer $pages
  $url = $server.Url
  $port = Get-Random -Minimum 20000 -Maximum 40000
  $env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=*"
  Set-Session @("1`t0`t$url/form`tform", "0`t0`t$url/sound`tsound", "0`t0`t$url/frame`tframe", "0`t0`t$url/open`topen", "0`t0`t$url/plain`tplain")
  Start-Sill
  $title = { param($index) ([IO.File]::ReadAllLines("$data\session.txt")[$index + 1] -split "`t")[3] }
  [void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 2
  [void](Invoke-Page $port "$url/form" 'document.forms[0].submit()' $true)
  Start-Sleep -Seconds 1
  Test-That 'form answered by POST' ((Invoke-Page $port "$url/answer" 'document.title') -eq 'answer POST')
  Send-Command ($cmd.SelectTab + 1); [void](Wait-For { (Get-State Live) -eq 2 }); Start-Sleep -Seconds 2
  [void](Invoke-Page $port "$url/sound" 'c = new AudioContext(); o = c.createOscillator(); g = c.createGain(); g.gain.value = 0.01; o.connect(g).connect(c.destination); o.start()' $true)
  Start-Sleep -Seconds 2
  Send-Command ($cmd.SelectTab + 2); [void](Wait-For { (Get-State Live) -eq 3 }); Start-Sleep -Seconds 2
  Send-Command ($cmd.SelectTab + 4); [void](Wait-For { (Get-State Live) -eq 4 }); Start-Sleep -Seconds 2
  Send-Command ($cmd.SelectTab + 3); [void](Wait-For { (Get-State Live) -eq 5 }); Start-Sleep -Seconds 2
  foreach ($i in 1..6) { Send-LowMemory; Start-Sleep -Milliseconds 1200 }
  $left = @(Invoke-RestMethod "http://127.0.0.1:$port/json/list" | ForEach-Object { $_ } | Where-Object { $_.type -eq 'page' } | ForEach-Object { ([Uri]$_.url).AbsolutePath })
  Test-That 'answer to a form is kept' ($left -contains '/answer')
  Test-That 'playing sound is kept' ($left -contains '/sound')
  Test-That 'text typed in a nested cross-origin frame is kept' ($left -contains '/frame')
  Test-That 'ordinary page is discarded' (-not ($left -contains '/plain'))

  'popups'
  $before = Get-State Tabs
  [void](Invoke-Page $port "$url/open" 'void setTimeout(() => window.open("/popup"), 0)' $false)
  Start-Sleep -Seconds 2
  Test-That 'unrequested popup is blocked' ((Get-State Tabs) -eq $before) "($before -> $(Get-State Tabs))"
  [void](Invoke-Page $port "$url/open" 'void window.open("/popup", "_blank", "width=400,height=300")' $true)
  Test-That 'requested popup opens in front' (Wait-For { (Get-State Tabs) -eq $before + 1 -and (Get-State Active) -eq 4 })
  Test-That 'popup talks to its opener' (Wait-For { (Invoke-Page $port "$url/open" 'document.title') -eq 'got login' })
  [void](Invoke-Page $port "$url/popup" 'window.close()' $true)
  Test-That 'popup closes itself' (Wait-For { (Get-State Tabs) -eq $before })
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })

  'content blocking'
  $env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS += ' --host-resolver-rules="MAP ads.test 127.0.0.1"'
  $list = "--filter-list=$url/list"
  Set-Session @("1`t0`t$url/ads`tads")
  Start-Sill @($list)
  $ads = { Invoke-Page $port "$url/ads" 'document.title' }
  [void](Wait-For { (Get-State Status) -eq 2 })
  Test-That 'rules are installed' (Wait-For { (Get-State Rules) -eq 1 })
  [void](Invoke-Page $port "$url/ads" 'location.reload()')
  Test-That 'pattern and domain blocked, exception and rest pass' (Wait-For { (& $ads) -eq 'banner 0 exception 1 domain 0 plain 1' } 10) "($(& $ads))"
  $shown = { Invoke-Page $port "$url/ads" '["sill-generic", "sill-site", "kept"].map((c) => getComputedStyle(document.querySelector("." + c)).display).join(" ")' }
  [void](Invoke-Page $port "$url/ads" 'void (window.__f = fetch("/echo?keep=1&sill_track=2").then((r) => r.text()).then((s) => window.__echo = s))')
  Test-That 'tracking parameter is removed and the privacy signal sent' (Wait-For { (Invoke-Page $port "$url/ads" 'window.__echo || ""') -match 'gpc 1 query \?keep=1<' } 5) "($(Invoke-Page $port "$url/ads" '(window.__echo || "").slice(0, 60)'))"
  [void](Invoke-Page $port "$url/ads" 'void (window.__s = new Promise((done) => { const s = document.createElement("script"); s.src = "/stand-in.js"; s.onload = () => window.__stand = "loaded"; s.onerror = () => window.__stand = "failed"; document.head.append(s) }))')
  Test-That 'a blocked script is replaced by an empty one' (Wait-For { (Invoke-Page $port "$url/ads" 'window.__stand || ""') -eq 'loaded' } 5) "($(Invoke-Page $port "$url/ads" 'window.__stand'))"
  $tabs = Get-State Tabs
  [void](Invoke-Page $port "$url/ads" 'void window.open("http://127.0.0.1:" + location.port + "/plain")' $true)
  Start-Sleep -Seconds 1
  Test-That 'a window to a listed host stays closed' ((Get-State Tabs) -eq $tabs)
  [void](Invoke-Page $port "$url/ads" 'void window.open("/plain")' $true)
  Test-That 'and others open' (Wait-For { (Get-State Tabs) -eq $tabs + 1 } 5)
  Send-Command $cmd.CloseTab
  $path = 'plain?to_page=' + [Uri]::EscapeDataString("http://ads.test:$(([Uri]$url).Port)/plain")
  [void](Invoke-Page $port "$url/ads" "void setTimeout(() => location.href = '/$path', 100)")
  Test-That 'a link that only leads elsewhere is skipped' (Wait-For { try { (Invoke-Page $port 'http://ads.test' 'location.host').StartsWith('ads.test') } catch { $false } } 8)
  [void](Invoke-Page $port 'http://ads.test' "void setTimeout(() => location.href = '$url/ads', 100)")
  [void](Wait-For { try { (Invoke-Page $port "$url/ads" 'document.readyState') -eq 'complete' } catch { $false } } 8)
  $first = { try { Invoke-Page $port "$url/script" 'window.first || ""' } catch { '' } }
  [void](Invoke-Page $port "$url/ads" "void setTimeout(() => location.href = '/script', 50)")
  Test-That 'page scripts run before those of the page' (Wait-For { (& $first) -eq 'true stopped' } 8) "($(& $first))"
  [void](Invoke-Page $port "$url/script" 'void setTimeout(() => location.reload(), 50)'); Start-Sleep -Seconds 1
  Test-That 'and after a reload' (Wait-For { (& $first) -eq 'true stopped' } 8) "($(& $first))"
  [void](Invoke-Page $port "$url/script" "void setTimeout(() => location.href = 'http://ads.test:$(([Uri]$url).Port)/plain', 50)"); Start-Sleep -Seconds 2
  [void](Invoke-Page $port 'http' "void setTimeout(() => location.href = '$url/script', 50)")
  Test-That 'and coming from another site' (Wait-For { (& $first) -eq 'true stopped' } 8) "($(& $first))"
  [void](Invoke-Page $port "$url/script" "void setTimeout(() => location.href = '$url/ads', 50)")
  [void](Wait-For { try { (Invoke-Page $port "$url/ads" 'document.readyState') -eq 'complete' } catch { $false } } 8)
  Test-That 'elements are hidden, by the list and for the site' (Wait-For { (& $shown) -eq 'none none block' } 10) "($(& $shown))"
  Send-Command $cmd.ToggleBlocking
  Test-That 'blocking turns off for the site' (Wait-For { (& $ads) -eq 'banner 1 exception 1 domain 1 plain 1' } 10) "($(& $ads))"
  Test-That 'and shows the elements again' (Wait-For { (& $shown) -eq 'block block block' } 10) "($(& $shown))"
  Save-Shot 'ads-allowed'
  Send-Command $cmd.ToggleBlocking
  Test-That 'and on again' (Wait-For { (& $ads) -eq 'banner 0 exception 1 domain 0 plain 1' } 10) "($(& $ads))"
  Test-That 'site icon in the tab' (Wait-For { (Get-ClientColor 28 (Get-RowY 0)) -eq 0xFF0000 } 10)
  Test-That 'kept larger than the engine gives it' (@(Get-ChildItem "$data\Icons\*.png" | Where-Object { [IO.File]::ReadAllBytes($_.FullName)[19] -eq 64 }).Count -gt 0)
  $workers = @(Invoke-RestMethod "http://127.0.0.1:$port/json/list" | ForEach-Object { $_ } | Where-Object { $_.url -match '^chrome-extension' })
  Test-That 'no extension process' ($workers.Count -eq 0)
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
  Start-Sill @($list)
  Test-That 'icon is back at once after a restart' (Wait-For { (Get-ClientColor 28 (Get-RowY 0)) -eq 0xFF0000 } 2)
  Test-That 'blocks from the first page after a restart' (Wait-For { try { (& $ads) -eq 'banner 0 exception 1 domain 0 plain 1' } catch { $false } } 10)
  Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS

  'closing in the middle of something'
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
  Start-Sill
  [void][Native]::PostMessageW($hwnd, 0x112, [IntPtr]0xF100, [IntPtr]::Zero)   # Alt alone
  Start-Sleep -Milliseconds 500
  Test-That 'closes after Alt' (Stop-Sill)
  Start-Sill
  [void][Native]::PostMessageW($hwnd, 0x112, [IntPtr]0xF100, [IntPtr]32)       # Alt+Space
  Start-Sleep -Milliseconds 500
  Test-That 'closes with the system menu open' (Stop-Sill)
  Start-Sill
  [void][Native]::PostMessageW($hwnd, 0x112, [IntPtr]0xF010, [IntPtr]::Zero)   # moving
  Start-Sleep -Milliseconds 500
  Test-That 'closes while being moved' (Stop-Sill)
  Start-Sill

  'pages of Sill'
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
  Set-Session @("1`t0`t`t")
  Start-Sill
  foreach ($page in 'History', 'Downloads', 'Settings') {
    Send-Command $cmd[$page]
    Test-That "$page opens" (Wait-For { (Get-State Status) -eq 5 } 3)
    Start-Sleep -Milliseconds 300
    Save-Shot "page-$page"
  }
  Test-That 'one tab for each, from the blank one' ((Get-State Tabs) -eq 3)
  Send-Command $cmd.History
  Test-That 'and not a second time' ((Get-State Tabs) -eq 3 -and (Get-State Active) -eq 0)
  Test-That 'no engine for them' ((Get-Engine).Count -eq 0)
  Send-Command $cmd.NewTab
  Send-Input $plain
  [void](Wait-For { (Get-State Status) -eq 2 })
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
  Start-Sill
  Test-That 'they come back with the session' ((Get-State Tabs) -eq 4)
  Test-That 'files are not visits' (-not (Test-Path "$data\history.txt") -or -not ((Get-Content "$data\history.txt" -Raw) -match 'file:|sill:'))

  'downloads and history'
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
  $env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=*"
  New-Item -ItemType Directory -Force "$work\dl" | Out-Null
  [IO.File]::WriteAllText("$data\settings.txt", "sill-settings 1`ndownload_dir=$work\dl`n", (New-Object Text.UTF8Encoding $false))
  Set-Session @("1`t0`t$url/plain`tplain")
  Start-Sill
  [void](Wait-For { (Get-State Status) -eq 2 })
  Test-That 'a visit is written down' (Wait-For { (Test-Path "$data\history.txt") -and (Get-Content "$data\history.txt" -Raw).Contains("$url/plain`tplain") } 8)
  Send-Command $cmd.Find
  $bar = [Native]::FindWindowExW([IntPtr]::Zero, [IntPtr]::Zero, 'SillFindBar', [NullString]::Value)
  foreach ($c in 'plain'.ToCharArray()) { [void][Native]::PostMessageW($bar, 0x102, [IntPtr][int]$c, [IntPtr]::Zero) }
  Test-That 'text is found in the page' (Wait-For { (Get-State Found) -gt 0 } 5) "($(Get-State Found))"
  Save-Shot 'find' $bar
  [void][Native]::PostMessageW($bar, 0x102, [IntPtr][int][char]'z', [IntPtr]::Zero)
  Test-That 'and not when it is not there' (Wait-For { (Get-State Found) -eq 0 } 5)
  [void][Native]::PostMessageW($bar, 0x100, [IntPtr]27, [IntPtr]::Zero); Start-Sleep -Milliseconds 200
  Send-Command $cmd.Find
  [void][Native]::PostMessageW($bar, 0x100, [IntPtr]13, [IntPtr]::Zero); Start-Sleep -Milliseconds 400
  Test-That 'a page remembers its own text' ((Get-State Found) -eq 0)
  [void][Native]::PostMessageW($bar, 0x100, [IntPtr]8, [IntPtr]::Zero)
  foreach ($c in 'pla'.ToCharArray()) { [void][Native]::PostMessageW($bar, 0x102, [IntPtr][int]$c, [IntPtr]::Zero) }
  [void](Wait-For { (Get-State Found) -gt 0 } 5)
  [void](Invoke-Page $port "$url/plain" 'void setTimeout(() => history.pushState(0, "", "/plain?other"), 10)'); Start-Sleep -Milliseconds 600
  Send-Command $cmd.FindNext; Start-Sleep -Milliseconds 400
  [void][Native]::PostMessageW($bar, 0x102, [IntPtr][int][char]'l', [IntPtr]::Zero)
  Test-That 'and another one starts with none' (Wait-For { (Get-State Found) -eq 1 } 5) "($(Get-State Found))"
  [void][Native]::PostMessageW($bar, 0x100, [IntPtr]27, [IntPtr]::Zero); Start-Sleep -Milliseconds 300
  [void](Invoke-Page $port "$url/plain" 'void setTimeout(() => history.pushState(0, "", "/plain"), 10)'); Start-Sleep -Milliseconds 600
  Test-That 'sites are asked for the languages of the user' ((Invoke-Page $port "$url/plain" 'navigator.language').StartsWith((Get-Culture).TwoLetterISOLanguageName) -or (Get-Culture).Name -eq '')
  $menu = { $h = [IntPtr]::Zero; while (($h = [Native]::FindWindowExW([IntPtr]::Zero, $h, 'SillMenu', [NullString]::Value)) -ne [IntPtr]::Zero) { return $h } }
  # The button answers once the menu has gone.
  $click = [PowerShell]::Create().AddScript({ param($web, $port, $url) . $web; Send-PageButton $port $url 200 200 'right' }).AddArgument("$PSScriptRoot\web.ps1").AddArgument($port).AddArgument("$url/plain")
  $wait = $click.BeginInvoke()
  Test-That 'a page has a menu drawn by Sill' (Wait-For { (Get-State Menu) -eq 1 } 5)
  Start-Sleep -Milliseconds 400; Save-Shot 'menu' (& $menu)
  [void][Native]::PostMessageW((& $menu), 0x100, [IntPtr]27, [IntPtr]::Zero)
  Test-That 'and Escape closes it' (Wait-For { (Get-State Menu) -eq 0 } 3)
  [void]$wait.AsyncWaitHandle.WaitOne(5000); $click.Dispose()
  Send-Mouse 0x204 80 (Get-RowY 0) 2; Send-Mouse 0x205 80 (Get-RowY 0)
  Test-That 'so has a tab' (Wait-For { (Get-State Menu) -eq 1 } 3)
  Start-Sleep -Milliseconds 400; Save-Shot 'menu-tab' (& $menu)
  [void][Native]::PostMessageW((& $menu), 0x100, [IntPtr]27, [IntPtr]::Zero)
  [void](Wait-For { (Get-State Menu) -eq 0 } 3)
  Send-Command $cmd.DevTools
  Test-That 'the developer tools are beside the page' (Wait-For { (Get-State Tools) -eq 1 } 3)
  $tree = { try { Invoke-Page $port 'devtools://' '(function has(n) { return (n.textContent || "").includes("plain") || [...(n.querySelectorAll ? n.querySelectorAll("*") : [])].some((e) => e.shadowRoot && has(e.shadowRoot)) })(document.body)' } catch { $false } }
  Test-That 'and show its elements' (Wait-For { (& $tree) -eq $true } 15)
  Start-Sleep -Seconds 2; Save-Shot 'tools'
  Send-Command $cmd.DevTools
  Test-That 'and close' (Wait-For { (Get-State Tools) -eq 0 } 3)
  # How long they take to come, and the longest the window could not answer meanwhile: on this
  # page, then on one that is large.
  $open = {
    $watch = [Diagnostics.Stopwatch]::StartNew(); Send-Command $cmd.DevTools
    $view = 0; $shown = 0; $stall = 0; $settled = 0
    while ($watch.ElapsedMilliseconds -lt 15000 -and ($shown -eq 0 -or $watch.ElapsedMilliseconds -lt $shown + 1500)) {
      $before = $watch.ElapsedMilliseconds
      $stage = Get-State ToolsStage
      $stall = [math]::Max($stall, $watch.ElapsedMilliseconds - $before)
      if ($stage -ge 2 -and $view -eq 0) { $view = $watch.ElapsedMilliseconds }
      if ($stage -ge 3 -and $shown -eq 0) { $shown = $watch.ElapsedMilliseconds }
      Start-Sleep -Milliseconds 5
    }
    Send-Command $cmd.DevTools; [void](Wait-For { (Get-State Tools) -eq 0 } 3); Start-Sleep -Milliseconds 500
    "view $view ms, page $shown ms, window held $stall ms"
  }
  $small = & $open
  [void](Invoke-Page $port "$url/plain" 'void (() => { const s = document.createElement("style"); s.textContent = Array.from({ length: 400 }, (_, i) => `.c${i} > div:nth-child(${i % 7 + 1}) { color: rgb(${i % 255}, 0, 0); margin: ${i % 9}px }`).join("\n"); document.head.append(s); const f = document.createDocumentFragment(); for (let i = 0; i < 2000; i++) { const d = document.createElement("div"); d.className = `c${i % 400}`; d.innerHTML = "<div><span>x</span><b>y</b></div>".repeat(5); f.append(d) } document.body.append(f) })()')
  $large = & $open
  "  note  developer tools: $small; on a large page $large"
  $marks = { if (Test-Path "$data\bookmarks.txt") { [IO.File]::ReadAllText("$data\bookmarks.txt") } else { '' } }
  Send-Command $cmd.ToggleBookmark
  Test-That 'a page is kept as a bookmark' ((& $marks).Contains("$url/plain`tplain"))
  Save-Shot 'star'
  Send-Command $cmd.Bookmarks
  Test-That 'the bookmarks open in a tab' (Wait-For { (Get-State Status) -eq 5 } 3)
  Start-Sleep -Milliseconds 600; Save-Shot 'bookmarks'
  Send-Command $cmd.ToggleBookmark
  Test-That 'a page of Sill is not kept' (-not (& $marks).Contains('sill:'))
  $tabs = Get-State Tabs
  Send-Mouse 0x201 29 105 1; Send-Mouse 0x202 29 105
  Test-That 'a bookmark in the column opens in the tab in front, though another has it' ((Wait-For { (Get-State Status) -eq 2 } 3) -and (Get-State Tabs) -eq $tabs -and (Wait-For { @(Invoke-RestMethod "http://127.0.0.1:$port/json/list" | ForEach-Object { $_ } | Where-Object { $_.url -eq "$url/plain" }).Count -eq 2 } 5))
  Send-Command $cmd.ShowBookmarks
  Test-That 'the latest are in a card' ((Get-State Popover) -eq 1)
  $card = { [Native]::FindWindowExW([IntPtr]::Zero, [IntPtr]::Zero, 'SillPopover', [NullString]::Value) }
  Start-Sleep -Milliseconds 400; Save-Shot 'card-bookmarks' (& $card)
  Send-Command $cmd.SelectTab
  Test-That 'which goes with another tab' ((Get-State Popover) -eq 0)
  Send-Command ($cmd.SelectTab + 1)
  Send-Command $cmd.CloseTab
  [void](Wait-For { (Get-State Status) -eq 2 })
  Send-Command $cmd.ToggleBookmark
  Test-That 'and no longer when asked again' ((& $marks) -eq '')
  $save = 'void (() => { const a = document.createElement("a"); a.href = "/echo"; a.download = "got.txt"; document.body.append(a); a.click() })()'
  [IO.File]::WriteAllText("$work\dl\got.txt", 'there before')
  [void](Invoke-Page $port "$url/plain" $save $true)
  Test-That 'a download goes to the chosen folder, beside one of the same name' (Wait-For { Test-Path "$work\dl\got (2).txt" } 10)
  Test-That 'a download shows itself' (Wait-For { (Get-State Popover) -eq 1 } 3)
  Test-That 'which is not touched' ([IO.File]::ReadAllText("$work\dl\got.txt") -eq 'there before')
  Test-That 'and is in the list, done' (Wait-For { try { @((Get-Content "$data\downloads.txt" -ErrorAction Stop) | Where-Object { $_ -match "^\d+`t2`t" }).Count -eq 1 } catch { $false } } 5)
  [void](Invoke-Page $port "$url/plain" 'void setTimeout(() => location.href = "http://localhost:1/none", 50)'); Start-Sleep -Seconds 4
  Send-Command $cmd.NewTab
  Start-Sleep -Milliseconds 500
  $tabs = Get-State Tabs
  $edit = [Native]::FindWindowExW($hwnd, [IntPtr]::Zero, 'Edit', [NullString]::Value)
  [void][Native]::SendMessageW($edit, 0xC, [IntPtr]::Zero, 'plai')
  Save-Shot 'suggestions'
  [void][Native]::SendMessageW($edit, 0x100, [IntPtr]40, [IntPtr]::Zero)
  [void][Native]::SendMessageW($edit, 0x100, [IntPtr]13, [IntPtr]::Zero)
  Test-That 'a suggestion is opened with the arrow and Enter' (Wait-For { (Get-State Status) -eq 2 } 8)
  Send-Mouse 0x201 60 ([int]((Get-ClientHeight) - 23)) 1
  Send-Mouse 0x202 60 ([int]((Get-ClientHeight) - 23))
  Test-That 'the column shows the latest downloads' (Wait-For { (Get-State Popover) -eq 1 } 3)
  Start-Sleep -Milliseconds 400; Save-Shot 'card-downloads' (& $card)
  Send-Command $cmd.Downloads
  Test-That 'and opens all of them' (Wait-For { (Get-State Status) -eq 5 } 3)
  Test-That 'a page that failed is not a visit' (-not (Get-Content "$data\history.txt" -Raw).Contains('/none'))
  Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS

  'minimized'
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
  Set-Session @("1`t0`t$plain`tplain")
  Start-Sill @('--no-blocking', '--suspend-after-ms=1500')
  [void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 2
  Test-That 'the page in front is not suspended' ((Get-State Suspended) -eq 0)
  [void][Native]::ShowWindow($hwnd, 6)
  Test-That 'it is while minimized' (Wait-For { (Get-State Suspended) -eq 1 } 10)
  [void][Native]::ShowWindow($hwnd, 9)
  Test-That 'and wakes when restored' (Wait-For { (Get-State Suspended) -eq 0 } 5)
  [void][Native]::ShowWindow($hwnd, 6); Start-Sleep -Milliseconds 300; [void][Native]::ShowWindow($hwnd, 9); Start-Sleep -Seconds 3
  Test-That 'a short minimize suspends nothing' ((Get-State Suspended) -eq 0)

  'many tabs'
  Test-That 'clean exit' (Stop-Sill)
  Test-That 'no engine process left' (Wait-For { (Get-Engine).Count -eq 0 })
  Set-Session (@("1`t0`t$last`tlast") + (1..399 | ForEach-Object { "0`t0`t$plain`?n=$_`tplain $_" }))
  Start-Sill
  [void](Wait-For { (Get-State Status) -eq 2 })
  Start-Sleep -Seconds 3; $process.Refresh()
  $mb = [math]::Round($process.PrivateMemorySize64 / 1MB, 1)
  Test-That '400 tabs, one live page' ((Get-State Tabs) -eq 400 -and (Get-State Live) -eq 1)
  Test-That 'shell under 16 MB private' ($NoLimits -or $mb -lt 16) "($mb MB, engine commit $(Get-State CommitMb) MB)"
  Save-Shot 'many-tabs'
  Test-That 'clean exit' (Stop-Sill)
} catch {
  "  FAIL  $($_.Exception.Message) at line $($_.InvocationInfo.ScriptLineNumber)"
  $script:failures++
} finally {
  if ($server) { Stop-WebServer $server }
  if ($process -and -not $process.HasExited) { Stop-Process -Id $process.Id -Force }
  [void](Wait-For { (Get-Engine).Count -eq 0 })
  Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}
"$script:failures failed checks"
exit [int]($script:failures -ne 0)
