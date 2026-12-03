# The suggestions of the engine in sign-ins: none where Sill keeps passwords for the site, so that only
# Sill's are offered; the engine's as before on a site it keeps none for. Run by run.ps1 -Only suggest,
# with its helpers.

'suggestions in sign-ins'
if (-not $process.HasExited) {
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
}
$form = '<title>sign in</title><body style="margin:0"><form action=/in><input id=u name=u style="display:block;width:200px;height:30px">' +
  '<input id=p name=p type=password style="display:block;width:200px;height:30px"><button style="display:block;width:200px;height:30px">Go</button></form>'
# The other site: the same form for every address, whatever host is asked for.
$listener = New-Object Net.Sockets.TcpListener ([Net.IPAddress]::Loopback), 0
$listener.Start()
$otherPort = $listener.LocalEndpoint.Port
$shell = [PowerShell]::Create()
[void]$shell.AddScript({
  param($listener, $body)
  while ($true) {
    try { $client = $listener.AcceptTcpClient() } catch { break }
    $client.ReceiveTimeout = 2000  # the engine opens some ahead, and never asks on them
    try {
      $stream = $client.GetStream()
      $buffer = New-Object byte[] 8192
      [void]$stream.Read($buffer, 0, 8192)
      $bytes = [Text.Encoding]::UTF8.GetBytes($body)
      $head = [Text.Encoding]::ASCII.GetBytes("HTTP/1.1 200 OK`r`nContent-Type: text/html; charset=utf-8`r`nConnection: close`r`nContent-Length: $($bytes.Length)`r`n`r`n")
      $stream.Write($head, 0, $head.Length); $stream.Write($bytes, 0, $bytes.Length)
    } catch { }
    $client.Close()
  }
}).AddArgument($listener).AddArgument($form)
[void]$shell.BeginInvoke()
$step = '<title>sign in</title><body style="margin:0"><form><input id=u name=u autocomplete=username style="display:block;width:200px;height:30px"></form>'
$web = Start-WebServer @{ '/sign' = $form; '/in' = '<title>in</title>in'; '/step' = $step }
$site = $web.Url
$other = "http://other.test:$otherPort"
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=* --host-resolver-rules=`"MAP other.test 127.0.0.1`""
Set-Session @("1`t0`t$site/sign`tsign")
Start-Sill @('--no-blocking')
function Get-Window([string]$class) {
  $h = [IntPtr]::Zero
  while (($h = [Native]::FindWindowExW([IntPtr]::Zero, $h, $class, [NullString]::Value)) -ne [IntPtr]::Zero) {
    $owner = 0; [void][Native]::GetWindowThreadProcessId($h, [ref]$owner)
    if ($owner -eq $process.Id) { return $h }
  }
}
function Send-Sign([string]$url, [string]$user, [string]$password) {
  Send-PageButton $port $url 50 15 'left'; Start-Sleep -Milliseconds 300
  [void](Invoke-Protocol $port $url 'Input.insertText' @{ text = $user })
  Send-PageButton $port $url 50 45 'left'; Start-Sleep -Milliseconds 300
  [void](Invoke-Protocol $port $url 'Input.insertText' @{ text = $password })
  Send-PageButton $port $url 50 75 'left'
}
function Go([string]$from, [string]$to) {
  [void](Invoke-Page $port $from "void (location.href = '$to')" $true)
  [void](Wait-For { try { (Invoke-Page $port $to 'document.title') -eq 'sign in' } catch { $false } } 10)
  Start-Sleep -Seconds 1
}
[void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 2

# A password kept for this site, and a name the engine remembers for the field.
Send-Sign "$site/sign" 'me' 'secret 1'
[void](Wait-For { (Get-State Dialog) -eq 1 } 8); Start-Sleep -Milliseconds 800
[void][Native]::PostMessageW((Get-Window 'SillDialog'), 0x100, [IntPtr]13, [IntPtr]::Zero)
Test-That 'a password is kept for the first site' (Wait-For { Test-Path "$data\passwords.bin" } 4)
# On the other site, a name the engine remembers too, and no password kept.
Go "$site/in" "$other/"
Send-Sign "$other/" 'you' 'secret 2'
if (Wait-For { (Get-State Dialog) -eq 1 } 8) {
  Start-Sleep -Milliseconds 800
  [void][Native]::PostMessageW((Get-Window 'SillDialog'), 0x100, [IntPtr]27, [IntPtr]::Zero)
  [void](Wait-For { (Get-State Dialog) -eq 0 } 3)
}
Start-Sleep -Seconds 1

# The engine shows its suggestions only to a window with the focus of the keyboard, which one on a
# desktop of its own never has. That it keeps them, and that the field still asks for them, is seen.
$history = { $file = Get-ChildItem $data -Recurse -Filter 'Web Data' | Select-Object -First 1; Copy-Item $file.FullName "$work\web-data" -Force; [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes("$work\web-data")) }
Test-That 'the engine keeps names typed on both sites' ((& $history).Contains('uyou') -and (& $history).Contains('ume'))
Go "$other/" "$other/"
Send-PageButton $port "$other/" 50 15 'left'; Start-Sleep -Seconds 1
Test-That 'where Sill keeps no password, the field still asks the engine' ((Invoke-Page $port "$other/" 'u.autocomplete') -ne 'off') "($(Invoke-Page $port "$other/" 'u.autocomplete'))"
Test-That 'and Sill offers nothing' ((Get-State Menu) -eq 0)

Go "$other/" "$site/sign"; Start-Sleep -Seconds 1
Send-PageButton $port "$site/sign" 50 15 'left'
Test-That 'where it keeps one, Sill offers it' (Wait-For { (Get-State Menu) -eq 1 } 4)
Test-That 'and the field asks the engine for nothing' ((Invoke-Page $port "$site/sign" 'u.autocomplete') -eq 'off') "($(Invoke-Page $port "$site/sign" 'u.autocomplete'))"
Save-Shot 'sill-suggestions'
[void](Invoke-Protocol $port "$site/sign" 'Input.dispatchKeyEvent' @{ type = 'rawKeyDown'; key = 'Escape'; windowsVirtualKeyCode = 27 })
# The name on a page of its own, before that of the password.
Go "$site/sign" "$site/step"; Start-Sleep -Seconds 1
Send-PageButton $port "$site/step" 50 15 'left'
Test-That 'also where only the name is asked' (Wait-For { (Get-State Menu) -eq 1 } 4)
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
Stop-WebServer $web
$listener.Stop(); $shell.Dispose()
