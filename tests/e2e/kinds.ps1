# Script filters that any list may use, and the scripts that stand in for blocked ones. Run by run.ps1
# -Only kinds, with its helpers.

'kinds of script filters'
if (-not $process.HasExited) {
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
}
$list = @(
  '[Adblock Plus 2.0]',
  '/ima3.js$script,redirect=google-ima.js', '/fp2.js$script,redirect=fingerprint2.js',
  'localhost##+js(aost, sillTrap, badCaller)',
  'localhost##+js(nano-stb, sillTick, 60000, 0.001)',
  'localhost##+js(noeval-if, sillEvil)',
  'localhost##+js(json-prune, ads list.[-].ad deep.*.gone, marker)',
  'localhost##+js(json-prune-fetch-response, ads, , propsToMatch, /fetched)',
  'localhost##+js(json-prune-xhr-response, ads, , propsToMatch, /asked)',
  'localhost##+js(ra, onclick|hidden, #r, stay)',
  'localhost##+js(rc, shut, #r)',
  'localhost##+js(set-attr, #i, src, [data-src])',
  'localhost##+js(set-attr, #j, href, [data-bad])',
  'localhost##+js(set-attr, #k, srcdoc, [data-doc])',
  'localhost##+js(aost, sillInline, inlineScript)',
  'localhost##+js(set-local-storage-item, sillSeen, true)',
  'localhost##+js(set-local-storage-item, sillBad, anything I like)',
  'localhost##+js(set-cookie, sillCookie, accepted)',
  'localhost##+js(set-cookie, sillBadCookie, secret-token)',
  'localhost##+js(remove-cookie, sillOld)',
  'localhost##+js(nowebrtc)',
  'localhost##+js(href-sanitizer, a#h, ?to)'
) -join "`n"
$page = @'
<title>kinds</title><script>document.cookie = 'sillOld=1; path=/'</script>
<div id=r class="a shut" hidden onclick="1">r</div><img id=i data-src="/pic.gif"><a id=j data-bad="java&#10;script:1">j</a><iframe id=k data-doc="x"></iframe>
<a id=h href="http://x.test/?to=https%3A%2F%2Fy.test%2Fz">h</a>
<script src="/ima3.js"></script><script src="/fp2.js"></script><script src="/def.js"></script>
<script>
var sillTrap = 5;
function badCaller() { return sillTrap; }
function goodCaller() { return sillTrap; }
const out = window.out = {};
const t = (name, f) => { try { out[name] = f(); } catch (e) { out[name] = 'stopped'; } };
t('aost', () => goodCaller() + '/' + (() => { try { return badCaller(); } catch { return 'stopped'; } })());
t('inline', () => sillInline);
setTimeout(function sillTick() { out.tick = 'soon'; }, 60000);
t('eval', () => String(eval('"sillEvil"')) + '/' + eval('1+1'));
t('prune', () => JSON.stringify(JSON.parse('{"marker":1,"ads":[1],"list":[{"ad":1},{"k":2}],"deep":{"a":{"gone":1,"b":2}}}')) +
  JSON.stringify(JSON.parse('{"ads":[1]}')));
