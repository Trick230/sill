# What screen readers see, read through UI Automation as they read it. Run by run.ps1 -Only access,
# with its helpers.

'screen readers'
if (-not $process.HasExited) {
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
}
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$web = Start-WebServer @{ '/a' = '<title>first</title>a'; '/b' = '<title>second</title>b' }
$site = $web.Url
Set-Session @("1`t0`t$site/a`tfirst", "2`t0`t$site/b`tsecond")
Start-Sill
[void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 1
$A = [System.Windows.Automation.AutomationElement]
$type = [System.Windows.Automation.ControlType]
# A field of Windows as a screen reader reads it: name|value, through the native client.
$reader = Join-Path (Split-Path $Exe) 'uia_field.exe'
function Read-Field([IntPtr]$field) { return (& $reader ([int64]$field)) }
function Get-Parts {
  $root = $A::FromHandle($hwnd)
  return @($root.FindAll([System.Windows.Automation.TreeScope]::Children, [System.Windows.Automation.Condition]::TrueCondition))
}
function Find-Part([string]$name, $control) {
  return Get-Parts | Where-Object { $_.Current.Name -eq $name -and (-not $control -or $_.Current.ControlType -eq $control) } | Select-Object -First 1
}
function Invoke-Part($part) {
  $part.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
}

$parts = Get-Parts
$names = @($parts | ForEach-Object { $_.Current.Name })
Test-That 'the column is read: buttons, tabs, the new-tab row' (($names -contains 'Downloads') -and ($names -contains 'More') -and ($names -contains 'Settings') -and ($names -contains 'New tab') -and ($names -contains 'first') -and ($names -contains 'second')) ($names -join ', ')
$edit = [Native]::FindWindowExW($hwnd, [IntPtr]::Zero, 'Edit', [NullString]::Value)
[void][Native]::SendMessageW($edit, 0xC, [IntPtr]::Zero, 'typed here')
[void](Wait-For { ($script:read = Read-Field $edit) -eq 'Address|typed here' } 3)
Test-That 'and the field is named, with what is typed in it' ($script:read -eq 'Address|typed here') $script:read
[void][Native]::SendMessageW($edit, 0xC, [IntPtr]::Zero, '')
$first = Find-Part 'first' $type::TabItem
$second = Find-Part 'second' $type::TabItem
$selected = { param($part) $part.GetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern).Current.IsSelected }
Test-That 'tabs say which one is in front' ($first -and $second -and (& $selected $first) -and -not (& $selected $second))
$box = $first.Current.BoundingRectangle
Test-That 'and where they are' ($box.Width -gt 50 -and $box.Height -gt 10)
Test-That 'the page of the engine is there too' (@($parts | Where-Object { $_.Current.ClassName -like 'Chrome_WidgetWin*' -or $_.Current.FrameworkId -eq 'Chrome' }).Count -ge 1) (($parts | ForEach-Object { "$($_.Current.ClassName)/$($_.Current.FrameworkId)" }) -join ', ')
$second.GetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern).Select()
Test-That 'a tab is chosen by a screen reader' (Wait-For { (& $selected (Find-Part 'second' $type::TabItem)) } 3)
$tabs = Get-State Tabs
Invoke-Part (Find-Part 'New tab' $type::Button)
Test-That 'and a button is pressed' (Wait-For { (Get-State Tabs) -eq $tabs + 1 } 3)
Send-Command $cmd.CloseTab
[void](Wait-For { (Get-State Tabs) -eq $tabs } 3)

Send-Command $cmd.Settings
[void](Wait-For { (Get-State Status) -eq 5 } 3); Start-Sleep -Milliseconds 600
$heading = Get-Parts | Where-Object { $_.Current.ControlType -eq $type::Text -and "$($_.GetCurrentPropertyValue([System.Windows.Automation.AutomationProperty]::LookupById(30173)))".Contains("2") } | Select-Object -First 1
Test-That 'pages of Sill are read, with their heading' ($null -ne $heading)
$look = Find-Part 'Appearance' $type::TabItem
$look.GetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern).Select()
Test-That 'and their categories chosen' (Wait-For { (& $selected (Find-Part 'Appearance' $type::TabItem)) } 3)
$switch = Get-Parts | Where-Object { @($_.GetSupportedPatterns() | Where-Object { $_.Id -eq [System.Windows.Automation.TogglePattern]::Pattern.Id }).Count -gt 0 } | Select-Object -First 1
Test-That 'switches say whether they are on' ($null -ne $switch)
if ($switch) {
  $name = $switch.Current.Name
  $state = { $(Find-Part $name).GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern).Current.ToggleState }
  $before = & $state
  $switch.GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern).Toggle()
  Test-That 'and are turned' (Wait-For { (& $state) -ne $before } 3) "$name $before"
  (Find-Part $name).GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern).Toggle()
  [void](Wait-For { (& $state) -eq $before } 3)
}

