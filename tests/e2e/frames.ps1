# Lists in frames of other sites, which run apart from the page: drawn by Sill where they are, and
# chosen from. Run by run.ps1 -Only frames, with its helpers.

'lists in frames of other sites'
if (-not $process.HasExited) {
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
}
# The other site: the same page for every address, whatever host is asked for.
$inner = '<title>inner</title><body style="margin:0"><select id=s style="width:200px;height:30px;display:block">' +
  '<option>One<option>Two<option>Three</select><script>s.onchange = () => parent.postMessage(s.value, "*")</script>'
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
}).AddArgument($listener).AddArgument($inner)
[void]$shell.BeginInvoke()
$outer = '<title>outer</title><body style="margin:0"><select id=s style="width:200px;height:30px;display:block"><option>A<option>B</select><script>window.heard = []; onmessage = (e) => heard.push(e.data)</script>' +
  "<iframe src=`"http://other.test:$otherPort/`" style=`"position:absolute;left:100px;top:80px;width:300px;height:200px;border:0`"></iframe>"
$web = Start-WebServer @{ '/outer' = $outer }
$site = $web.Url
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=* --host-resolver-rules=`"MAP other.test 127.0.0.1`""
Set-Session @("1`t0`t$site/outer`touter")
Start-Sill @('--no-blocking')
[void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 2
$menu = { $h = [IntPtr]::Zero; while (($h = [Native]::FindWindowExW([IntPtr]::Zero, $h, 'SillMenu', [NullString]::Value)) -ne [IntPtr]::Zero) { return $h } }
$left = { $r = New-Object Native+Rect; [void][Native]::GetWindowRect((& $menu), [ref]$r); $r.L }
$top = { $r = New-Object Native+Rect; [void][Native]::GetWindowRect((& $menu), [ref]$r); $r.T }
Send-PageButton $port "$site/outer" 50 15 'left'
Test-That 'a list of the page is drawn by Sill' (Wait-For { (Get-State Menu) -eq 1 } 4)
$pageLeft = & $left; $pageTop = & $top
[void](Invoke-Protocol $port "$site/outer" 'Input.dispatchKeyEvent' @{ type = 'rawKeyDown'; key = 'Escape'; windowsVirtualKeyCode = 27 })
[void](Wait-For { (Get-State Menu) -eq 0 } 3); Start-Sleep -Milliseconds 400
Send-PageButton $port "$site/outer" 150 95 'left'
Test-That 'so is one in a frame of another site' (Wait-For { (Get-State Menu) -eq 1 } 4)
$dx = (& $left) - $pageLeft; $dy = (& $top) - $pageTop
Test-That 'where the frame has it' ([Math]::Abs($dx - 100) -le 3 -and [Math]::Abs($dy - 80) -le 3) "($dx, $dy)"
foreach ($key in @(@('ArrowDown', 40), @('ArrowDown', 40), @('Enter', 13))) {
  [void](Invoke-Protocol $port "$site/outer" 'Input.dispatchKeyEvent' @{ type = 'rawKeyDown'; key = $key[0]; windowsVirtualKeyCode = $key[1] })
  Start-Sleep -Milliseconds 200
}
$heard = { try { Invoke-Page $port "$site/outer" 'heard.join()' } catch { 'gone' } }
Test-That 'and chosen from, in the frame' (Wait-For { (& $heard) -eq 'Three' } 4) "($(& $heard))"
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
Stop-WebServer $web
$listener.Stop(); $shell.Dispose()
