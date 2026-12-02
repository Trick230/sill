# Network filters written as regular expressions, and one that Sill leaves out because the engine
# would refuse it, and with it every rule beside it. Run by run.ps1 -Only regexes, with its helpers.

'filters with regular expressions'
if (-not $process.HasExited) {
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
}
$list = @('[Adblock Plus 2.0]', '/\/ad[0-9]{3}\.js/', '@@/\/ad999\.js/', '/\/track(?=er)/', '/banner/*') -join "`n"
$page = @'
<title>regexes</title><script>
const get = (u) => fetch(u, { cache: 'no-store' }).then((r) => (r.ok ? 1 : 0), () => 0);
addEventListener('load', async () => {
  document.title = ['/ad123.js', '/ad999.js', '/adx.js', '/tracker', '/banner/x'].length + ' ' +
    (await Promise.all(['/ad123.js', '/ad999.js', '/adx.js', '/tracker', '/banner/x'].map(get))).join(' ');
});
</script>
'@
$pages = @{ '/list' = $list; '/regexes' = $page }
foreach ($path in '/ad123.js', '/ad999.js', '/adx.js', '/tracker', '/banner/x') { $pages[$path] = 'x' }
$web = Start-WebServer $pages
$site = $web.Url
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=*"
# Counting what is stopped, which is off unless chosen.
[IO.File]::WriteAllText("$data\settings.txt", "sill-settings 1`ncount_blocked=1`n", (New-Object Text.UTF8Encoding $false))
Set-Session @("1`t0`t$site/regexes`tregexes")
Start-Sill @("--filter-list=$site/list")
[void](Wait-For { (Get-State Status) -eq 2 })
Test-That 'rules are installed' (Wait-For { (Get-State Rules) -eq 1 } 15)
[void](Invoke-Page $port "$site/regexes" 'location.reload()')
$seen = { try { Invoke-Page $port "$site/regexes" 'document.title' } catch { '' } }
# Blocked by the expression, let through by its exception, not matched, refused and so left out, by a pattern.
Test-That 'an expression blocks, its exception lets through, and one the engine would refuse is left out' (Wait-For { (& $seen) -eq '5 0 1 1 1 0' } 8) (& $seen)
Test-That 'what is stopped is counted for the page' ((Get-State Blocked) -eq 2) (Get-State Blocked)

'the user''s own filters'
# Written while Sill runs, they count once its window is in front again.
[IO.File]::WriteAllText("$data\my-filters.txt", "! mine`r`n/adx.js`r`n")
[void][Native]::SendMessageW($hwnd, 0x0006, [IntPtr]1, [IntPtr]::Zero)  # WM_ACTIVATE
$rules = "$data\Blocker\lists.txt"
Test-That 'they are read with the lists' (Wait-For { (Test-Path $rules) -and ((Get-Content $rules -Raw) -match '(?m)^user ') } 10)
Start-Sleep -Seconds 1
[void](Invoke-Page $port "$site/regexes" 'location.reload()')
Test-That 'and block' (Wait-For { (& $seen) -eq '5 0 1 0 1 0' } 8) (& $seen)
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
Stop-WebServer $web
