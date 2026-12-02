# Script filters that only trusted lists may use: they rewrite scripts and answers, set any value,
# cookies and storage, and click. Run by run.ps1 -Only scripts, with its helpers.

'script filters of trusted lists'
if (-not $process.HasExited) {
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
}
$untrusted = @('[Adblock Plus 2.0]', '||ads.test^', 'localhost##+js(trusted-set, sillUntrusted, json:"no")') -join "`n"
$trusted = @(
  '[Adblock Plus 2.0]',
  'localhost##+js(rpnt, script, window.adShown = true, window.adShown = false)',
  'localhost##+js(trusted-set, sillConfig, json:{"ads":false})',
  'localhost##+js(trusted-replace-argument, document.querySelector, 0, json:"#real", condition, ad-box)',
  'localhost##+js(trusted-set-cookie, sill_consent, yes)',
  'localhost##+js(trusted-set-local-storage-item, sill_seen, $now$)',
  'localhost##+js(trusted-set-attr, #box, data-state, done)',
  'localhost##+js(trusted-click-element, #next, , 100)',
  'localhost##+js(trusted-rpfr, adSlots, noAds, /data)',
  'localhost##+js(trusted-replace-xhr-response, adSlots, noAds, /data)',
  'localhost##+js(trusted-prevent-fetch, /blocked, hello)',
  'localhost##+js(trusted-prevent-xhr, /blocked, hello)'
) -join "`n"
$page = @'
<title>kinds</title><div id=real></div><div id=box></div><button id=next onclick="window.clicked = 1">n</button>
<script>window.adShown = true</script>
<script>
addEventListener('load', async () => {
  const xhr = (u) => new Promise((done) => {
    const r = new XMLHttpRequest(); r.open('GET', u); r.onload = () => done(r.responseText); r.send();
  });
  window.out = [String(window.adShown), String(window.sillConfig && sillConfig.ads),
    String(document.querySelector('#ad-box') === document.getElementById('real')),
    String(/sill_consent=yes/.test(document.cookie)), String(/^\d+$/.test(localStorage.sill_seen)),
    await (await fetch('/data')).text(), await xhr('/data'), await (await fetch('/blocked')).text(),
    await xhr('/blocked'), String(window.sillUntrusted)].join(' ');
});
</script>
'@
$web = Start-WebServer @{ '/list' = $untrusted; '/trusted' = "! Title: trusted`n$trusted"; '/kinds' = $page; '/data' = 'adSlots here' }
$site = $web.Url
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=* --host-resolver-rules=`"MAP other.test 127.0.0.1`""
Set-Session @("1`t0`t$site/kinds`tkinds")
Start-Sill @("--filter-list=$site/list", "--trusted-filter-list=$site/trusted")
[void](Wait-For { (Get-State Status) -eq 2 })
Test-That 'rules are installed' (Wait-For { (Get-State Rules) -eq 1 } 15)
# From another site, as a script that is new to a page of the same process counts from the next one.
$other = "http://other.test:$(([Uri]$site).Port)/"
[void](Invoke-Page $port "$site/kinds" "void setTimeout(() => location.href = '$other', 50)"); Start-Sleep -Seconds 2
[void](Invoke-Page $port 'http://other.test' "void setTimeout(() => location.href = '$site/kinds', 50)")
$out = { try { Invoke-Page $port "$site/kinds" 'window.out || ""' } catch { '' } }
$want = 'false false true true true noAds here noAds here hello hello undefined'
Test-That 'scripts, values, arguments, cookies, storage and answers' (Wait-For { (& $out) -eq $want } 8) (& $out)
$late = { try { Invoke-Page $port "$site/kinds" 'document.getElementById("box").dataset.state + " " + window.clicked' } catch { '' } }
Test-That 'attributes and clicks' (Wait-For { (& $late) -eq 'done 1' } 5) (& $late)
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
Stop-WebServer $web
