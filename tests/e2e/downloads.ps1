# Downloads that fail say why, and a program that nobody knows is not left waiting. Run by
# run.ps1 -Only downloads, with its helpers.

'downloads'
Test-That 'clean exit' (Stop-Sill)
[void](Wait-For { (Get-Engine).Count -eq 0 })
New-Item -ItemType Directory -Force "$work\dl" | Out-Null
[IO.File]::WriteAllText("$data\settings.txt", "sill-settings 1`ndownload_dir=$work\dl`n", (New-Object Text.UTF8Encoding $false))
$web = Start-WebServer @{ '/page' = '<title>page</title>page'; '/tool' = 'MZ this is not a program' }
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=*"
Set-Session @("1`t0`t$($web.Url)/page`tpage")
Start-Sill
[void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 1
$lines = { try { @(Get-Content "$data\downloads.txt" -ErrorAction Stop) } catch { @() } }
$save = { param($path, $name) [void](Invoke-Page $port "$($web.Url)/page" "void (() => { const a = document.createElement('a'); a.href = '$path'; a.download = '$name'; document.body.append(a); a.click() })()" $true) }
& $save '/tool' 'tool.exe'
$state = { $line = @((& $lines) -match 'tool\.exe')[0]; if ($line) { $line.Split("`t")[1] } }
# The question of the engine is a window of its own.
Add-Type -Namespace E2e -Name Seen -MemberDefinition '[DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);'
$list = { $h = [IntPtr]::Zero; $n = 0; while (($h = [Native]::FindWindowExW([IntPtr]::Zero, $h, 'Chrome_WidgetWin_1', [NullString]::Value)) -ne [IntPtr]::Zero) { if ([E2e.Seen]::IsWindowVisible($h)) { $n++; $script:found = $h } }; $n }
Start-Sleep -Milliseconds 700
Test-That 'the list of the engine is not left over the page' ((& $list) -eq 0)
Test-That 'a program that nobody knows is asked about' (Wait-For { (& $list) -eq 1 } 10) "(state $(& $state))"
Start-Sleep -Milliseconds 800; if ($script:found) { Save-Shot 'download-asked' $script:found }
Test-That 'clean exit while it waits' (Stop-Sill)
[void](Wait-For { (Get-Engine).Count -eq 0 })
Start-Sill
[void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 1
[void](Wait-For { try { (Invoke-Page $port "$($web.Url)/page" 'document.readyState + document.title') -eq 'completepage' } catch { $false } } 10)
Start-Sleep -Milliseconds 500
& $save '/none' 'none.txt'
Test-That 'one that the site does not have says so' (Wait-For { @((& $lines) -match '^\d+\t20\t').Count -eq 1 } 8) "($((& $lines)[-1]))"
Send-Command $cmd.Downloads; Start-Sleep -Milliseconds 600; Save-Shot 'downloads'
Test-That 'clean exit' (Stop-Sill)
[void](Wait-For { (Get-Engine).Count -eq 0 })
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
Stop-WebServer $web
