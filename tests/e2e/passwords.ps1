# Passwords. Run by run.ps1 -Only passwords, with its helpers.

'passwords'
Test-That 'clean exit' (Stop-Sill)
[void](Wait-For { (Get-Engine).Count -eq 0 })
$form = '<title>sign in</title><body style="margin:0"><form action=/in><input id=u name=u autocomplete=username style="display:block;width:200px;height:30px"><input id=p name=p type=password style="display:block;width:200px;height:30px"><button id=b style="display:block;width:200px;height:30px">In</button></form>'
$web = Start-WebServer @{ '/sign' = $form; '/in' = '<title>in</title>in'
  '/new' = '<title>new</title><body style="margin:0"><form><input id=u style="display:block;width:200px;height:30px"><input id=p type=password autocomplete=new-password style="display:block;width:200px;height:30px"><input id=q type=password autocomplete=new-password style="display:block;width:200px;height:30px"></form>' }
$site = $web.Url
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=*"
Set-Session @("1`t0`t$site/sign`tsign")
Start-Sill
function Get-Window([string]$class) {
  $h = [IntPtr]::Zero
  while (($h = [Native]::FindWindowExW([IntPtr]::Zero, $h, $class, [NullString]::Value)) -ne [IntPtr]::Zero) {
    $owner = 0; [void][Native]::GetWindowThreadProcessId($h, [ref]$owner)
    if ($owner -eq $process.Id) { return $h }
  }
}
function Send-Text([string]$url, [string]$text) {
  [void](Invoke-Protocol $port $url 'Input.insertText' @{ text = $text })
}
function Open-Page([string]$from, [string]$path, [string]$title) {
  [void](Invoke-Page $port "$site$from" "void (location.href = '$path')" $true)
  return Wait-For { try { (Invoke-Page $port "$site$path" 'document.title') -eq $title } catch { $false } } 10
}
function Send-Sign([string]$user, [string]$password) {
  Send-PageButton $port "$site/sign" 50 15 'left'; Start-Sleep -Milliseconds 300
  Send-Text "$site/sign" $user
  Send-PageButton $port "$site/sign" 50 45 'left'; Start-Sleep -Milliseconds 300
  Send-Text "$site/sign" $password
  Send-PageButton $port "$site/sign" 50 75 'left'
}
[void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 2
Send-Sign 'me' 'secret 1'
Test-That 'a password is offered to be kept' (Wait-For { (Get-State Dialog) -eq 1 } 8)
Start-Sleep -Milliseconds 800; Save-Shot 'keep-password' (Get-Window 'SillDialog')
[void][Native]::PostMessageW((Get-Window 'SillDialog'), 0x100, [IntPtr]13, [IntPtr]::Zero)
Test-That 'and kept' (Wait-For { Test-Path "$data\passwords.bin" } 4)
Test-That 'out of sight' (-not [Text.Encoding]::UTF8.GetString([IO.File]::ReadAllBytes("$data\passwords.bin")).Contains('secret') -and -not [Text.Encoding]::Unicode.GetString([IO.File]::ReadAllBytes("$data\passwords.bin")).Contains('secret'))
[void](Open-Page '/in' '/sign' 'sign in'); Start-Sleep -Seconds 1
Send-PageButton $port "$site/sign" 50 15 'left'
Test-That 'it is offered where it is asked for' (Wait-For { (Get-State Menu) -eq 1 } 4)
Test-That 'and the engine offers nothing of its own there' ((Invoke-Page $port "$site/sign" 'u.autocomplete') -eq 'off') "($(Invoke-Page $port "$site/sign" 'u.autocomplete'))"
Start-Sleep -Milliseconds 400; Save-Shot 'logins' (Get-Window 'SillMenu')
[void][Native]::PostMessageW((Get-Window 'SillMenu'), 0x100, [IntPtr]40, [IntPtr]::Zero)
[void][Native]::PostMessageW((Get-Window 'SillMenu'), 0x100, [IntPtr]13, [IntPtr]::Zero)
Test-That 'and written there' (Wait-For { (Invoke-Page $port "$site/sign" 'u.value + "/" + p.value') -eq 'me/secret 1' } 4) "($(Invoke-Page $port "$site/sign" 'u.value + "/" + p.value'))"
Send-PageButton $port "$site/sign" 50 75 'left'
Start-Sleep -Seconds 3
Test-That 'the same one is not asked about again' ((Get-State Dialog) -eq 0)
[void](Open-Page '/in' '/sign' 'sign in'); Start-Sleep -Seconds 1
Send-Sign 'me' 'secret 2'
Test-That 'another one for the same name is' (Wait-For { (Get-State Dialog) -eq 1 } 8)
Start-Sleep -Milliseconds 800; Save-Shot 'change-password' (Get-Window 'SillDialog')
[void][Native]::PostMessageW((Get-Window 'SillDialog'), 0x100, [IntPtr]27, [IntPtr]::Zero)
[void](Wait-For { (Get-State Dialog) -eq 0 } 3)
[void](Open-Page '/in' '/new' 'new'); Start-Sleep -Seconds 1
Send-PageButton $port "$site/new" 50 45 'left'
Test-That 'a strong one is offered for a new account' (Wait-For { (Get-State Menu) -eq 1 } 4)
Start-Sleep -Milliseconds 400; Save-Shot 'strong' (Get-Window 'SillMenu')
[void][Native]::PostMessageW((Get-Window 'SillMenu'), 0x100, [IntPtr]38, [IntPtr]::Zero)
[void][Native]::PostMessageW((Get-Window 'SillMenu'), 0x100, [IntPtr]13, [IntPtr]::Zero)
Test-That 'in both its fields' (Wait-For { Invoke-Page $port "$site/new" 'p.value.length >= 16 && p.value === q.value' } 4)
Send-Command $cmd.Settings; Start-Sleep -Milliseconds 600
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
Stop-WebServer $web