t('rtc', () => String(RTCPeerConnection).includes('native code') ? 'real' : 'stub');
t('bad', () => localStorage.sillBad + '/' + document.cookie.includes('sillBadCookie'));
t('kept', () => localStorage.sillSeen + '/' + document.cookie.includes('sillCookie=accepted'));
// A player, as they use it.
const events = [];
const I = window.google?.ima;
if (I) {
  const container = new I.AdDisplayContainer(document.body, document.createElement('video')); container.initialize();
  I.settings.setLocale('pt'); I.settings.setVpaidMode(I.ImaSdkSettings.VpaidMode.ENABLED);
  const loader = new I.AdsLoader(container);
  loader.addEventListener(I.AdErrorEvent.Type.AD_ERROR, () => events.push('error'));
  loader.addEventListener(I.AdsManagerLoadedEvent.Type.ADS_MANAGER_LOADED, (e) => {
    const s = new I.AdsRenderingSettings();
    const m = e.getAdsManager(document.createElement('video'), s);
    for (const k of ['CONTENT_PAUSE_REQUESTED', 'CONTENT_RESUME_REQUESTED', 'ALL_ADS_COMPLETED']) m.addEventListener(I.AdEvent.Type[k], (a) => events.push(a.type));
    m.init(640, 360, I.ViewMode.NORMAL); m.setVolume(0.5); m.start();
  });
  const request = new I.AdsRequest(); request.adTagUrl = 'http://ads.test/'; loader.requestAds(request);
}
addEventListener('load', async () => {
  await new Promise((d) => { const s = document.createElement('script'); s.src = '/out.js'; s.onload = s.onerror = d; document.head.append(s); });
  out.fetched = await (await fetch('/fetched')).text();
  out.asked = await new Promise((done) => { const x = new XMLHttpRequest(); x.open('GET', '/asked'); x.responseType = 'json'; x.onload = () => done(JSON.stringify(x.response)); x.send(); });
  out.print = await new Promise((done) => window.Fingerprint2 ? Fingerprint2.get((c) => done(Array.isArray(c) ? Fingerprint2.x64hash128('a', 31).length : 'no')) : done('none'));
  setTimeout(() => {
    out.ima = events.join();
    out.dom = [r.hasAttribute('onclick'), r.hidden, r.className, i.getAttribute('src'), j.getAttribute('href'), k.hasAttribute('srcdoc'), h.href, document.cookie.includes('sillOld')].join();
    window.done = 1;
  }, 1200);
});
</script>
'@
$json = '{"ads":[1],"rest":2}'
$web = Start-WebServer @{ '/list' = $list; '/kinds' = $page; '/fetched' = $json; '/asked' = $json; '/pic.gif' = 'x'; '/def.js' = 'window.sillInline = 7'; '/out.js' = 'try { out.outside = sillInline } catch { out.outside = "stopped" }' }
$site = $web.Url
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=* --host-resolver-rules=`"MAP other.test 127.0.0.1`""
Set-Session @("1`t0`t$site/kinds`tkinds")
Start-Sill @("--filter-list=$site/list")
[void](Wait-For { (Get-State Status) -eq 2 })
Test-That 'rules are installed' (Wait-For { (Get-State Rules) -eq 1 } 15)
# From another site, as a script that is new to a page of the same process counts from the next one.
[void](Invoke-Page $port "$site/kinds" "void setTimeout(() => location.href = 'http://other.test:$(([Uri]$site).Port)/', 50)"); Start-Sleep -Seconds 2
[void](Invoke-Page $port 'http://other.test' "void setTimeout(() => location.href = '$site/kinds', 50)")
[void](Wait-For { try { (Invoke-Page $port "$site/kinds" 'window.done') -eq 1 } catch { $false } } 12)
$is = { param($name) try { Invoke-Page $port "$site/kinds" "String(out.$name)" } catch { 'no page' } }
foreach ($one in @(
    @('aost', '5/stopped'), @('tick', 'soon'), @('inline', 'stopped'), @('outside', '7'), @('eval', 'undefined/2'),
    @('prune', '{"marker":1,"list":[{"k":2}],"deep":{"a":{"b":2}}}{"ads":[1]}'), @('fetched', '{"rest":2}'), @('asked', '{"rest":2}'),
    @('rtc', 'stub'), @('kept', 'true/true'), @('bad', 'undefined/false'),
    @('dom', 'false,false,a,/pic.gif,,false,https://y.test/z,false'), @('print', '32'),
    @('ima', 'contentPauseRequested,contentResumeRequested,allAdsCompleted'))) {
  $got = & $is $one[0]
  Test-That "$($one[0])" ($got -eq $one[1]) $got
}
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
Stop-WebServer $web
