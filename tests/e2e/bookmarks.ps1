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
Send-Command ($cmd.SelectTab + 1)
[void](Wait-For { (Get-State Popover) -eq 0 } 3)

Select-TileRow 3 0
Submit-Fields @('Daily')
Test-That 'a folder is renamed' (Wait-For { $t = & $marks; $t.Contains("$site/a`ta`tDaily") -and $t.Contains("$site/b`tb`tDaily") -and -not $t.Contains('News') } 3) (& $marks)

Select-TileRow 0 1
Test-That 'and removed, keeping its bookmarks' (Wait-For { (& $marks) -eq "1`t$site/a`ta`n2`t$site/b`tb`n" } 3) (& $marks)

Select-TileRow 4 0
Submit-Fields @('Alpha', ' Work ')
Test-That 'a bookmark is renamed and put in a folder' (Wait-For { (& $marks) -eq "2`t$site/b`tb`n1`t$site/a`tAlpha`tWork`n" } 3) (& $marks)
Start-Sleep -Milliseconds 400; Save-Shot 'folder-and-tile'

Send-Command $cmd.Bookmarks
Test-That 'the bookmarks page shows the folders' (Wait-For { (Get-State Status) -eq 5 } 3)
Start-Sleep -Milliseconds 600; Save-Shot 'bookmarks-folders'
Stop-WebServer $web
