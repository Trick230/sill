# The script of a site counts from its first page: after a reload that comes with the rules, and going
# between hosts of one site, which stay in one process. Run by run.ps1 -Only first, with its helpers.

'scripts of a first page'
if (-not $process.HasExited) {
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
}
$list = "[Adblock Plus 2.0]`n||ads.test^`n" + ((1..9 | ForEach-Object { "h$_.site.test##+js(set, sillFlag, true)" }) -join "`n") + "`nlocalhost##+js(set, sillFlag, true)"
$page = '<title>p</title><body><script>window.first = String(window.sillFlag); if (parent !== window) parent.postMessage(first, "*"); onmessage = (e) => window.heard = e.data</script>'
$listener = New-Object Net.Sockets.TcpListener ([Net.IPAddress]::Loopback), 0
$listener.Start()
$otherPort = $listener.LocalEndpoint.Port
$shell = [PowerShell]::Create()
[void]$shell.AddScript({
  param($listener, $body)
  while ($true) {
    try { $client = $listener.AcceptTcpClient() } catch { break }
    $client.ReceiveTimeout = 2000
    try {
      $stream = $client.GetStream()
      $buffer = New-Object byte[] 8192
      [void]$stream.Read($buffer, 0, 8192)
      $bytes = [Text.Encoding]::UTF8.GetBytes("HTTP/1.1 200 OK`r`nContent-Type: text/html`r`nConnection: close`r`nContent-Length: $($body.Length)`r`n`r`n$body")
      $stream.Write($bytes, 0, $bytes.Length)
    } catch { }
    $client.Close()
  }
}).AddArgument($listener).AddArgument($page)
[void]$shell.BeginInvoke()
$web = Start-WebServer @{ '/list' = $list; '/p' = $page }
$site = $web.Url
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=* --host-resolver-rules=`"MAP *.site.test 127.0.0.1`""
Set-Session @("1`t0`t$site/p`tp")
Start-Sill @("--filter-list=$site/list")
[void](Wait-For { (Get-State Status) -eq 2 })
Test-That 'rules are installed' (Wait-For { (Get-State Rules) -eq 1 } 15)
$first = { param($url) try { Invoke-Page $port $url 'window.first || ""' } catch { '' } }
[void](Invoke-Page $port "$site/p" 'window.first = ""; location.reload()'); Start-Sleep -Seconds 1
Test-That 'a reload once the rules are there' (Wait-For { (& $first "$site/p") -ne '' } 5) ''
Test-That 'has the script' ((& $first "$site/p") -eq 'true') (& $first "$site/p")
$from = "$site/p"; $had = 0; $seen = 0
foreach ($i in 1..9) {
  $to = "http://h$i.site.test:$otherPort/"
  [void](Invoke-Page $port $from "void setTimeout(() => location.href = '$to', 20)")
  [void](Wait-For { (& $first $to) -ne '' } 5)
  if ($i -gt 1) { $seen++; if ((& $first $to) -eq 'true') { $had++ } }
  $from = $to
}
Test-That "and so has the first page of each host of a site" ($had -eq $seen) "($had of $seen)"
# Off for the page is off in its frames, though they are of another host of the site.
$frame = "void (window.f = document.createElement('iframe'), f.src = 'http://h2.site.test:$otherPort/', document.body.append(f))"
foreach ($off in $false, $true) {
  if ($off) { Send-Command $cmd.ToggleBlocking; Start-Sleep -Seconds 3 }
  [void](Invoke-Page $port $from $frame); Start-Sleep -Seconds 2
  $value = Invoke-Page $port $from "window.heard || ''"
  Test-That "a frame of another host, blocking off: $off" ($value -eq $(if ($off) { 'undefined' } else { 'true' })) "($value)"
}
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
Stop-WebServer $web
$listener.Stop(); $shell.Dispose()
