# The button of an extension without a popup, and its shortcuts, with one made here. Run by
# run.ps1 -Only extension_events, with its helpers.

'extension events'
Test-That 'clean exit' (Stop-Sill)
[void](Wait-For { (Get-Engine).Count -eq 0 })
# Its id is the hash of its key, as letters.
$keyBytes = [byte[]](1..64)
$hash = [Security.Cryptography.SHA256]::Create().ComputeHash($keyBytes)
$id = -join ($hash[0..15] | ForEach-Object { [char](97 + ($_ -shr 4)); [char](97 + ($_ -band 15)) })
$folder = "$data\Extensions\$id\17000000001000"
New-Item -ItemType Directory -Force $folder | Out-Null
$web = Start-WebServer @{ '/front' = '<title>front</title>front'; '/other' = '<title>other</title>other' }
$manifest = @{ name = 'Test'; version = '1.0'; manifest_version = 3; key = [Convert]::ToBase64String($keyBytes)
  action = @{}; background = @{ service_worker = 'worker.js' }; permissions = @('scripting'); host_permissions = @('http://localhost/*')
  options_page = 'options.html'
  commands = @{ 'say-it' = @{ suggested_key = @{ default = 'Ctrl+Shift+Y' }; description = 'say' } } } | ConvertTo-Json -Depth 5
$utf8 = New-Object Text.UTF8Encoding $false
[IO.File]::WriteAllText("$folder\manifest.json", $manifest, $utf8)
[IO.File]::WriteAllText("$folder\options.html", '<title>options</title>', $utf8)
[IO.File]::WriteAllText("$folder\worker.js", @'
const mark = (tab, text) => chrome.scripting.executeScript({ target: { tabId: tab.id }, func: (t) => { document.title = t; }, args: [text] });
chrome.action.onClicked.addListener((tab) => mark(tab, 'clicked'));
chrome.commands.onCommand.addListener((name, tab) => mark(tab, name));
'@, $utf8)
[IO.File]::WriteAllText("$data\Extensions\list.txt", "chrome`t$id`t1`t17000000001000`n", $utf8)
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=*"
Set-Session @("0`t0`t$($web.Url)/other`tother", "1`t0`t$($web.Url)/front`tfront")
Start-Sill
[void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 1
Send-Command $cmd.SelectTab; [void](Wait-For { (Get-State Live) -eq 2 }); Start-Sleep -Seconds 1
Send-Command ($cmd.SelectTab + 1); Start-Sleep -Seconds 1
Test-That 'both pages are live' ((Get-State Live) -eq 2)
[void](Get-State AddLocalExtension); Start-Sleep -Seconds 2
$title = { param($page) try { Invoke-Page $port "$($web.Url)/$page" 'document.title' } catch { "$_" } }
$targets = { @(Invoke-RestMethod "http://127.0.0.1:$port/json/list" | ForEach-Object { $_ } | Where-Object { $_.url.StartsWith("chrome-extension://$id/") -and $_.type -ne 'service_worker' }).Count }
Test-That 'a click reaches its worker, with the tab in front' ((Get-State ClickExtension) -eq 1 -and (Wait-For { (& $title 'front') -eq 'clicked' } 8)) "($(& $title 'front'))"
Test-That 'and so does a shortcut' ((Get-State RunShortcut) -eq 1 -and (Wait-For { (& $title 'front') -eq 'say-it' } 8)) "($(& $title 'front'))"
Test-That 'not the other tab' ((& $title 'other') -eq 'other') "($(& $title 'other'))"
Test-That 'nor the options' ((Get-State Tabs) -eq 2)
Test-That 'and nothing of it is left open' (Wait-For { (& $targets) -eq 0 } 5) "($(& $targets))"
Start-Sleep -Seconds 1
# As the engine stops it when it has been idle.
$worker = { @(Invoke-RestMethod "http://127.0.0.1:$port/json/list" | ForEach-Object { $_ } | Where-Object { $_.url.StartsWith("chrome-extension://$id/") -and $_.type -eq 'service_worker' }) }
foreach ($one in (& $worker)) { [void](Invoke-WebRequest -UseBasicParsing "http://127.0.0.1:$port/json/close/$($one.id)") }
Test-That 'its worker is stopped' (Wait-For { (& $worker).Count -eq 0 } 10)
Send-Command $cmd.SelectTab; Start-Sleep -Seconds 1
Test-That 'the tab in front changes with it' ((Get-State ClickExtension) -eq 1 -and (Wait-For { (& $title 'other') -eq 'clicked' } 8)) "($(& $title 'other'))"
[void](Get-State ClickExtension)
Test-That 'clean exit while one is told' (Stop-Sill)
Test-That 'and the engine ends' (Wait-For { (Get-Engine).Count -eq 0 } 10)
# A worker that has not run since the start, and that listens to nothing.
[IO.File]::WriteAllText("$folder\worker.js", '1;', $utf8)
[IO.File]::WriteAllText("$folder\manifest.json", $manifest.Replace('"1.0"', '"1.1"'), $utf8)
Start-Sill
[void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 1
[void](Get-State AddLocalExtension); Start-Sleep -Seconds 2
[void](Get-State ClickExtension)
Test-That 'one that does not listen opens its options' (Wait-For { (Get-State Tabs) -eq 3 } 8)
Test-That 'clean exit' (Stop-Sill)
[void](Wait-For { (Get-Engine).Count -eq 0 })
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
Stop-WebServer $web
