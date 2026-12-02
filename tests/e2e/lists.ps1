# Choosing filter lists in the settings, through UI Automation as a screen reader would. No list is
# read: blocking is off on the command line. Run by run.ps1 -Only lists, with its helpers.

'choosing filter lists'
if (-not $process.HasExited) {
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
}
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$A = [System.Windows.Automation.AutomationElement]
function Get-Parts {
  return @($A::FromHandle($hwnd).FindAll([System.Windows.Automation.TreeScope]::Children, [System.Windows.Automation.Condition]::TrueCondition))
}
function Find-Part([string]$name) { return Get-Parts | Where-Object { $_.Current.Name -eq $name } | Select-Object -First 1 }
function Invoke-Part($part) { $part.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke() }
function Switch-Part($part) { $part.GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern).Toggle() }
$settings = "$data\settings.txt"
[IO.File]::WriteAllText($settings, "sill-settings 1`n", (New-Object Text.UTF8Encoding $false))
Set-Session @("1`t0`t`t")
Start-Sill @('--no-blocking')
Send-Command $cmd.Settings
[void](Wait-For { (Get-State Status) -eq 5 } 3)
Invoke-Part (Find-Part 'Blocking')
Test-That 'the lists are there, with those of the start on' (Wait-For { $null -ne (Find-Part 'Cookie notices') } 3)
$germany = 'EasyList Germany'
$shown = $null -ne (Find-Part $germany)
$written = { try { ([IO.File]::ReadAllText($settings)) -replace "`r", '' } catch { '' } }
Invoke-Part (Get-Parts | Where-Object { $_.Current.Name -eq 'Show' -and $_.Current.HelpText -eq 'Lists of other regions' } | Select-Object -First 1)
Test-That 'regional lists of other languages only when asked for' ((-not $shown -or (& $written) -match 'DEU') -and (Wait-For { $null -ne (Find-Part $germany) } 3))
Switch-Part (Find-Part 'Cookie notices')
Test-That 'a list turned on is written with the others' (Wait-For { (& $written) -match '(?m)^lists=easylist,easyprivacy,.*ubo-cookies' } 3) (& $written)
Switch-Part (Find-Part 'EasyPrivacy')
Test-That 'and one turned off is gone' (Wait-For { (& $written) -match '(?m)^lists=easylist,peter-lowe,' } 3) (& $written)
Test-That 'clean exit' (Stop-Sill)
Start-Sill @('--no-blocking')
Send-Command $cmd.Settings
[void](Wait-For { (Get-State Status) -eq 5 } 3)
Invoke-Part (Find-Part 'Blocking')
[void](Wait-For { $null -ne (Find-Part 'EasyPrivacy') } 3)
$toggle = { param($name) (Find-Part $name).GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern).Current.ToggleState }
Test-That 'the choice stays after a restart' ((& $toggle 'EasyPrivacy') -eq 'Off' -and (& $toggle 'Cookie notices') -eq 'On')
Test-That 'and the user''s own filters have a row' ($null -ne (Get-Parts | Where-Object { $_.Current.Name -eq 'Edit' -and $_.Current.HelpText -eq 'My filters' } | Select-Object -First 1))
