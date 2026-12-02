# What pages ask, and what stands in the place of those that fail. Run by run.ps1, with its helpers.

'what pages ask'
if (-not $process.HasExited) {
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
}
$asks = Start-WebServer @{
  '/ask'   = '<title>ask</title><body style="margin:0"><a href="/there" style="display:block;width:300px;height:100px">link</a>'
  '/pick' = '<title>pick</title><body style="margin:0"><select id=s style="width:200px;height:30px;display:block"><option>One<option>Two<optgroup label=More><option disabled>Three<option>Four</optgroup></select><input id=d type=date value=2026-12-01 style="width:200px;height:30px;display:block"><input id=c type=color value="#ff0000" style="width:60px;height:30px;display:block"><script>window.heard = []; for (const e of [s, d, c]) for (const t of ["input", "change"]) e.addEventListener(t, () => heard.push(e.id + t + e.value))</script>'
  '/other' = '<title>other</title>other'
  '/private' = '<title>private {AUTH}</title>private'
}
$secure = Start-SecureServer '<title>secure</title>secure'
$ask = "$($asks.Url)/ask"
$askPort = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$askPort --remote-allow-origins=*"
[IO.File]::WriteAllText("$data\zoom.txt", "150 $(([Uri]$ask).Authority)`n", (New-Object Text.UTF8Encoding $false))
Set-Session @("1`t0`t$ask`task", "0`t0`t$($asks.Url)/other`tother")
Start-Sill
[void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 2
$card = { $h = [IntPtr]::Zero
  while (($h = [Native]::FindWindowExW([IntPtr]::Zero, $h, 'SillDialog', [NullString]::Value)) -ne [IntPtr]::Zero) {
    $owner = 0; [void][Native]::GetWindowThreadProcessId($h, [ref]$owner)
    if ($owner -eq $process.Id) { return $h }
  } }
$key = { param($code) if ($code -eq 13) { Start-Sleep -Milliseconds 600 }; [void][Native]::PostMessageW((& $card), 0x100, [IntPtr]$code, [IntPtr]::Zero) }
$asked = { Wait-For { (Get-State Dialog) -eq 1 } 5 }
$gone = { Wait-For { (Get-State Dialog) -eq 0 } 5 }
$later = { param($script) [void](Invoke-Page $askPort $ask "void setTimeout(() => { $script }, 20)" $true) }
$value = { param($script) Invoke-Page $askPort $ask $script }

Test-That 'the zoom of a site is kept' ((& $value 'String(Math.round(devicePixelRatio / (screen.width * devicePixelRatio / screen.width) * 100))') -and (& $value 'innerWidth') -lt 900) "($(& $value 'innerWidth') wide)"
Send-Command $cmd.ZoomReset
Test-That 'and its sign is shown' ((Get-State ZoomSign) -eq 1)
Start-Sleep -Milliseconds 1500
Test-That 'and forgotten when it is the usual one' (-not (Get-Content "$data\zoom.txt" -Raw))

& $later "alert('hello'); window.told = 1"
Test-That 'an alert is drawn by Sill' (& $asked)
Start-Sleep -Milliseconds 400; Save-Shot 'alert' (& $card)
& $key 13
Test-That 'and answered' ((& $gone) -and (Wait-For { (& $value 'window.told') -eq 1 } 3))
& $later "window.sure = confirm('Sure?')"
[void](& $asked); Start-Sleep -Milliseconds 400; Save-Shot 'confirm' (& $card)
& $key 13; [void](& $gone)
Test-That 'a confirm is accepted' (Wait-For { (& $value 'window.sure') -eq $true } 3)
& $later "window.sure = confirm('Sure?')"
[void](& $asked); & $key 27; [void](& $gone)
Test-That 'or taken back' (Wait-For { (& $value 'window.sure') -eq $false } 3)
& $later "window.said = prompt('Name?', 'a')"
[void](& $asked)
$edit = [Native]::FindWindowExW((& $card), [IntPtr]::Zero, 'Edit', [NullString]::Value)
[void][Native]::SendMessageW($edit, 0xC, [IntPtr]::Zero, 'Sill')
Start-Sleep -Milliseconds 600; Save-Shot 'prompt' (& $card)
[void][Native]::PostMessageW($edit, 0x100, [IntPtr]13, [IntPtr]::Zero); [void](& $gone)
Test-That 'a prompt gets what is written' (Wait-For { (& $value 'window.said') -eq 'Sill' } 3)
& $later "window.sure = confirm('Behind?')"
[void](& $asked)
Send-Command ($cmd.SelectTab + 1)
Test-That 'a question goes with its tab' ((& $gone) -and (Get-State Active) -eq 1)
Send-Command $cmd.SelectTab
Test-That 'and comes back with it' (& $asked)
& $key 13; [void](& $gone)

& $later "Notification.requestPermission().then((r) => window.may = r)"
Test-That 'a permission is asked by Sill' (& $asked)
Start-Sleep -Milliseconds 400; Save-Shot 'permission' (& $card)
& $key 13; [void](& $gone)
Test-That 'and given' (Wait-For { (& $value 'window.may') -eq 'granted' } 3) "($(& $value 'window.may'))"
& $later "window.note = new Notification('Title', { body: 'Body' })"
Test-That 'a notification is drawn by Sill' (Wait-For { (Get-State Notices) -eq 1 } 4)
$notice = [Native]::FindWindowExW([IntPtr]::Zero, [IntPtr]::Zero, 'SillNotice', [NullString]::Value)
Save-Shot 'notice' $notice
& $later 'window.note.close()'
Test-That 'and taken back by its page' (Wait-For { (Get-State Notices) -eq 0 } 4)
& $later 'window.note = new Notification("Title"); note.onclick = () => window.noted = 1'
[void](Wait-For { (Get-State Notices) -eq 1 } 4)
$notice = [Native]::FindWindowExW([IntPtr]::Zero, [IntPtr]::Zero, 'SillNotice', [NullString]::Value)
[void][Native]::PostMessageW($notice, 0x202, [IntPtr]::Zero, [IntPtr]((20 -shl 16) -bor 20))
Test-That 'and its page is told of a click' (Wait-For { (& $value 'window.noted') -eq 1 } 4)
& $later "navigator.geolocation.getCurrentPosition(() => {}, (e) => window.where = e.code)"
[void](& $asked); & $key 27; [void](& $gone)
Test-That 'what is not answered is refused' (Wait-For { (& $value 'window.where') -eq 1 } 3)
Send-Command $cmd.Settings; [void](Wait-For { (Get-State Status) -eq 5 } 3)
Send-Command $cmd.SelectTab; [void](Wait-For { (Get-State Status) -eq 2 } 3)

[void](Invoke-Protocol $askPort $ask 'Input.dispatchMouseEvent' @{ type = 'mouseMoved'; x = 50; y = 50 })
Test-That 'the address of a link is shown' (Wait-For { (Get-State Link) -eq 1 } 4)
Start-Sleep -Milliseconds 300
Save-Shot 'link' ([Native]::FindWindowExW([IntPtr]::Zero, [IntPtr]::Zero, 'SillTip', [NullString]::Value))
[void](Invoke-Protocol $askPort $ask 'Input.dispatchMouseEvent' @{ type = 'mouseMoved'; x = 50; y = 300 })
Test-That 'and goes' (Wait-For { (Get-State Link) -eq 0 } 4)

$tabs = Get-State Tabs
[void](Invoke-Page $askPort $ask 'void (onbeforeunload = (e) => e.preventDefault())' $true)
Send-Command $cmd.CloseTab
Test-That 'a page may ask not to be closed' ((& $asked) -and (Get-State Tabs) -eq $tabs)
Start-Sleep -Milliseconds 400; Save-Shot 'leave' (& $card)
& $key 27; [void](& $gone); Start-Sleep -Seconds 1
Test-That 'and the user stays' ((Get-State Tabs) -eq $tabs)
& $later "location.href = '/other'"
Test-That 'nor to be left' (& $asked)
& $key 13; [void](& $gone)
Test-That 'and the user leaves' (Wait-For { (& { try { Invoke-Page $askPort "$($asks.Url)/other" 'document.title' } catch { '' } }) -eq 'other' } 4)
Send-Command $cmd.Back; [void](Wait-For { try { (& $value 'document.title') -eq 'ask' } catch { $false } } 5); Start-Sleep -Milliseconds 500
[void](Invoke-Page $askPort $ask 'void (onbeforeunload = null)' $true)

$probe = New-Object Net.Sockets.TcpListener ([Net.IPAddress]::Loopback), 0; $probe.Start(); $closed = $probe.LocalEndpoint.Port; $probe.Stop()
& $later "location.href = 'http://localhost:$closed/'"
Test-That 'a page that fails has one of Sill' (Wait-For { (Get-State Status) -eq 6 } 15)
Start-Sleep -Milliseconds 500; Save-Shot 'problem'
Send-Command $cmd.Reload; Start-Sleep -Seconds 4
Test-That 'trying again keeps it' ((Get-State Status) -eq 6)
Send-Command $cmd.Back
Test-That 'and going back leaves it' (Wait-For { (Get-State Status) -eq 2 } 8)
[void](Wait-For { try { (& $value 'document.title') -eq 'ask' } catch { $false } } 5)
& $later "location.href = '/missing'"; Test-That 'so has one that answers with nothing' (Wait-For { (Get-State Status) -eq 6 } 8)
Save-Shot 'empty'
Send-Command $cmd.Back; [void](Wait-For { try { (& $value 'document.title') -eq 'ask' } catch { $false } } 5); Start-Sleep -Milliseconds 500

& $later "location.href = '/private'"
Test-That 'a site may ask who you are' (& $asked)
Start-Sleep -Milliseconds 400; Save-Shot 'sign-in' (& $card)
$first = [Native]::FindWindowExW((& $card), [IntPtr]::Zero, 'Edit', [NullString]::Value)
$second = [Native]::FindWindowExW((& $card), $first, 'Edit', [NullString]::Value)
[void][Native]::SendMessageW($first, 0xC, [IntPtr]::Zero, 'me')
[void][Native]::SendMessageW($second, 0xC, [IntPtr]::Zero, 'secret')
& $key 13; [void](& $gone)
Test-That 'and is told' (Wait-For { try { (Invoke-Page $askPort "$($asks.Url)/private" 'document.title') -eq 'private me:secret' } catch { $false } } 5)

Send-Command $cmd.Back; [void](Wait-For { try { (& $value 'document.title') -eq 'ask' } catch { $false } } 5); Start-Sleep -Milliseconds 500
& $later "location.href = '$($secure.Url)'"
Test-That 'a certificate that is not valid stops the page' (Wait-For { (Get-State Status) -eq 6 } 10)
Start-Sleep -Milliseconds 500; Save-Shot 'certificate'
Send-Command $cmd.IgnoreProblem
Test-That 'and the user may go on' (Wait-For { (Get-State Status) -eq 2 } 10)
Test-That 'to the page' (Wait-For { try { (Invoke-Page $askPort $secure.Url 'document.title') -eq 'secure' } catch { $false } } 5)
Send-Command $cmd.Back; [void](Wait-For { try { (& $value 'document.title') -eq 'ask' } catch { $false } } 5); Start-Sleep -Milliseconds 500
& $later "location.href = 'mailto:a@b.test'"
if (& $asked) {
  Start-Sleep -Milliseconds 400; Save-Shot 'outside' (& $card)
  & $key 27
  Test-That 'another program is only opened after asking' (& $gone)
} else { '  note  no program for mail on this PC' }
& $later 'print()'
$dialog = { [Native]::FindWindowExW([IntPtr]::Zero, [IntPtr]::Zero, '#32770', [NullString]::Value) }
Test-That 'pages are printed with the dialog of Windows' (Wait-For { (& $dialog) -ne [IntPtr]::Zero } 15)
[void][Native]::PostMessageW((& $dialog), 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
[void](Wait-For { (& $dialog) -eq [IntPtr]::Zero } 5)
Send-Command $cmd.CloseTab
[void](Wait-For { (Get-State Tabs) -lt $tabs } 5)

$pick = "$($asks.Url)/pick"
# The tab with a page in it: the other may be a page of Sill by now.
foreach ($i in 0..((Get-State Tabs) - 1)) {
  Send-Command ($cmd.SelectTab + $i)
  if (Wait-For { (Get-State Status) -eq 2 } 3) { break }
}
[void](Invoke-Page $askPort "$($asks.Url)/other" "void (location.href = '/pick')" $true)
$heard = { try { Invoke-Page $askPort $pick 'heard.join()' } catch { 'gone' } }
[void](Wait-For { (& $heard) -eq '' } 8); Start-Sleep -Milliseconds 500
$list = { $h = [IntPtr]::Zero; while (($h = [Native]::FindWindowExW([IntPtr]::Zero, $h, 'SillMenu', [NullString]::Value)) -ne [IntPtr]::Zero) { return $h } }
Send-PageButton $askPort $pick 50 15 'left'
Test-That 'a list of a page is drawn by Sill' (Wait-For { (Get-State Menu) -eq 1 } 4)
Start-Sleep -Milliseconds 400; Save-Shot 'list' (& $list)
[void](Invoke-Protocol $askPort $pick 'Input.dispatchKeyEvent' @{ type = 'rawKeyDown'; key = 'ArrowDown'; windowsVirtualKeyCode = 40 }); Start-Sleep -Milliseconds 200
[void](Invoke-Protocol $askPort $pick 'Input.dispatchKeyEvent' @{ type = 'rawKeyDown'; key = 'f'; windowsVirtualKeyCode = 70 }); Start-Sleep -Milliseconds 200
[void](Invoke-Protocol $askPort $pick 'Input.dispatchKeyEvent' @{ type = 'rawKeyDown'; key = 'Enter'; windowsVirtualKeyCode = 13 })
Test-That 'and chosen from with the keys' (Wait-For { (& $heard) -eq 'sinputFour,schangeFour' } 4) "($(& $heard))"
Send-PageButton $askPort $pick 190 45 'left'
Test-That 'a calendar is drawn by Sill' (Wait-For { (Get-State Values) -eq 1 } 4)
$values = { [Native]::FindWindowExW([IntPtr]::Zero, [IntPtr]::Zero, 'SillValuePicker', [NullString]::Value) }
Start-Sleep -Milliseconds 300; Save-Shot 'calendar' (& $values)
[void][Native]::PostMessageW((& $values), 0x100, [IntPtr]40, [IntPtr]::Zero)
[void][Native]::PostMessageW((& $values), 0x100, [IntPtr]13, [IntPtr]::Zero)
Test-That 'and gives its day' (Wait-For { (& $heard).EndsWith('dinput2026-12-08,dchange2026-12-08') } 4) "($(& $heard))"
Send-PageButton $askPort $pick 30 75 'left'
Test-That 'so is a colour' (Wait-For { (Get-State Values) -eq 1 } 4)
Start-Sleep -Milliseconds 300; Save-Shot 'colour' (& $values)
foreach ($c in '00ff00'.ToCharArray()) { [void][Native]::PostMessageW((& $values), 0x102, [IntPtr][int]$c, [IntPtr]::Zero) }
[void][Native]::PostMessageW((& $values), 0x100, [IntPtr]13, [IntPtr]::Zero)
Test-That 'which can be written' (Wait-For { (& $heard).EndsWith('cinput#00ff00,cchange#00ff00') } 4) "($(& $heard))"
[void](Invoke-Page $askPort $pick 'void (onbeforeunload = (e) => e.preventDefault())' $true)
[void][Native]::PostMessageW($hwnd, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
Test-That 'closing the window asks too' (& $asked)
Start-Sleep -Milliseconds 400; Save-Shot 'close' (& $card)
& $key 27; [void](& $gone)
[void](Invoke-Page $askPort $pick 'void (onbeforeunload = null)' $true)
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
Stop-WebServer $asks; Stop-SecureServer $secure
