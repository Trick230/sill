# Extensions of the Chrome Web Store. Needs the internet. Run by run.ps1 -Only extensions.

'extensions'
Test-That 'clean exit' (Stop-Sill)
[void](Wait-For { (Get-Engine).Count -eq 0 })
$id = 'ddkjiahejlhfcafbddmgiahcphecmpfh'  # uBlock Origin Lite
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=*"
Set-Session @("1`t0`thttps://chromewebstore.google.com/detail/ublock-origin-lite/$id`tstore")
Start-Sill
function Get-Window([string]$class) {
  $h = [IntPtr]::Zero
  while (($h = [Native]::FindWindowExW([IntPtr]::Zero, $h, $class, [NullString]::Value)) -ne [IntPtr]::Zero) {
    $owner = 0; [void][Native]::GetWindowThreadProcessId($h, [ref]$owner)
    if ($owner -eq $process.Id) { return $h }
  }
}
[void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 4
# In Europe the store first asks about cookies: none.
try { [void](Invoke-Page $port 'https://consent.google.com' "document.querySelector('form[action*=save] button, form[action*=save] input[type=submit]').click()" $true) } catch { }
Test-That 'the page of an extension has a button' (Wait-For { (Get-State PageButton) -eq 1 } 10)
Start-Sleep -Seconds 2
Save-Shot 'store'
Send-Command $cmd.AddExtension
Test-That 'it is brought, and the user asked' (Wait-For { (Get-State Dialog) -eq 1 } 60)
Start-Sleep -Milliseconds 800; Save-Shot 'add-extension' (Get-Window 'SillDialog')
[void][Native]::PostMessageW((Get-Window 'SillDialog'), 0x100, [IntPtr]13, [IntPtr]::Zero)
Test-That 'it is added' (Wait-For { (Test-Path "$data\Extensions\list.txt") -and (Get-Content "$data\Extensions\list.txt" -Raw).Contains($id) } 30)
Start-Sleep -Seconds 1
Test-That 'and the button goes' ((Get-State PageButton) -eq 0)
Send-Command $cmd.NewTab; Start-Sleep -Milliseconds 300; Send-Input 'https://example.com/'
[void](Wait-For { (Get-State Status) -eq 2 } 10); Start-Sleep -Seconds 3
Send-Command $cmd.ShowExtensions; Start-Sleep -Milliseconds 800
Test-That 'it is in the card' ((Get-State Popover) -eq 1)
Save-Shot 'extensions-card' (Get-Window 'SillPopover')
[void][Native]::PostMessageW((Get-Window 'SillPopover'), 0x100, [IntPtr]40, [IntPtr]::Zero)
[void][Native]::PostMessageW((Get-Window 'SillPopover'), 0x100, [IntPtr]13, [IntPtr]::Zero)
Test-That 'and opens its own page' (Wait-For { (Get-State Extension) -eq 1 } 5)
$page = { @(Invoke-RestMethod "http://127.0.0.1:$port/json/list" | ForEach-Object { $_ } | Where-Object { $_.url.StartsWith("chrome-extension://$id/") }) }
Test-That 'which is there' (Wait-For { (& $page).Count -gt 0 } 10)
Start-Sleep -Seconds 4
try { Test-That 'and knows the page in front' ((Invoke-Page $port "chrome-extension://$id/" 'document.body.innerText').Contains('example.com')) } catch { "  note  $_" }
Save-Shot 'extension-popup' (Get-Window 'SillExtension')
$r = New-Object Native+Rect; [void][Native]::GetWindowRect((Get-Window 'SillExtension'), [ref]$r)
"  note  popup of $($r.R - $r.L) by $($r.B - $r.T)"
Send-Command $cmd.Settings; Start-Sleep -Milliseconds 600
Test-That 'clean exit' (Stop-Sill)
[void](Wait-For { (Get-Engine).Count -eq 0 })
Start-Sill
[void](Wait-For { (Get-State Status) -ge 2 }); Start-Sleep -Seconds 2
Send-Command $cmd.ShowExtensions; Start-Sleep -Milliseconds 800
Test-That 'and is still there after a restart' ((Get-State Popover) -eq 1 -and (Get-Content "$data\Extensions\list.txt" -Raw).Contains($id))
Save-Shot 'extensions-card-2' (Get-Window 'SillPopover')
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
