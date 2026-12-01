# Installing and removing, in places of the tests. Run by run.ps1 -Only install.

'installing'
Test-That 'clean exit' (Stop-Sill)
$key = 'HKCU:\Software\SillTest'
$run = { param($what) $p = Start-Process $Exe -ArgumentList @("--data-dir=$data", '--test-hooks', $what) -PassThru; [void]$p.WaitForExit(15000); $p.ExitCode }
try {
  Test-That 'Sill installs itself' ((& $run '--install') -eq 0)
  Test-That 'with what it needs' ((Test-Path "$data\Programs\sill.exe") -and (Test-Path "$data\Programs\WebView2Loader.dll"))
  Test-That 'in the start menu' (Test-Path "$data\Start\Sill.lnk")
  $entry = Get-ItemProperty "$key\Software\Microsoft\Windows\CurrentVersion\Uninstall\Sill"
  Test-That 'in the list of programs' ($entry.DisplayName -eq 'Sill' -and $entry.UninstallString -eq "`"$data\Programs\sill.exe`" --uninstall")
  $app = (Get-ItemProperty "$key\Software\RegisteredApplications").Sill
  $urls = Get-ItemProperty "HKCU:\$app\URLAssociations"
  $command = (Get-ItemProperty "$key\Software\Classes\$($urls.https)\shell\open\command").'(default)'
  Test-That 'and among the browsers' ($urls.http -eq $urls.https -and $command -eq "`"$data\Programs\sill.exe`" --url `"%1`"")
  Test-That 'again on top of itself' ((& $run '--install') -eq 0)
  $own = Start-Process "$data\Programs\sill.exe" -ArgumentList @("--data-dir=$data", '--test-hooks', '--uninstall') -PassThru
  [void]$own.WaitForExit(15000)
  Test-That 'and removes itself' ($own.ExitCode -eq 0)
  [void](Wait-For { -not (Test-Path "$data\Programs") } 15)
  Test-That 'with all that it put there' (-not (Test-Path "$data\Programs") -and -not (Test-Path "$data\Start\Sill.lnk") -and -not (Test-Path "$key\Software\Clients\StartMenuInternet\Sill") -and -not (Test-Path "$key\Software\Classes\SillURL") -and -not (Get-ItemProperty "$key\Software\RegisteredApplications").Sill)
} finally {
  # Of the tests alone.
  Remove-Item $key -Recurse -Force -ErrorAction SilentlyContinue
}
