# Runs a PowerShell script on a desktop of its own, so no window it opens reaches the screen.
# Usage: tests\e2e\hidden.ps1 SCRIPT [ARGUMENTS...]   Prints its output and returns its exit code.
# No [Parameter] attributes: they would claim -Out and other common names meant for the script.
$ErrorActionPreference = 'Stop'

Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class HiddenDesktop {
  [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
  struct Startup {
    public int Size; public string Reserved; public string Desktop; public string Title;
    public int X, Y, W, H, CharsX, CharsY, Fill, Flags; public short Show, Reserved2;
    public IntPtr Reserved3, In, Out, Err;
  }
  [StructLayout(LayoutKind.Sequential)] struct Info { public IntPtr Process, Thread; public int Pid, Tid; }
  [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
  static extern IntPtr CreateDesktopW(string name, IntPtr device, IntPtr mode, int flags, uint access, IntPtr sa);
  [DllImport("user32.dll")] static extern bool CloseDesktop(IntPtr desktop);
  [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
  static extern bool CreateProcessW(string app, System.Text.StringBuilder line, IntPtr pa, IntPtr ta, bool inherit,
                                    int flags, IntPtr env, string dir, ref Startup startup, out Info info);
  [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(IntPtr handle, uint ms);
  [DllImport("kernel32.dll")] static extern bool GetExitCodeProcess(IntPtr handle, out uint code);
  [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);
  public static uint Run(string line, string name) {
    IntPtr desktop = CreateDesktopW(name, IntPtr.Zero, IntPtr.Zero, 0, 0x10000000, IntPtr.Zero);
    if (desktop == IntPtr.Zero) throw new System.ComponentModel.Win32Exception();
    try {
      var startup = new Startup { Desktop = "winsta0\\" + name };
      startup.Size = Marshal.SizeOf(startup);
      Info info;
      const int noWindow = 0x08000000;
      if (!CreateProcessW(null, new System.Text.StringBuilder(line), IntPtr.Zero, IntPtr.Zero, false, noWindow,
                          IntPtr.Zero, null, ref startup, out info))
        throw new System.ComponentModel.Win32Exception();
      WaitForSingleObject(info.Process, 0xFFFFFFFF);
      uint code;
      GetExitCodeProcess(info.Process, out code);
      CloseHandle(info.Thread); CloseHandle(info.Process);
      return code;
    } finally { CloseDesktop(desktop); }
  }
}
'@
$path = (Resolve-Path $args[0]).Path
$log = Join-Path $env:TEMP ("sill-hidden-" + [guid]::NewGuid().ToString('N') + '.txt')
$arguments = ($args | Select-Object -Skip 1 | ForEach-Object { if ($_ -match '\s') { "'$_'" } else { $_ } }) -join ' '
$command = "try { & '$path' $arguments *> '$log'; exit `$LASTEXITCODE } catch { (`$_ | Out-String) + `$_.ScriptStackTrace >> '$log'; exit 1 }"
$encoded = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($command))
$code = [HiddenDesktop]::Run("powershell.exe -NoProfile -ExecutionPolicy Bypass -EncodedCommand $encoded",
                             "SillTest" + [guid]::NewGuid().ToString('N').Substring(0, 8))
if (Test-Path $log) { Get-Content $log; Remove-Item $log }
exit $code
