# Helpers for tests that need a web server and a page that reacts to the user.

# Serves a fixed set of pages on localhost until Stop-WebServer.
function Start-WebServer([hashtable]$pages) {
  $probe = New-Object Net.Sockets.TcpListener ([Net.IPAddress]::Loopback), 0
  $probe.Start(); $port = $probe.LocalEndpoint.Port; $probe.Stop()
  $listener = New-Object Net.HttpListener
  $listener.Prefixes.Add("http://localhost:$port/")
  $listener.Start()
  $shell = [PowerShell]::Create()
  [void]$shell.AddScript({
    param($listener, $pages)
    while ($listener.IsListening) {
      try { $context = $listener.GetContext() } catch { break }
      $body = $pages[$context.Request.Url.AbsolutePath]
      if ($null -eq $body) { $context.Response.StatusCode = 404; $body = '' }
      $body = $body.Replace('{METHOD}', $context.Request.HttpMethod).Replace('{GPC}', "$($context.Request.Headers['Sec-GPC'])").Replace('{QUERY}', $context.Request.Url.Query)
      $bytes = [Text.Encoding]::UTF8.GetBytes($body)
      $context.Response.ContentType = 'text/html; charset=utf-8'
      try { $context.Response.OutputStream.Write($bytes, 0, $bytes.Length); $context.Response.Close() } catch { }
    }
  }).AddArgument($listener).AddArgument($pages)
  [void]$shell.BeginInvoke()
  return @{ Url = "http://localhost:$port"; Listener = $listener; Shell = $shell }
}
function Stop-WebServer($server) {
  $server.Listener.Stop(); $server.Listener.Close()
  $server.Shell.Dispose()
}

# Runs a script in the page whose URL starts with $url. A gesture counts as a click by the user.
function Invoke-Page([int]$port, [string]$url, [string]$script, [bool]$gesture = $false) {
  $reply = Invoke-Protocol $port $url 'Runtime.evaluate' @{ expression = $script; userGesture = $gesture; returnByValue = $true }
  return $reply.result.result.value
}
# A button of the mouse, at a point of the page.
function Send-PageButton([int]$port, [string]$url, [int]$x, [int]$y, [string]$button) {
  foreach ($type in 'mousePressed', 'mouseReleased') {
    [void](Invoke-Protocol $port $url 'Input.dispatchMouseEvent' @{ type = $type; x = $x; y = $y; button = $button; clickCount = 1 })
  }
}
function Invoke-Protocol([int]$port, [string]$url, [string]$method, $params) {
  $targets = @(Invoke-RestMethod "http://127.0.0.1:$port/json/list" -TimeoutSec 5) | ForEach-Object { $_ }
  $target = $targets | Where-Object { $_.type -eq 'page' -and $_.url.StartsWith($url) } | Select-Object -First 1
  if (-not $target) { throw "no page at $url" }
  $socket = New-Object Net.WebSockets.ClientWebSocket
  $none = [Threading.CancellationToken]::None
  try {
    if (-not $socket.ConnectAsync([Uri]$target.webSocketDebuggerUrl, $none).Wait(5000)) { throw 'DevTools did not answer' }
    $request = @{ id = 1; method = $method; params = $params } | ConvertTo-Json -Depth 5 -Compress
    $bytes = New-Object ArraySegment[byte] (, [Text.Encoding]::UTF8.GetBytes($request))
    [void]$socket.SendAsync($bytes, 'Text', $true, $none).Wait(5000)
    $buffer = New-Object ArraySegment[byte] (, (New-Object byte[] 65536))
    $receive = $socket.ReceiveAsync($buffer, $none)
    if (-not $receive.Wait(5000)) { throw 'DevTools did not answer' }
    return [Text.Encoding]::UTF8.GetString($buffer.Array, 0, $receive.Result.Count) | ConvertFrom-Json
  } finally { $socket.Dispose() }
}
