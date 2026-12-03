# A newer Sill, from a server of this PC and signed with a key made here, for a copy installed in the
# places of the tests. Run by run.ps1 -Only updates.

'updates'
Test-That 'clean exit' (Stop-Sill)
$key = 'HKCU:\Software\SillTest'
$built = $Exe
$utf8 = New-Object Text.UTF8Encoding $false
$feed = "$work\feed"
New-Item -ItemType Directory -Force "$feed\9.0.0" | Out-Null
# The same program, with something after it.
[IO.File]::WriteAllBytes("$feed\9.0.0\sill.exe", [IO.File]::ReadAllBytes($built) + [byte[]](1, 2, 3, 4))
Copy-Item "$(Split-Path $built)\WebView2Loader.dll" "$feed\9.0.0"
$rsa = New-Object Security.Cryptography.RSACng 2048
$public = $rsa.ExportParameters($false)
$head = [byte[]]@(0x30,0x82,0x01,0x22,0x30,0x0D,0x06,0x09,0x2A,0x86,0x48,0x86,0xF7,0x0D,0x01,0x01,0x01,0x05,0x00,0x03,0x82,0x01,0x0F,0x00,0x30,0x82,0x01,0x0A,0x02,0x82,0x01,0x01,0x00)
[IO.File]::WriteAllBytes("$work\key.bin", $head + $public.Modulus + [byte[]]@(0x02,0x03,0x01,0x00,0x01))
function Publish([string]$version, [string]$hash) {
  $size = (Get-Item "$feed\9.0.0\sill.exe").Length
  $loader = Get-Item "$feed\9.0.0\WebView2Loader.dll"
  $bytes = $utf8.GetBytes("sill-update 1`n$version`nsill.exe`t$hash`t$size`nWebView2Loader.dll`t$(& $hashOf $loader.FullName)`t$($loader.Length)`n")
  [IO.File]::WriteAllBytes("$feed\update.txt", $bytes)
  [IO.File]::WriteAllBytes("$feed\update.sig", $rsa.SignData($bytes, [Security.Cryptography.HashAlgorithmName]::SHA256, [Security.Cryptography.RSASignaturePadding]::Pkcs1))
}
$probe = New-Object Net.Sockets.TcpListener ([Net.IPAddress]::Loopback), 0
$probe.Start(); $port = $probe.LocalEndpoint.Port; $probe.Stop()
$listener = New-Object Net.HttpListener
$listener.Prefixes.Add("http://localhost:$port/"); $listener.Start()
$shell = [PowerShell]::Create()
[void]$shell.AddScript({
  param($listener, $feed)
  while ($listener.IsListening) {
    try { $context = $listener.GetContext() } catch { break }
    $file = Join-Path $feed $context.Request.Url.AbsolutePath
    if (Test-Path $file -PathType Leaf) { $bytes = [IO.File]::ReadAllBytes($file); $context.Response.ContentLength64 = $bytes.Length; try { $context.Response.OutputStream.Write($bytes, 0, $bytes.Length) } catch { } } else { $context.Response.StatusCode = 404 }
    try { $context.Response.Close() } catch { }
  }
}).AddArgument($listener).AddArgument($feed)
[void]$shell.BeginInvoke()
$installed = "$data\Programs\sill.exe"
$hashOf = { param($path) (Get-FileHash $path -Algorithm SHA256).Hash.ToLower() }
$next = & $hashOf "$feed\9.0.0\sill.exe"; $now = & $hashOf $built
# Looks for one, and ends. Says which program is there afterwards.
$round = {
  Remove-Item "$data\update-checked.txt" -ErrorAction SilentlyContinue
  $script:Exe = $installed
  Start-Sill @('--no-blocking', "--update-url=http://localhost:$port/", "--update-key=$work\key.bin")
  Start-Sleep -Seconds 4
  $script:waiting = Test-Path "$data\Programs\update\sill.exe"
  [void](Stop-Sill)
  if ($waiting) { [void](Wait-For { (& $hashOf $installed) -ne $now } 15) }
  & $hashOf $installed
}
try {
  $p = Start-Process $built -ArgumentList @("--data-dir=$data", '--test-hooks', '--install') -PassThru; [void]$p.WaitForExit(15000)
  Test-That 'Sill is installed' ((& $hashOf $installed) -eq $now)
  Publish '9.0.0' ('0' * 64)
  Test-That 'a file that is not the one listed is refused' ((& $round) -eq $now -and -not $waiting)
  Publish '9.0.0' $next; Add-Content "$feed\update.txt" 'more'
  Test-That 'a list that was changed is refused' ((& $round) -eq $now -and -not $waiting)
  Publish '0.0.9' $next; Copy-Item "$feed\9.0.0" "$feed\0.0.9" -Recurse
  Test-That 'an older one is refused' ((& $round) -eq $now -and -not $waiting)
  Publish '9.0.0' $next
  Set-ItemProperty "$key\Software\Microsoft\Windows\CurrentVersion\Uninstall\Sill" DisplayVersion '0.0.1'
  Test-That 'a newer one takes its place when Sill ends' ((& $round) -eq $next -and $waiting)
  Test-That 'with its version in the list of programs' (Wait-For { (Get-ItemProperty "$key\Software\Microsoft\Windows\CurrentVersion\Uninstall\Sill").DisplayVersion -eq '0.1.0' } 5)
  # The feed says the same, and it is as new as the one before was: nothing is brought for it.
  Publish '0.1.0' $next
  Remove-Item "$data\update-checked.txt" -ErrorAction SilentlyContinue
  Start-Sill @('--no-blocking', "--update-url=http://localhost:$port/", "--update-key=$work\key.bin")
  Test-That 'the new one runs, and what brought it goes' (Wait-For { -not (Test-Path "$data\Programs\update") } 10)
  Test-That 'clean exit' (Stop-Sill)
} finally {
  $script:Exe = $built
  $listener.Stop(); $listener.Close(); $shell.Dispose()
  # Of the tests alone.
  Remove-Item $key -Recurse -Force -ErrorAction SilentlyContinue
}
