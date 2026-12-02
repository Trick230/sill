# Profiles, spaces and private tabs. Run by run.ps1 -Only spaces, with its helpers.

'profiles and spaces'
Test-That 'clean exit' (Stop-Sill)
[void](Wait-For { (Get-Engine).Count -eq 0 })
$web = Start-WebServer @{ '/a' = '<title>a</title>a'; '/b' = '<title>b</title>b'; '/c' = '<title>c</title>c'; '/d' = '<title>d</title>d' }
$site = $web.Url
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=*"
Set-Session @("1`t0`t$site/a`ta")
Start-Sill
[void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 2
[void](Invoke-Page $port "$site/a" "document.cookie = 'who=me; max-age=9999'")
$alone = Get-State CommitMb
function Get-Window([string]$class) {
  $h = [IntPtr]::Zero
  while (($h = [Native]::FindWindowExW([IntPtr]::Zero, $h, $class, [NullString]::Value)) -ne [IntPtr]::Zero) {
    $owner = 0; [void][Native]::GetWindowThreadProcessId($h, [ref]$owner)
    if ($owner -eq $process.Id) { return $h }
  }
}
# The button of the profile, and a row of its menu.
function Select-ProfileRow([int]$row) {
  $r = New-Object Native+Rect; [void][Native]::GetClientRect($hwnd, [ref]$r)
  $y = [int](Get-ClientHeight) - 24
  Send-Mouse 0x201 208 $y 1; Send-Mouse 0x202 208 $y
  [void](Wait-For { (Get-State Menu) -eq 1 } 3)
  Start-Sleep -Milliseconds 300; Save-Shot 'profile-menu' (Get-Window 'SillMenu')
  foreach ($i in 1..$row) { [void][Native]::PostMessageW((Get-Window 'SillMenu'), 0x100, [IntPtr]40, [IntPtr]::Zero) }
  [void][Native]::PostMessageW((Get-Window 'SillMenu'), 0x100, [IntPtr]13, [IntPtr]::Zero)
  [void](Wait-For { (Get-State Menu) -eq 0 } 3)
}
function Submit-Dialog([string]$text) {
  [void](Wait-For { (Get-State Dialog) -eq 1 } 3); Start-Sleep -Milliseconds 700
  if ($text) {
    $edit = [Native]::FindWindowExW((Get-Window 'SillDialog'), [IntPtr]::Zero, 'Edit', [NullString]::Value)
    [void][Native]::SendMessageW($edit, 0xC, [IntPtr]::Zero, $text)
  }
  Save-Shot 'space-dialog' (Get-Window 'SillDialog')
  [void][Native]::PostMessageW((Get-Window 'SillDialog'), 0x100, [IntPtr]13, [IntPtr]::Zero)
  [void](Wait-For { (Get-State Dialog) -eq 0 } 3)
}
function Open-Here([string]$path) {
  Send-Input "$site$path"
  return Wait-For { try { (Invoke-Page $port "$site$path" 'document.title') -eq $path.Substring(1) } catch { $false } } 15
}

Select-ProfileRow 2
Submit-Dialog 'Work'
$work2 = Get-State Space
Test-That 'a new space comes in front with a blank tab' ($work2 -ne 1 -and (Get-State Tabs) -eq 1 -and (Get-State Status) -eq 0)
Test-That 'its pages open' (Open-Here '/b')
Test-That 'signed in as the rest of the profile' ((Invoke-Page $port "$site/b" 'document.cookie') -eq 'who=me')
Start-Sleep -Milliseconds 600; Save-Shot 'spaces'
Send-Command $cmd.SelectSpace
Test-That 'the other one is as it was' ((Get-State Space) -eq 1 -and (Get-State Status) -eq 2 -and (Get-State Tabs) -eq 1)

Select-ProfileRow 3
Submit-Dialog 'Second'
$profile2 = Get-State Space
Test-That 'a new profile comes in front' ($profile2 -ne 1 -and $profile2 -ne $work2)
Test-That 'its pages open too' (Open-Here '/c')
Test-That 'without the sign-ins of the first' ((Invoke-Page $port "$site/c" 'document.cookie') -eq '')
Start-Sleep -Seconds 3
"  note  engine commit $alone MB with one page, $(Get-State CommitMb) MB with three in two profiles"
$own = @(Get-ChildItem $data -Filter 'history-profile-*.txt')
Test-That 'and with a history of its own' ($own.Count -eq 1 -and (Get-Content $own[0].FullName -Raw).Contains('/c') -and -not (Get-Content "$data\history.txt" -Raw).Contains('/c'))
Select-ProfileRow 1
Test-That 'back to the first profile' ((Get-State Space) -eq 1)

Send-Command $cmd.Private
Test-That 'private tabs come in front' ((Get-State Space) -eq 4294967295 -and (Get-State Status) -eq 0)
Test-That 'their pages open' (Open-Here '/d')
Test-That 'without any sign-in' ((Invoke-Page $port "$site/d" 'document.cookie') -eq '')
Start-Sleep -Seconds 2; Save-Shot 'private'
Test-That 'and are not written down' (-not (Get-ChildItem $data -Filter 'history*.txt' | Where-Object { (Get-Content $_.FullName -Raw).Contains('/d') }))
Send-Command $cmd.Private
Test-That 'and go' ((Get-State Space) -eq 1 -and (Get-State Tabs) -eq 1)
Send-Command $cmd.Private
Test-That 'for good' ((Get-State Tabs) -eq 1 -and (Get-State Status) -eq 0)
Test-That 'the page is gone too' (-not (Get-ChildItem $data -Filter 'session*.txt' | Where-Object { (Get-Content $_.FullName -Raw).Contains('/d') }))
Send-Command $cmd.CloseTab
Test-That 'closing the last private tab ends them' (Wait-For { (Get-State Space) -eq 1 } 5) "space $(Get-State Space)"

Send-Command ($cmd.SelectSpace + 1)
Test-That 'clean exit' (Stop-Sill)
[void](Wait-For { (Get-Engine).Count -eq 0 })
Start-Sill
[void](Wait-For { (Get-State Status) -eq 2 })
Test-That 'the space is the same after a restart' ((Get-State Space) -eq $work2)
Send-Command $cmd.SelectSpace
Test-That 'and the others have their tabs' ((Get-State Space) -eq 1 -and (Get-State Tabs) -eq 1 -and (Wait-For { (Get-State Status) -eq 2 } 10))
Send-Command $cmd.Settings; Start-Sleep -Milliseconds 500; Save-Shot 'settings'
Send-Command $cmd.CloseTab
# One that is signed in apart, and then gone with what it held.
Select-ProfileRow 3
[void](Wait-For { (Get-State Dialog) -eq 1 } 3); Start-Sleep -Milliseconds 700
$dialog = Get-Window 'SillDialog'
$edit = [Native]::FindWindowExW($dialog, [IntPtr]::Zero, 'Edit', [NullString]::Value)
[void][Native]::SendMessageW($edit, 0xC, [IntPtr]::Zero, 'Apart')
[void][Native]::PostMessageW($edit, 0x100, [IntPtr]9, [IntPtr]::Zero); Start-Sleep -Milliseconds 200
[void][Native]::PostMessageW($dialog, 0x100, [IntPtr]32, [IntPtr]::Zero); Start-Sleep -Milliseconds 200
Save-Shot 'space-apart' $dialog
[void][Native]::PostMessageW($dialog, 0x100, [IntPtr]13, [IntPtr]::Zero)
[void](Wait-For { (Get-State Dialog) -eq 0 } 3)
$apart = Get-State Space
Test-That 'a space may be signed in apart' ((Open-Here '/c') -and (Invoke-Page $port "$site/c" 'document.cookie') -eq '')
$y = [int](Get-ClientHeight) - 62
Send-Mouse 0x204 82 $y 2; Send-Mouse 0x205 82 $y
[void](Wait-For { (Get-State Menu) -eq 1 } 3); Start-Sleep -Milliseconds 300
Save-Shot 'space-menu' (Get-Window 'SillMenu')
[void][Native]::PostMessageW((Get-Window 'SillMenu'), 0x100, [IntPtr]38, [IntPtr]::Zero)
[void][Native]::PostMessageW((Get-Window 'SillMenu'), 0x100, [IntPtr]13, [IntPtr]::Zero)
Submit-Dialog ''
Test-That 'and is deleted' (Wait-For { (Get-State Space) -ne $apart -and -not (Test-Path "$data\session-$apart.txt") } 5) "($(Test-Path "$data\session-$apart.txt"))"
Test-That 'with what it held' (Wait-For { (Test-Path "$data\spaces-erase.txt") -and -not (Get-Content "$data\spaces-erase.txt" -Raw) } 15)
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
Stop-WebServer $web