'  menus, cards and dialogs'
function Get-Owned([string]$class) {
  $h = [IntPtr]::Zero
  while (($h = [Native]::FindWindowExW([IntPtr]::Zero, $h, $class, [NullString]::Value)) -ne [IntPtr]::Zero) {
    $owner = 0; [void][Native]::GetWindowThreadProcessId($h, [ref]$owner)
    if ($owner -eq $process.Id) { return $h }
  }
}
function Get-Inside([IntPtr]$window) {
  return @($A::FromHandle($window).FindAll([System.Windows.Automation.TreeScope]::Children, [System.Windows.Automation.Condition]::TrueCondition))
}
Invoke-Part (Find-Part 'Profiles and spaces' $type::Button)
[void](Wait-For { (Get-State Menu) -eq 1 } 3)
$menu = Get-Owned 'SillMenu'
$rows = Get-Inside $menu
Test-That 'a menu is read as one, with its rows' ($A::FromHandle($menu).Current.ControlType -eq $type::Menu -and @($rows | Where-Object { $_.Current.ControlType -eq $type::MenuItem -and $_.Current.Name -eq 'New space' }).Count -eq 1) (($rows | ForEach-Object { $_.Current.Name }) -join ', ')
Invoke-Part ($rows | Where-Object { $_.Current.Name -eq 'New space' } | Select-Object -First 1)
Test-That 'and a row is chosen' (Wait-For { (Get-State Dialog) -eq 1 } 3)
Start-Sleep -Milliseconds 500
$inside = Get-Inside (Get-Owned 'SillDialog')
$names = @($inside | ForEach-Object { "$($_.Current.ControlType.ProgrammaticName):$($_.Current.Name)" })
Test-That 'a dialog is read: title, named field, buttons' (($names -contains 'ControlType.Text:New space') -and (Wait-For { (Read-Field ([Native]::FindWindowExW((Get-Owned 'SillDialog'), [IntPtr]::Zero, 'Edit', [NullString]::Value))) -eq 'Name|' } 3) -and ($names -contains 'ControlType.Button:Cancel')) ($names -join ', ')
Invoke-Part ($inside | Where-Object { $_.Current.Name -eq 'Cancel' } | Select-Object -First 1)
Test-That 'and answered' (Wait-For { (Get-State Dialog) -eq 0 } 3)
$gone = $false
try { Invoke-Part ($rows | Where-Object { $_.Current.Name -eq 'New profile' } | Select-Object -First 1) } catch { $gone = $true }
Test-That 'and the rows of a closed menu are gone, not pressed' ($gone -and (Get-State Dialog) -eq 0)
Send-Command $cmd.ShowHistory
[void](Wait-For { (Get-State Popover) -eq 1 } 3); Start-Sleep -Milliseconds 300
$inside = Get-Inside (Get-Owned 'SillPopover')
$names = @($inside | ForEach-Object { $_.Current.Name })
Test-That 'a card is read, with what leads further' (($names -contains 'History') -and ($names -contains 'All history') -and ($names -contains 'first')) ($names -join ', ')
Invoke-Part ($inside | Where-Object { $_.Current.Name -eq 'All history' } | Select-Object -First 1)
Test-That 'and followed' (Wait-For { (Get-State Popover) -eq 0 -and (Find-Part 'History' $type::Text) } 3)
Send-Command ($cmd.SelectTab + 0)
[void](Wait-For { (Get-State Status) -eq 2 } 5)
Send-Command $cmd.Find
[void](Wait-For { $null -ne (Get-Owned 'SillFindBar') } 3); Start-Sleep -Milliseconds 300
$inside = Get-Inside (Get-Owned 'SillFindBar')
$names = @($inside | ForEach-Object { "$($_.Current.ControlType.ProgrammaticName):$($_.Current.Name)" })
Test-That 'the find bar is read: its field and buttons' (($names -contains 'ControlType.Text:Find on page') -and ($names -contains 'ControlType.Button:Next match') -and ($names -contains 'ControlType.Button:Close')) ($names -join ', ')
Invoke-Part ($inside | Where-Object { $_.Current.Name -eq 'Close' } | Select-Object -First 1)
Test-That 'and closed from there' (Wait-For { @(Get-Inside (Get-Owned 'SillFindBar')).Count -eq 0 } 3)
Stop-WebServer $web
