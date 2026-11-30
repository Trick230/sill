# Gives the Sill in build\bin a package identity for the current user, or takes it away. Optional.
# Needs the Windows developer mode, as the package is not signed.
# Usage: tools\identity.ps1 -Register | -Unregister | -Status
param([switch]$Register, [switch]$Unregister, [switch]$Status)
$ErrorActionPreference = 'Stop'
$name = 'Trick230.Sill'
$root = Split-Path $PSScriptRoot
$bin = Join-Path $root 'build\bin'
$manifest = Join-Path $root 'packaging\identity\AppxManifest.xml'

if ($Register) {
  if (Get-Process sill -ErrorAction SilentlyContinue) { throw 'Close Sill first.' }
  # Windows looks for the package's logo beside the program, not beside the manifest.
  Copy-Item (Join-Path (Split-Path $manifest) 'Assets') $bin -Recurse -Force
  Add-AppxPackage -Register $manifest -ExternalLocation $bin
}
if ($Unregister) {
  if (Get-Process sill -ErrorAction SilentlyContinue) { throw 'Close Sill first.' }
  Get-AppxPackage -Name $name | Remove-AppxPackage
}
$package = Get-AppxPackage -Name $name
if ($package) { "registered: $($package.PackageFullName)" } else { 'not registered' }
