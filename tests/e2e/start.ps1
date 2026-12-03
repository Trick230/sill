# Sill started by a program that asks for a hidden window, as one that opens a link from a script may.
# Run by run.ps1 -Only start, with its helpers.

'started hidden'
if (-not $process.HasExited) {
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
}
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class Seen {
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int how);
}
'@
function Start-As([string]$style) {
  $script:process = Start-Process $Exe -WindowStyle $style -ArgumentList @("--data-dir=$data", '--test-hooks', '--no-blocking') -PassThru
  $script:hwnd = [IntPtr]::Zero
  [void](Wait-For {
    $h = [IntPtr]::Zero
    while (($h = [Native]::FindWindowExW([IntPtr]::Zero, $h, 'SillWindow', [NullString]::Value)) -ne [IntPtr]::Zero) {
      $owner = 0; [void][Native]::GetWindowThreadProcessId($h, [ref]$owner)
      if ($owner -eq $process.Id) { $script:hwnd = $h; return $true }
    }
    return $false
  })
}
Set-Session @("1`t0`t`t")
Start-As 'Hidden'
Test-That 'its window is shown all the same' (Wait-For { [Seen]::IsWindowVisible($hwnd) } 3)
[void][Seen]::ShowWindow($hwnd, 0)
$second = Start-Process $Exe -WindowStyle Hidden -ArgumentList @("--data-dir=$data", '--no-blocking') -PassThru
[void]$second.WaitForExit(5000)
Test-That 'and by another start, were it hidden' (Wait-For { [Seen]::IsWindowVisible($hwnd) } 3)
Test-That 'clean exit' (Stop-Sill)
Start-As 'Minimized'
Test-That 'one asked to be minimized is' (Wait-For { [Seen]::IsIconic($hwnd) } 3)
Test-That 'clean exit' (Stop-Sill)

'closed while the engine starts'
$web = Start-WebServer @{ '/a' = '<title>a</title>a' }
$left = 0
foreach ($i in 1..8) {
  Set-Session @("1`t0`t$($web.Url)/a`ta")
  Start-Sill
  [void](Stop-Sill)
  if (-not (Wait-For { (Get-Engine).Count -eq 0 } 5)) { $left++; Get-Engine | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue } }
}
Test-That 'it ends with Sill' ($left -eq 0) "($left of 8 left one)"
Stop-WebServer $web
