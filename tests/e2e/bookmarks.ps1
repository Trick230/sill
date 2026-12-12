# Folders of bookmarks: edited in a dialog, shown as tiles with a card. Run by run.ps1 -Only bookmarks,
# with its helpers.

'folders of bookmarks'
if (-not $process.HasExited) {
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
}
$web = Start-WebServer @{ '/a' = '<title>a</title>a'; '/b' = '<title>b</title>b' }
$site = $web.Url
[IO.File]::WriteAllText("$data\bookmarks.txt", "1`t$site/a`ta`tNews`n2`t$site/b`tb`tNews`n")
Set-Session @("1`t0`t$site/a`ta")
Start-Sill
[void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 1
# Sill may be writing it at that moment: then it is read again on the next try.
$marks = { try { [IO.File]::ReadAllText("$data\bookmarks.txt") } catch { '' } }
function Get-Window([string]$class) {
  $h = [IntPtr]::Zero
  while (($h = [Native]::FindWindowExW([IntPtr]::Zero, $h, $class, [NullString]::Value)) -ne [IntPtr]::Zero) {
    $owner = 0; [void][Native]::GetWindowThreadProcessId($h, [ref]$owner)
    if ($owner -eq $process.Id) { return $h }
  }
}
# A row of the menu of the first tile, counted down from the top or up from the bottom.
function Select-TileRow([int]$down, [int]$up) {
  Send-Mouse 0x204 29 105 2; Send-Mouse 0x205 29 105
  [void](Wait-For { (Get-State Menu) -eq 1 } 3); Start-Sleep -Milliseconds 300
  foreach ($i in 1..$down) { if ($down) { [void][Native]::PostMessageW((Get-Window 'SillMenu'), 0x100, [IntPtr]40, [IntPtr]::Zero) } }
  foreach ($i in 1..$up) { if ($up) { [void][Native]::PostMessageW((Get-Window 'SillMenu'), 0x100, [IntPtr]38, [IntPtr]::Zero) } }
  [void][Native]::PostMessageW((Get-Window 'SillMenu'), 0x100, [IntPtr]13, [IntPtr]::Zero)
  [void](Wait-For { (Get-State Menu) -eq 0 } 3)
}
# Fills the fields of the dialog in front, in their order, and says yes.
function Submit-Fields([string[]]$texts) {
  [void](Wait-For { (Get-State Dialog) -eq 1 } 3); Start-Sleep -Milliseconds 700
  $dialog = Get-Window 'SillDialog'
  $edit = [IntPtr]::Zero
  foreach ($text in $texts) {
    $edit = [Native]::FindWindowExW($dialog, $edit, 'Edit', [NullString]::Value)
    [void][Native]::SendMessageW($edit, 0xC, [IntPtr]::Zero, $text)
  }
  Save-Shot 'bookmark-dialog' $dialog
  [void][Native]::PostMessageW($dialog, 0x100, [IntPtr]13, [IntPtr]::Zero)
  [void](Wait-For { (Get-State Dialog) -eq 0 } 3)
}

Start-Sleep -Milliseconds 400; Save-Shot 'folder-tile'
Send-Mouse 0x201 29 105 1; Send-Mouse 0x202 29 105
Test-That 'a folder is a tile that shows its card' (Wait-For { (Get-State Popover) -eq 1 } 3)
Start-Sleep -Milliseconds 400; Save-Shot 'card-folder' (Get-Window 'SillPopover')
# The tile is 29,105 at its middle: the card starts below that, and not further right.
$dpi = [Native]::GetDpiForWindow($hwnd) * 1.08
$tile = New-Object Native+Point; $tile.X = [int](29 * $dpi / 96); $tile.Y = [int](105 * $dpi / 96)
[void][Native]::ClientToScreen($hwnd, [ref]$tile)
$card = New-Object Native+Rect; [void][Native]::GetWindowRect((Get-Window 'SillPopover'), [ref]$card)
Test-That 'right under the folder' ($card.T -gt $tile.Y -and $card.T -lt $tile.Y + 40 * $dpi / 96 -and $card.L -le $tile.X -and $card.R -gt $tile.X) "card $($card.L),$($card.T) tile $($tile.X),$($tile.Y)"
# Messages to the card: its rows are 32 high under a title of 36.
function Send-Card([int]$message, [int]$y, [int]$keys = 0) {
  $at = ([int]($y * $dpi / 96) -shl 16) -bor [int](60 * $dpi / 96)
  [void][Native]::PostMessageW((Get-Window 'SillPopover'), $message, [IntPtr]$keys, [IntPtr]$at)
}
Test-That 'with only its bookmarks' ([Math]::Abs(($card.B - $card.T) - 106 * $dpi / 96) -le 4) "height $($card.B - $card.T)"
Send-Card 0x201 52 1; Send-Card 0x200 60 1; Send-Card 0x200 74 1
Start-Sleep -Milliseconds 250; Save-Shot 'card-drag' (Get-Window 'SillPopover')
Send-Card 0x200 84 1; Send-Card 0x202 84
Test-That 'dragging in the card changes the order' (Wait-For { (& $marks) -eq "2`t$site/b`tb`tNews`n1`t$site/a`ta`tNews`n" } 3) (& $marks)
Test-That 'and the card stays' ((Get-State Popover) -eq 1)
Send-Card 0x201 84 1; Send-Card 0x200 52 1; Send-Card 0x202 52
[void](Wait-For { (& $marks) -eq "1`t$site/a`ta`tNews`n2`t$site/b`tb`tNews`n" } 3)
Send-Card 0x204 52 2; Send-Card 0x205 52
Test-That 'a bookmark in the card has a menu' (Wait-For { (Get-State Menu) -eq 1 } 3)
Start-Sleep -Milliseconds 300; Save-Shot 'card-menu' (Get-Window 'SillMenu')
[void][Native]::PostMessageW((Get-Window 'SillMenu'), 0x100, [IntPtr]27, [IntPtr]::Zero)
[void](Wait-For { (Get-State Menu) -eq 0 } 3)
Send-Command ($cmd.SelectTab + 1)
[void](Wait-For { (Get-State Popover) -eq 0 } 3)

Select-TileRow 3 0
Submit-Fields @('Daily')
Test-That 'a folder is renamed' (Wait-For { $t = & $marks; $t.Contains("$site/a`ta`tDaily") -and $t.Contains("$site/b`tb`tDaily") -and -not $t.Contains('News') } 3) (& $marks)

Select-TileRow 0 1
Test-That 'and removed, keeping its bookmarks' (Wait-For { (& $marks) -eq "1`t$site/a`ta`n2`t$site/b`tb`n" } 3) (& $marks)

Select-TileRow 4 0
Submit-Fields @('Alpha', "$site/a", ' Work ')
Test-That 'a bookmark is renamed and put in a folder' (Wait-For { (& $marks) -eq "2`t$site/b`tb`n1`t$site/a`tAlpha`tWork`n" } 3) (& $marks)
Start-Sleep -Milliseconds 400; Save-Shot 'folder-and-tile'

# The bookmark outside folders is the first tile. An address that is taken is asked for again.
Select-TileRow 4 0
Submit-Fields @('Beta', "$site/a", '')
Test-That 'an address that another bookmark has is asked for again' (Wait-For { (Get-State Dialog) -eq 1 } 3)
Submit-Fields @('Beta', "$site/b?new", '')
Test-That 'the address of a bookmark is changed' (Wait-For { (& $marks) -eq "2`t$site/b?new`tBeta`n1`t$site/a`tAlpha`tWork`n" } 3) (& $marks)

# The second tile is 43 further right. A bookmark dropped on a folder goes into it.
Send-Mouse 0x201 29 105 1; Send-Mouse 0x200 50 105 1; Send-Mouse 0x200 72 105 1
Start-Sleep -Milliseconds 200; Save-Shot 'bookmark-over-folder'
Send-Mouse 0x202 72 105
Test-That 'a bookmark is dragged into a folder' (Wait-For { (& $marks) -eq "1`t$site/a`tAlpha`tWork`n2`t$site/b?new`tBeta`tWork`n" } 3) (& $marks)

# The menu that is seen: each has windows that wait hidden.
Add-Type -Namespace E2e -Name Shown -MemberDefinition '[DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);'
function Get-Menus {
  $h = [IntPtr]::Zero
  while (($h = [Native]::FindWindowExW([IntPtr]::Zero, $h, 'SillMenu', [NullString]::Value)) -ne [IntPtr]::Zero) {
    $owner = 0; [void][Native]::GetWindowThreadProcessId($h, [ref]$owner)
    if ($owner -eq $process.Id -and [E2e.Shown]::IsWindowVisible($h)) { $h }
  }
}
function Send-Keys([IntPtr]$to, [int[]]$keys) {
  foreach ($key in $keys) { [void][Native]::PostMessageW($to, 0x100, [IntPtr]$key, [IntPtr]::Zero); Start-Sleep -Milliseconds 60 }
}
function Open-CardMenu([int]$y) {
  Send-Mouse 0x201 29 105 1; Send-Mouse 0x202 29 105
  [void](Wait-For { (Get-State Popover) -eq 1 } 3)
  Send-Card 0x204 $y 2; Send-Card 0x205 $y
  [void](Wait-For { (Get-State Menu) -eq 1 } 3); Start-Sleep -Milliseconds 300
  @(Get-Menus)[0]
}
# Down to Folder, into it, and past the folder that there is.
$menu = Open-CardMenu 52
Send-Keys $menu @(40, 40, 40, 40, 40, 39)
Start-Sleep -Milliseconds 300
Test-That 'the menu of a bookmark opens its folders' (@(Get-Menus).Count -eq 2)
foreach ($one in Get-Menus) { if ($one -ne $menu) { Save-Shot 'menu-folders' $one } }
Send-Keys $menu @(40, 13)
Submit-Fields @(' Home ')
Test-That 'and makes a new one' (Wait-For { (& $marks) -eq "2`t$site/b?new`tBeta`tWork`n1`t$site/a`tAlpha`tHome`n" } 3) (& $marks)

Start-Sleep -Milliseconds 400
Send-Mouse 0x201 29 105 1; Send-Mouse 0x200 50 105 1; Send-Mouse 0x200 72 105 1; Send-Mouse 0x202 72 105
Test-That 'folders are dragged into order' (Wait-For { (& $marks) -eq "1`t$site/a`tAlpha`tHome`n2`t$site/b?new`tBeta`tWork`n" } 3) (& $marks)

# One more bookmark in mid-drag: the tiles are others, and nothing is dropped.
Send-Command $cmd.FocusField; Send-Input "$site/b"
[void](Wait-For { (Get-State Status) -eq 2 } 5); Start-Sleep -Seconds 1
Send-Mouse 0x201 29 105 1; Send-Mouse 0x200 50 105 1; Send-Mouse 0x200 72 105 1
Send-Command $cmd.ToggleBookmark
$kept = "^1`t$site/a`tAlpha`tHome`n2`t$([regex]::Escape("$site/b?new"))`tBeta`tWork`n\d+`t$site/b`tb`n`$"
[void](Wait-For { (& $marks) -match $kept } 3); Start-Sleep -Milliseconds 300
Send-Mouse 0x202 72 105
Test-That 'a drag ends when the bookmarks change' ((Wait-For { (& $marks) -match $kept } 3) -and -not $process.HasExited) (& $marks)
Send-Command $cmd.ToggleBookmark
[void](Wait-For { -not (& $marks).Contains("$site/b`t") } 3); Start-Sleep -Milliseconds 300

# The button of the list is at the end of the last field, 85 over the bottom of the dialog.
$menu = Open-CardMenu 52
Send-Keys $menu @(40, 40, 40, 40, 13)
[void](Wait-For { (Get-State Dialog) -eq 1 } 3); Start-Sleep -Milliseconds 700
$dialog = Get-Window 'SillDialog'
$box = New-Object Native+Rect; [void][Native]::GetWindowRect($dialog, [ref]$box)
# A name that is not in the list lights none of it: a space there is not for the field.
$at = ([int]($box.B - $box.T - 85 * $dpi / 96) -shl 16) -bor [int](100 * $dpi / 96)
[void][Native]::PostMessageW($dialog, 0x201, [IntPtr]1, [IntPtr]$at)
[void][Native]::PostMessageW($dialog, 0x202, [IntPtr]::Zero, [IntPtr]$at)
$edit = [IntPtr]::Zero
foreach ($i in 1..3) { $edit = [Native]::FindWindowExW($dialog, $edit, 'Edit', [NullString]::Value) }
Start-Sleep -Milliseconds 200
[void][Native]::SendMessageW($edit, 0xC, [IntPtr]::Zero, 'Recipes')
Send-Keys $edit @(40)
Test-That 'the Down key opens the list' (Wait-For { @(Get-Menus).Count -eq 1 } 3)
Send-Keys $edit @(32); Start-Sleep -Milliseconds 200
Test-That 'and a space in it leaves the field' ([Native]::SendMessageW($edit, 0xE, [IntPtr]::Zero, [IntPtr]::Zero) -eq 7)
Send-Keys $edit @(27)
[void](Wait-For { @(Get-Menus).Count -eq 0 } 3); Start-Sleep -Milliseconds 400
[void][Native]::SendMessageW($edit, 0xC, [IntPtr]::Zero, 'Home')
$at = ([int]($box.B - $box.T - 85 * $dpi / 96) -shl 16) -bor [int](383 * $dpi / 96)
[void][Native]::PostMessageW($dialog, 0x201, [IntPtr]1, [IntPtr]$at)
[void][Native]::PostMessageW($dialog, 0x202, [IntPtr]::Zero, [IntPtr]$at)
Test-That 'the dialog lists the folders' (Wait-For { @(Get-Menus).Count -eq 1 } 3)
Start-Sleep -Milliseconds 300
Save-Shot 'dialog-with-list' $dialog
$list = @(Get-Menus)[0]
if ($list) { Save-Shot 'dialog-list' $list; Send-Keys $list @(40, 13) }  # Home is the one it has
[void](Wait-For { @(Get-Menus).Count -eq 0 } 3)
Send-Keys $dialog @(13)
Test-That 'and the one chosen there takes it' (Wait-For { (& $marks) -eq "2`t$site/b?new`tBeta`tWork`n1`t$site/a`tAlpha`tWork`n" } 3) (& $marks)

Send-Command $cmd.Bookmarks
Test-That 'the bookmarks page shows the folders' (Wait-For { (Get-State Status) -eq 5 } 3)
Start-Sleep -Milliseconds 600; Save-Shot 'bookmarks-folders'
Stop-WebServer $web
