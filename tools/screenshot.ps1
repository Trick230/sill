# Takes docs/assets/hero.png with made-up sites, served by this script.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
Add-Type -ReferencedAssemblies System.Drawing @'
using System;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
public static class Shot {
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out Rect r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out Rect r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref Point p);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  public struct Rect { public int L, T, R, B; }
  public struct Point { public int X, Y; }
  // Answers every request with the same page, whatever the host.
  public static int Serve(string page) {
    var listener = new TcpListener(IPAddress.Loopback, 0);
    listener.Start();
    var thread = new Thread(() => {
      while (true) {
        var client = listener.AcceptTcpClient();
        ThreadPool.QueueUserWorkItem(_ => {
          try {
            using (client) {
              var stream = client.GetStream();
              var reader = new StreamReader(stream);
              if (reader.ReadLine() == null) return;
              while (!string.IsNullOrEmpty(reader.ReadLine())) { }
              var body = Encoding.UTF8.GetBytes(page);
              var head = Encoding.ASCII.GetBytes("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\nContent-Length: " + body.Length + "\r\n\r\n");
              stream.Write(head, 0, head.Length);
              stream.Write(body, 0, body.Length);
            }
          } catch (IOException) { }
        });
      }
    });
    thread.IsBackground = true;
    thread.Start();
    return ((IPEndPoint)listener.LocalEndpoint).Port;
  }
}
'@
[void][Shot]::SetProcessDPIAware()
$page = @'
<!doctype html><meta name=color-scheme content="dark"><title>How seals sleep at sea</title>
<style>
body { margin: 0; background: #17181b; color: #d9dadd; font: 18px/1.7 Georgia, serif }
main { max-width: 640px; margin: 72px auto }
small { font: 13px Segoe UI, sans-serif; color: #8b8d94; letter-spacing: .08em }
h1 { font-size: 42px; line-height: 1.15; margin: 10px 0 26px; color: #f4f4f6 }
hr { border: 0; border-top: 1px solid #33353b; margin: 32px 0 }
</style>
<main><small>FIELD NOTES</small><h1>How seals sleep at sea</h1>
<p>A seal at rest lets almost everything go. It stops swimming, sinks a little and keeps only what it
needs to wake at once.</p>
<p>A good window does the same. What you are reading stays; what you are not waits quietly, and is
there when you turn back to it.</p><hr>
<p>The notes that follow were taken over one winter on the northern coast, mostly from the same bench.</p></main>
'@
$port = [Shot]::Serve($page)
$data = Join-Path $env:TEMP ('sill-shot-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory $data | Out-Null
$tabs = @(
  @('harbour.example', 'Harbour timetable'), @('field-notes.example', 'How seals sleep at sea'),
  @('mail.example', 'Inbox (3)'), @('atlas.example', 'Northern coast, sheet 14'), @('kitchen.example', 'Slow tomato soup'),
  @('library.example', 'Reading list'), @('weather.example', 'Weather for the week'), @('radio.example', 'Morning programme'),
  @('compiler.example', 'Link-time optimisation'), @('garden.example', 'When to prune'), @('quiet.example', 'A short history of silence'))
$lines = foreach ($t in $tabs) {
  $active = [int]($t[0] -eq 'field-notes.example')
  "$active`t0`thttp://$($t[0])/`t$($t[1])"
}
[IO.File]::WriteAllText("$data\session.txt", "sill-session 1`n" + (($lines | ForEach-Object { "$_`n" }) -join ''), (New-Object Text.UTF8Encoding $false))
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--host-resolver-rules=`"MAP * 127.0.0.1:$port`""
$process = Start-Process "$root\build\bin\sill.exe" -ArgumentList "--data-dir=$data", '--no-blocking' -PassThru
try {
  Start-Sleep -Seconds 6
  $process.Refresh(); $hwnd = $process.MainWindowHandle
  $w = New-Object Shot+Rect; [void][Shot]::GetWindowRect($hwnd, [ref]$w)
  $c = New-Object Shot+Rect; [void][Shot]::GetClientRect($hwnd, [ref]$c)
  $p = New-Object Shot+Point; [void][Shot]::ClientToScreen($hwnd, [ref]$p)
  $full = New-Object Drawing.Bitmap ($w.R - $w.L), ($w.B - $w.T)
  $g = [Drawing.Graphics]::FromImage($full); $dc = $g.GetHdc()
  [void][Shot]::PrintWindow($hwnd, $dc, 2); $g.ReleaseHdc($dc); $g.Dispose()
  $area = New-Object Drawing.Rectangle ($p.X - $w.L), ($p.Y - $w.T), $c.R, $c.B
  $out = "$root\docs\assets\hero.png"
  New-Item -ItemType Directory -Force (Split-Path $out) | Out-Null
  $full.Clone($area, $full.PixelFormat).Save($out)
  "$out $([int]((Get-Item $out).Length / 1KB)) KB"
} finally {
  [void]$process.CloseMainWindow()
  if (-not $process.WaitForExit(8000)) { Stop-Process -Id $process.Id -Force }
  Start-Sleep -Seconds 2
  Remove-Item -Recurse -Force $data -ErrorAction SilentlyContinue
}
