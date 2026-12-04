# Spaces in windows of their own. Run by run.ps1 -Only windows, with its helpers.

'windows'
Test-That 'clean exit' (Stop-Sill)
[void](Wait-For { (Get-Engine).Count -eq 0 })
$web = Start-WebServer @{ '/a' = '<title>a</title>a'; '/b' = '<title>b</title>b'; '/c' = '<title>c</title>c' }
$site = $web.Url
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=*"
try {
  Set-Session @("1`t0`t$site/a`ta")
  [IO.File]::WriteAllText("$data\session-2.txt", "sill-session 1`n1`t0`t$site/b`tb`n")
  Start-Sill
  [void](Wait-For { (Get-State Status) -eq 2 })
  $first = $hwnd

  function Get-Windows([string]$class, [switch]$Visible) {
    $h = [IntPtr]::Zero
    while (($h = [Native]::FindWindowExW([IntPtr]::Zero, $h, $class, [NullString]::Value)) -ne [IntPtr]::Zero) {
      $owner = 0; [void][Native]::GetWindowThreadProcessId($h, [ref]$owner)
      if ($owner -ne $process.Id) { continue }
      # WS_VISIBLE, as the desktop of the tests is not the one in front.
      if ($Visible -and -not ([Win]::GetWindowLongW($h, -16) -band 0x10000000)) { continue }
      $h
    }
  }
  Add-Type -Namespace '' -Name Win -MemberDefinition '[DllImport("user32.dll")] public static extern int GetWindowLongW(System.IntPtr h, int i);'
  function Get-Menu { Get-Windows 'SillMenu' -Visible | Select-Object -First 1 }
  function Invoke-Keys([IntPtr]$to, [int[]]$keys) {
    foreach ($k in $keys) { [void][Native]::PostMessageW($to, 0x100, [IntPtr]$k, [IntPtr]::Zero) }
  }
  # The first row of the menu of a space.
  function Open-InWindow([int]$index) {
    $before = @(Get-Windows 'SillWindow' -Visible)
    $y = [int](Get-ClientHeight) - 62
    Send-Mouse 0x204 (18 + 32 * $index) $y 2; Send-Mouse 0x205 (18 + 32 * $index) $y
    [void](Wait-For { (Get-State Menu) -eq 1 } 3); Start-Sleep -Milliseconds 300
    Save-Shot 'window-menu' (Get-Menu)
    Invoke-Keys (Get-Menu) @(40, 13)
    [void](Wait-For { @(Get-Windows 'SillWindow' -Visible).Count -gt $before.Count } 5)
    $made = @(Get-Windows 'SillWindow' -Visible | Where-Object { $before -notcontains $_ })
    if ($made.Count -eq 1) { $made[0] } else { [IntPtr]::Zero }
  }
  function Use-Window([IntPtr]$to) { $script:hwnd = $to }
  function Close-Window([IntPtr]$which) {
    [void][Native]::PostMessageW($which, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
    Wait-For { @(Get-Windows 'SillWindow' -Visible) -notcontains $which } 5
  }
  function Open-Here([string]$path) {
    Send-Command $cmd.FocusField; Start-Sleep -Milliseconds 300
    Send-Input "$site$path"
    return Wait-For { try { (Invoke-Page $port "$site$path" 'document.title') -eq $path.Substring(1) } catch { $false } } 15
  }

  # A second space, whose page is alive behind the first.
  $r = New-Object Native+Rect; [void][Native]::GetClientRect($hwnd, [ref]$r)
  $y = [int](Get-ClientHeight) - 24
  Send-Mouse 0x201 208 $y 1; Send-Mouse 0x202 208 $y
  [void](Wait-For { (Get-State Menu) -eq 1 } 3); Start-Sleep -Milliseconds 300
  Invoke-Keys (Get-Menu) @(40, 40, 13)
  [void](Wait-For { (Get-State Dialog) -eq 1 } 3); Start-Sleep -Milliseconds 700
  $dialog = Get-Windows 'SillDialog' -Visible | Select-Object -First 1
  $edit = [Native]::FindWindowExW($dialog, [IntPtr]::Zero, 'Edit', [NullString]::Value)
  [void][Native]::SendMessageW($edit, 0xC, [IntPtr]::Zero, 'Work')
  Invoke-Keys $dialog @(13)
  [void](Wait-For { (Get-State Space) -ne 1 } 5)
  $work2 = Get-State Space
  Test-That 'there are two spaces' ($work2 -ne 1 -and (Open-Here '/b'))
  [void](Invoke-Page $port "$site/a" 'window.mark = 7')

  $second = Open-InWindow 0
  Test-That 'a space opens in a window of its own' ($second -ne [IntPtr]::Zero)
  Test-That 'the first keeps the other' ((Get-State Space) -eq $work2 -and (Get-State Tabs) -eq 1)
  Use-Window $second
  Test-That 'the new one has its tabs' ((Get-State Space) -eq 1 -and (Get-State Tabs) -eq 1 -and (Wait-For { (Get-State Status) -eq 2 } 10))
  Test-That 'and its page was not loaded again' ((Invoke-Page $port "$site/a" 'window.mark') -eq 7)
  Test-That 'which shows itself' (Wait-For { (Invoke-Page $port "$site/a" 'document.visibilityState') -eq 'visible' } 5)
  Start-Sleep -Milliseconds 600; Save-Shot 'window-second'
  Test-That 'and opens others' (Open-Here '/c')
  Test-That 'a space is in one window only' ((Open-InWindow 1) -eq [IntPtr]::Zero)
  Invoke-Keys $hwnd @(27); [void](Wait-For { (Get-State Menu) -eq 0 } 3)
  Send-Command ($cmd.SelectSpace + 1)
  Test-That 'also when it is chosen' ((Get-State Space) -eq 1)

  # What both write.
  Send-Command $cmd.ToggleBookmark
  Use-Window $first
  Send-Command $cmd.ToggleBookmark
  $marks = Get-Content "$data\bookmarks.txt" -Raw
  Test-That 'both keep bookmarks' ($marks.Contains('/b') -and $marks.Contains('/c'))

  # Private tabs are in one.
  Send-Command $cmd.Private
  Test-That 'private tabs' ((Get-State Space) -eq 4294967295)
  Use-Window $second; Send-Command $cmd.Private
  Test-That 'are in one window' ((Get-State Space) -eq 1)
  Use-Window $first; Send-Command $cmd.Private
  Test-That 'and end there' ((Get-State Space) -eq $work2)

  # The engine ends under both.
  $browser = Get-Engine | Where-Object { $_.CommandLine -notmatch '--type=' }
  Stop-Process -Id $browser.ProcessId -Force
  foreach ($w in $first, $second) {
    Use-Window $w
    Test-That 'a page says that the engine stopped' (Wait-For { (Get-State Status) -eq 3 } 10)
  }
  [void](Wait-For { (Get-Engine).Count -eq 0 })
  foreach ($w in $first, $second) {
    Use-Window $w; Send-Command $cmd.Reload
    Test-That 'and comes back' (Wait-For { (Get-State Status) -eq 2 } 15)
  }

  # Ended at once, both come back.
  Use-Window $first; Start-Sleep -Seconds 2
  Stop-Process -Id $process.Id -Force; [void]$process.WaitForExit(5000)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
  Start-Sill
  Test-That 'both windows come back' (Wait-For { @(Get-Windows 'SillWindow' -Visible).Count -eq 2 } 10)
  $spaces = foreach ($w in Get-Windows 'SillWindow' -Visible) { Use-Window $w; [void](Wait-For { (Get-State Status) -eq 2 } 15); Get-State Space }
  Test-That 'each with its space' ((@($spaces | Sort-Object) -join ' ') -eq "1 $work2") "($spaces)"
  foreach ($w in Get-Windows 'SillWindow' -Visible) {
    Use-Window $w
    if ((Get-State Space) -eq 1) { $second = $w } else { $first = $w }
  }
  Use-Window $first
  Test-That 'one closes' (Close-Window $second)
  Test-That 'and the other stays' (-not $process.HasExited -and (Get-State Space) -eq $work2 -and (Get-State Status) -eq 2)
  Send-Command $cmd.SelectSpace
  Test-That 'with the space that was closed' ((Get-State Space) -eq 1 -and (Get-State Tabs) -eq 1 -and (Wait-For { (Get-State Status) -eq 2 } 10))
  Test-That 'as it was' ((Get-Content "$data\session.txt" -Raw).Contains('/c'))

  $process.Refresh(); $private = $process.PrivateMemorySize64
  foreach ($i in 1..4) {
    $again = Open-InWindow 1
    if ($again -eq [IntPtr]::Zero) { break }
    Start-Sleep -Milliseconds 500
    [void](Close-Window $again)
  }
  Start-Sleep -Seconds 1; $process.Refresh()
  "  note  $([math]::Round(($process.PrivateMemorySize64 - $private) / 1MB / 4, 1)) MB more for each window opened and closed"
  Test-That 'the last ends Sill' (Stop-Sill)
  Test-That 'no engine process left' (Wait-For { (Get-Engine).Count -eq 0 })
} finally {
  Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
  Stop-WebServer $web
}
