# The tabs in a bar over the page, glass without the effects of Windows, and the settings of both.
# Run by run.ps1 -Only layout, with its helpers.

'tabs on top'
if (-not $process.HasExited) {
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
}
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public static class Shown {
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool RedrawWindow(IntPtr h, IntPtr r, IntPtr g, uint flags);
}
'@
$web = Start-WebServer @{ '/a' = '<title>first page</title><body style="background:#246">a'; '/b' = '<title>second page</title>b'; '/c' = '<title>third page</title>c' }
$site = $web.Url
$utf8 = New-Object Text.UTF8Encoding $false
[IO.File]::WriteAllText("$data\settings.txt", "sill-settings 1`ntabs_top=1`n", $utf8)
[IO.File]::WriteAllText("$data\bookmarks.txt", "1`t$site/a`tOutlook`n2`t$site/b`tGmail`n3`t$site/c`tSome code`tCode`n4`t$site/c?x`tA game`tJogos`n", $utf8)
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=*"
Set-Session @("1`t0`t$site/a`tfirst page", "0`t0`t$site/b`tsecond page", "0`t0`t$site/c`tthird page")
Start-Sill
[void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 2
$A = [System.Windows.Automation.AutomationElement]
$type = [System.Windows.Automation.ControlType]
$select = [System.Windows.Automation.SelectionItemPattern]::Pattern
function Get-Parts { @($A::FromHandle($hwnd).FindAll([System.Windows.Automation.TreeScope]::Children, [System.Windows.Automation.Condition]::TrueCondition)) }
function Find-Part([string]$name, $control) { Get-Parts | Where-Object { $_.Current.Name -eq $name -and $_.Current.ControlType -eq $control } | Select-Object -First 1 }
function Get-Box([string]$name, $control) { (Find-Part $name $control).Current.BoundingRectangle }
# A button of the mouse at a point of the screen.
function Send-At([int]$message, [double]$x, [double]$y, [int]$buttons = 0) {
  $o = $A::FromHandle($hwnd).Current.BoundingRectangle
  $r = New-Object Native+Rect; [void][Native]::GetClientRect($hwnd, [ref]$r)
  $side = ($o.Width - $r.R) / 2
  $at = [IntPtr](([int]($y - $o.Y) -shl 16) -bor [int]($x - $o.X - $side))
  [void][Native]::SendMessageW($hwnd, $message, [IntPtr]$buttons, $at)
}
Save-Shot 'top'
$first = Get-Box 'first page' $type::TabItem; $second = Get-Box 'second page' $type::TabItem; $third = Get-Box 'third page' $type::TabItem
Test-That 'tabs are side by side' ($first.Y -eq $second.Y -and $first.Right -lt $second.X -and $second.Right -lt $third.X) "$first $second"
$address = Get-Parts | Where-Object { $_.Current.Name -like 'Address localhost*' } | Select-Object -First 1
$window = $A::FromHandle($hwnd).Current.BoundingRectangle
Test-That 'the address is in the middle, over them' ([math]::Abs($address.Current.BoundingRectangle.X + $address.Current.BoundingRectangle.Width / 2 - $window.X - $window.Width / 2) -lt 4 -and $address.Current.BoundingRectangle.Bottom -le $first.Y)
$mark = Get-Box 'Outlook' $type::Button; $folder = Get-Box 'Code' $type::Button
Test-That 'bookmarks and folders are under them' ($mark.Y -ge $first.Bottom -and $folder.Y -eq $mark.Y -and $folder.X -gt $mark.Right) "$mark $folder"
$inner = [int](Invoke-Page $port "$site/a" 'innerWidth'); $screen = [int](Invoke-Page $port "$site/a" 'Math.round(innerWidth * devicePixelRatio)')
Test-That 'the page is as wide as the window' ([math]::Abs($screen - $window.Width) -lt 24) "$screen $($window.Width)"
$invoke = [System.Windows.Automation.InvokePattern]::Pattern
(Find-Part 'Site settings' $type::Button).GetCurrentPattern($invoke).Invoke()
$card = [IntPtr]::Zero
Test-That 'the site has its card' (Wait-For { $script:card = [Native]::FindWindowExW([IntPtr]::Zero, [IntPtr]::Zero, 'SillPopover', [NullString]::Value); $card -ne [IntPtr]::Zero -and [Shown]::IsWindowVisible($card) } 5)
Start-Sleep -Milliseconds 300; Save-Shot 'site-card' $card
[void][Native]::SendMessageW($card, 0x100, [IntPtr]0x1B, [IntPtr]::Zero)  # Escape
Test-That 'which Escape closes' (Wait-For { -not [Shown]::IsWindowVisible($card) } 5)
Test-That 'the bar keeps only some buttons' ((Find-Part 'Downloads' $type::Button) -and (Find-Part 'Settings' $type::Button) -and -not (Find-Part 'History' $type::Button) -and -not (Find-Part 'Bookmarks' $type::Button))
(Find-Part 'More' $type::Button).GetCurrentPattern($invoke).Invoke()
$more = [IntPtr]::Zero
Test-That 'and the rest in a menu' (Wait-For { $script:more = [Native]::FindWindowExW([IntPtr]::Zero, [IntPtr]::Zero, 'SillMenu', [NullString]::Value); $more -ne [IntPtr]::Zero -and [Shown]::IsWindowVisible($more) } 5)
Start-Sleep -Milliseconds 300; Save-Shot 'more-menu' $more
[void][Native]::SendMessageW($more, 0x100, [IntPtr]0x1B, [IntPtr]::Zero)  # Escape
[void](Wait-For { -not [Shown]::IsWindowVisible($more) } 3)

(Find-Part 'third page' $type::TabItem).GetCurrentPattern($select).Select()
Test-That 'a tab is chosen' (Wait-For { (Find-Part 'third page' $type::TabItem).GetCurrentPattern($select).Current.IsSelected } 5)
$y = $first.Y + $first.Height / 2
Send-At 0x201 ($first.X + 30) $y 1; Send-At 0x202 ($first.X + 30) $y
Test-That 'and by a click' (Wait-For { (Find-Part 'first page' $type::TabItem).GetCurrentPattern($select).Current.IsSelected } 5)
Start-Sleep -Milliseconds 600
Send-At 0x201 ($first.X + 30) $y 1
foreach ($x in 60, 160, 260, 330) { Send-At 0x200 ($first.X + $x) $y 1; Start-Sleep -Milliseconds 30 }
Save-Shot 'top-drag'
Send-At 0x202 ($first.X + 330) $y
Start-Sleep -Milliseconds 800
Test-That 'a tab is dragged along the bar' ((Get-Box 'first page' $type::TabItem).X -gt (Get-Box 'second page' $type::TabItem).X)
Send-At 0x201 ($folder.X + 12) ($folder.Y + 8) 1; Send-At 0x202 ($folder.X + 12) ($folder.Y + 8)
Test-That 'a folder shows its card' (Wait-For { (Get-State Popover) -eq 1 } 3)
$card = [Native]::FindWindowExW([IntPtr]::Zero, [IntPtr]::Zero, 'SillPopover', [NullString]::Value)
$r = New-Object Native+Rect; [void][Native]::GetWindowRect($card, [ref]$r)
Test-That 'which hangs from the bar' ($r.T -ge $address.Current.BoundingRectangle.Bottom -and $r.B -le $window.Bottom) "$($r.T) $($r.B)"
Send-Command $cmd.ShowHistory
[void](Wait-For { (Get-State Popover) -eq 1 } 3)
Send-Command ($cmd.SelectTab + 1); [void](Wait-For { (Get-State Popover) -eq 0 } 3)

Send-Command $cmd.FocusField; Start-Sleep -Milliseconds 300
$edit = [Native]::FindWindowExW($hwnd, [IntPtr]::Zero, 'Edit', [NullString]::Value)
[void][Native]::SendMessageW($edit, 0xC, [IntPtr]::Zero, 'gma')
$list = { $h = [Native]::FindWindowExW([IntPtr]::Zero, [IntPtr]::Zero, 'SillSuggestions', [NullString]::Value); $h -ne [IntPtr]::Zero -and [Shown]::IsWindowVisible($h) }
Test-That 'suggestions stand over the page' (Wait-For { & $list } 3)
Start-Sleep -Milliseconds 300
Save-Shot 'top-field'; Save-Shot 'top-suggestions' ([Native]::FindWindowExW([IntPtr]::Zero, [IntPtr]::Zero, 'SillSuggestions', [NullString]::Value))
[void][Native]::SendMessageW($edit, 0x100, [IntPtr]27, [IntPtr]::Zero)
Test-That 'and go with the field' (Wait-For { -not (& $list) } 3)

Send-Command $cmd.Settings; [void](Wait-For { (Get-State Status) -eq 5 } 3); Start-Sleep -Milliseconds 700
$order = @(Get-Parts | Where-Object { $_.Current.ControlType -eq $type::TabItem -and $_.Current.Name -match " page$|^Settings$" } | Sort-Object { $_.Current.BoundingRectangle.X } | ForEach-Object { $_.Current.Name })
Test-That "the settings are after all the tabs" ($order[-1] -eq "Settings") ($order -join ", ")
foreach ($name in 'Appearance', 'Tabs', 'Profiles and spaces', 'Memory') {
  (Find-Part $name $type::TabItem).GetCurrentPattern($select).Select(); Start-Sleep -Milliseconds 700
  Save-Shot "settings-$($name.Split(' ')[0].ToLower())"
  $texts = @(Get-Parts | ForEach-Object { $_.Current.Name })
  if ($name -eq 'Tabs') { Test-That 'no setting for crosses' ($texts -notcontains 'A cross on every tab') }
  if ($name -eq 'Memory') { Test-That 'pages are discarded, tabs are not closed' ($texts -contains 'Discard a hidden page after' -and -not ($texts -match '^Close .*page')) }
  if ($name -eq 'Profiles and spaces') { Test-That 'what is of a profile is under its name' ($texts -contains 'New space' -and $texts -contains 'New profile') ($texts[-12..-1] -join ', ') }
}
(Find-Part 'Appearance' $type::TabItem).GetCurrentPattern($select).Select(); Start-Sleep -Milliseconds 500
(Find-Part 'In a column' $type::TabItem).GetCurrentPattern($select).Select()
Test-That 'and back to a column' (Wait-For { $one = Get-Box 'first page' $type::TabItem; $one.Width -gt 50 -and $one.X -eq (Get-Box 'second page' $type::TabItem).X } 5)
Start-Sleep -Milliseconds 700; Save-Shot 'column'

'menu of a page'
(Find-Part 'first page' $type::TabItem).GetCurrentPattern($select).Select()
[void](Wait-For { (Get-State Status) -eq 2 } 5); Start-Sleep -Seconds 1
$rows = {
  Send-PageButton $port "$site/a" 200 200 'right'
  [void](Wait-For { (Get-State Menu) -eq 1 } 5); Start-Sleep -Milliseconds 300
  $menu = [IntPtr]::Zero
  while (($menu = [Native]::FindWindowExW([IntPtr]::Zero, $menu, 'SillMenu', [NullString]::Value)) -ne [IntPtr]::Zero) { if ([Shown]::IsWindowVisible($menu)) { break } }
  $found = @($A::FromHandle($menu).FindAll([System.Windows.Automation.TreeScope]::Children, [System.Windows.Automation.Condition]::TrueCondition) | ForEach-Object { "$($_.Current.Name)=$($_.Current.IsEnabled)" })
  [void][Native]::PostMessageW($menu, 0x100, [IntPtr]27, [IntPtr]::Zero); [void](Wait-For { (Get-State Menu) -eq 0 } 3)
  return $found
}
$seen = @(& $rows)
Test-That 'no way forward or back in a page without them' ($seen -contains 'Back=False' -and $seen -contains 'Forward=False') ($seen -join ', ')
[void](Invoke-Page $port "$site/a" "void setTimeout(() => location.href = '/b', 50)" $true); Start-Sleep -Seconds 1
Send-Command $cmd.Back; Start-Sleep -Seconds 1
$seen = @(& $rows)
Test-That 'and a way forward after going back' ($seen -contains 'Back=False' -and $seen -contains 'Forward=True') ($seen -join ', ')

'motion'
# As often as the screen: far more than the 64 times a second that timers have, when it can do more.
$rate = (Get-CimInstance Win32_VideoController | Measure-Object CurrentRefreshRate -Maximum).Maximum
$process.Refresh(); $cpu = $process.TotalProcessorTime.TotalMilliseconds
$from = Get-State Frames; $watch = [Diagnostics.Stopwatch]::StartNew()
while ($watch.ElapsedMilliseconds -lt 2000) { foreach ($i in 1, 0) { Send-Command ($cmd.SelectTab + $i); Start-Sleep -Milliseconds 150 } }
$fps = [math]::Round(((Get-State Frames) - $from) * 1000 / $watch.ElapsedMilliseconds)
$process.Refresh(); $cpu = [math]::Round(($process.TotalProcessorTime.TotalMilliseconds - $cpu) * 100 / $watch.ElapsedMilliseconds)
Test-That 'things move as often as the screen is drawn' ($fps -gt [math]::Min(90, $rate * 0.7)) "$fps a second of $rate, $cpu% of a core"
Start-Sleep -Seconds 2
$from = Get-State Frames; Start-Sleep -Seconds 1
Test-That 'and not at all when nothing does' ((Get-State Frames) -eq $from)

'glass'
# The column over the wallpaper: not one colour alone, unless Windows draws the acrylic.
$effects = (Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize').EnableTransparency
$path = Join-Path $work 'glass'; $kept = $Shots; $Shots = $path; Save-Shot 'glass'; $Shots = $kept
$bitmap = New-Object Drawing.Bitmap "$path\glass.png"
$colours = @{}
for ($i = 320; $i -lt $bitmap.Height - 120; $i += 12) { $c = $bitmap.GetPixel(120, $i); $colours["$($c.R),$($c.G),$($c.B)"] = 1 }
$bitmap.Dispose()
Test-That 'the wallpaper shows through the column' ($effects -ne 0 -or $colours.Count -ge 4) "effects $effects, $($colours.Count) colours"
# What drawing the whole column costs, with the glass and without.
function Measure-Paint([int]$glass) {
  [void](Stop-Sill); [void](Wait-For { (Get-Engine).Count -eq 0 })
  [IO.File]::WriteAllText("$data\settings.txt", "sill-settings 1`nglass=$glass`n", $utf8)
  Set-Session @("1`t0`t`t")
  Start-Sill; Start-Sleep -Seconds 2
  $watch = [Diagnostics.Stopwatch]::StartNew()
  foreach ($i in 1..60) { [void][Shown]::RedrawWindow($hwnd, [IntPtr]::Zero, [IntPtr]::Zero, 0x101) }
  return [math]::Round($watch.ElapsedMilliseconds / 60, 2)
}
$costs = foreach ($round in 1..2) { foreach ($glass in 0, 1) { "glass ${glass}: $(Measure-Paint $glass) ms" } }
"  note  a whole blank window, $($costs -join ', ')"
$titles = 1..30 | ForEach-Object { "$(if ($_ -eq 1) { 1 } else { 0 })`t0`t$site/a?$_`tpage $_" }
[void](Stop-Sill); [void](Wait-For { (Get-Engine).Count -eq 0 })
[IO.File]::WriteAllText("$data\settings.txt", "sill-settings 1`ntabs_top=1`n", $utf8)
Set-Session $titles; Start-Sill; Start-Sleep -Seconds 2
Save-Shot 'top-many'
$boxes = @(Get-Parts | Where-Object { $_.Current.ControlType -eq $type::TabItem } | ForEach-Object { $_.Current.BoundingRectangle.Width } | Where-Object { $_ -gt 0 })
Test-That 'many tabs get narrower, and scroll' ($boxes.Count -ge 20 -and ($boxes | Measure-Object -Maximum).Maximum -lt 60) "$($boxes.Count) in sight, $(($boxes | Measure-Object -Maximum).Maximum) wide"
# The tab in front stands out in both themes: for the eye, in the shots.
foreach ($theme in 'light', 'dark') {
  [void](Stop-Sill); [void](Wait-For { (Get-Engine).Count -eq 0 })
  [IO.File]::WriteAllText("$data\settings.txt", "sill-settings 1`ntabs_top=1`ntheme=$theme`n", $utf8)
  Set-Session @("0`t0`t$site/a`tfirst page", "1`t0`t$site/b`tsecond page", "0`t0`t$site/c`tthird page", "0`t0`t$site/c?x`tfourth page")
  Start-Sill; Start-Sleep -Seconds 2
  Save-Shot "top-$theme"
}
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
Stop-WebServer $web
