# Element hiding that needs a script: :has-text, :upward, :style, :remove, and what a page adds
# later. Run by run.ps1 -Only hiding, with its helpers.

'hiding with a script'
if (-not $process.HasExited) {
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
}
$list = "[Adblock Plus 2.0]`n||ads.test^`nlocalhost##div.card:has-text(/sponsored/i)`nlocalhost##.wrap span.mark:upward(2)`n" +
  "localhost##.styled:style(color: rgb(255, 0, 0) !important)`nlocalhost##.gone:remove()`n" +
  "localhost#?#.late:has-text(Later)`nlocalhost##.kept:has-text(Kept)`nlocalhost#@#.kept:has-text(Kept)`n"
$page = '<title>hiding</title><div class=card id=a>A Sponsored post</div><div class=card id=b>Normal</div>' +
  '<div id=outer><div class=wrap><span class=mark>m</span></div></div><p class=styled id=s>x</p>' +
  '<p class=gone id=g>x</p><p class=kept id=k>Kept</p>' +
  '<script>setTimeout(() => { const d = document.createElement("div"); d.className = "late"; d.id = "l";' +
  ' d.textContent = "Later"; document.body.append(d) }, 800)</script>'
$web = Start-WebServer @{ '/list' = $list; '/hiding' = $page }
$site = $web.Url
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=*"
Set-Session @("1`t0`t$site/hiding`thiding")
Start-Sill @("--filter-list=$site/list")
[void](Wait-For { (Get-State Status) -eq 2 })
Test-That 'rules are installed' (Wait-For { (Get-State Rules) -eq 1 } 15)
[void](Invoke-Page $port "$site/hiding" 'location.reload()')
Start-Sleep -Seconds 1
$seen = {
  Invoke-Page $port "$site/hiding" @'
['a', 'b', 'outer', 'k', 'l'].map((id) => { const e = document.getElementById(id); return e ? getComputedStyle(e).display : 'none' }).join(' ') +
  ' ' + getComputedStyle(document.getElementById('s')).color + ' ' + !document.getElementById('g')
'@
}
$want = 'none block none block none rgb(255, 0, 0) true'
Test-That 'text, ancestors, styles, removal and what comes later' (Wait-For { (& $seen) -eq $want } 5) (& $seen)
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
Stop-WebServer $web
