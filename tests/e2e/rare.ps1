# The rarer kinds of script filters, and more scripts and files that stand in for blocked ones. Run by
# run.ps1 -Only rare, with its helpers.

'rarer kinds of script filters'
if (-not $process.HasExited) {
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
}
$list = @(
  '[Adblock Plus 2.0]',
  '/s-ads.js$script,redirect=googlesyndication_adsbygoogle.js', '/s-gpt.js$script,redirect=googletagservices_gpt.js',
  '/s-gtm.js$script,redirect=googletagmanager_gtm.js:5', '/s-ga.js$script,redirect=google-analytics.com/analytics.js',
  '/s-aps.js$script,redirect=amazon_apstag.js', '/s-flag.js$script,redirect=prebid-ads.js',
  '/s-video.mp4$media,redirect=noop-1s.mp4', '/s-vast$xhr,redirect=noopvast-3.0', '/s-json$xhr,redirect=noopjson',
  'localhost##+js(xml-prune, Ad, , /x.mpd)',
  'localhost##+js(m3u-prune, adseg, /x.m3u8)',
  'localhost##+js(nofab)', 'localhost##+js(norafif, sillFrame)',
  'localhost##+js(prevent-innerHTML, #q, badmarkup)', 'localhost##+js(disable-newtab-links)',
  'localhost##+js(json-edit, ..nodes.*[?.kind=="ad"])',
  'localhost##+js(json-edit, .set=true)',
  'localhost##+js(json-edit-fetch-response, .flags.*[?.name^="Ad"], propsToMatch, /x-flags)',
  'localhost##+js(edit-object-on-setter, sillVars, $./^ad_/)',
  'localhost##+js(trusted-json-edit, .untrusted=1)',
  'localhost##+js(json-edit-fetch-response, .gone, propsToMatch, /embed/settings)',
  'localhost##+js(edit-object-on-setter, sillVars, $.second)',
  'localhost##+js(popads.net)',
  'localhost##+js(m3u-prune, /#EXT-X-DISCONTINUITY.{1\,100}#EXT-X-DISCONTINUITY/gm, /y.m3u8)'
) -join "`n"
$trusted = @(
  '[Adblock Plus 2.0]',
  'localhost##+js(trusted-json-edit, .flags.ads=false)',
  'localhost##+js(trusted-json-edit-xhr-response, .a.b={"c":1}, propsToMatch, /x-ask)',
  'localhost##+js(trusted-replace-outbound-text, String.prototype.trim, /old/, new, condition, keep)',
  'localhost##+js(trusted-suppress-native-method, document.createElement, "sillbad", prevent)',
  'localhost##+js(trusted-override-element-method, HTMLAnchorElement.prototype.click, a.no)',
  'localhost##+js(trusted-suppress-native-method, document.createTextNode, ''"/chp_?ad/"'', prevent)',
  'localhost##+js(trusted-suppress-native-method, document.createComment, "x", prevent, inlineScript)',
  'localhost##+js(trusted-create-html, #q2, <b id=made>x</b>)',
  'localhost##+js(trusted-prevent-dom-bypass, Node.prototype.appendChild, JSON.parse)'
) -join "`n"
$page = @'
<title>rare</title><div id=q></div><div id=q2></div><ins class=adsbygoogle id=ins></ins><a id=n target=_blank href="/new">n</a>
<script>
window.out = {}; window.seen = [];
window.adsbygoogle = [{ onReady: () => seen.push('ads') }];
window.googletag = { cmd: [() => seen.push('gpt')] };
window.dataLayer = [{ eventCallback: () => seen.push('gtm') }];
window.GoogleAnalyticsObject = 'ga'; window.ga = function () { (ga.q = ga.q || []).push(arguments); };
ga('send', { hitCallback: () => seen.push('ga') });
window.apstag = { _Q: [['f', [{}, () => seen.push('aps')]]] };
</script>

<script src=/s-ads.js></script><script src=/s-gpt.js></script><script src=/s-gtm.js></script><script src=/s-ga.js></script>
<script src=/s-aps.js></script><script src=/s-flag.js></script>
<script>
const t = (name, f) => { try { out[name] = String(f()); } catch (e) { out[name] = 'error ' + e.message; } };
t('flag', () => window.canRunAds);
t('fab', () => { new FuckAdBlock().onDetected(() => seen.push('found')).onNotDetected(() => seen.push('fab')); return typeof fuckAdBlock.check; });
t('popads', () => { try { window.PopAds = 5; return 'set'; } catch { return 'stopped'; } });
t('inner', () => { q.innerHTML = '<i>badmarkup</i>'; const a = q.innerHTML; q.innerHTML = 'fine'; return a + '/' + q.innerHTML; });
t('edit', () => JSON.stringify(JSON.parse('{"x":{"nodes":[{"kind":"ad"},{"kind":"post"},{"kind":"ad"}]},"set":1}')));
t('tedit', () => JSON.stringify(JSON.parse('{"flags":{"ads":true},"untrusted":0}')));
t('setter', () => { window.sillVars = { ad_a: 1, b: 2, second: 3 }; return JSON.stringify(sillVars); });
t('outbound', () => 'old keep'.trim() + '/' + 'old'.trim());
t('suppress', () => String(document.createElement('sillbad')) + '/' + document.createElement('p').localName);
t('quoted', () => String(document.createTextNode('chpad')) + '/' + document.createTextNode('fine').data);
t('stack', () => String(document.createComment('x')));
t('override', () => { const a = document.createElement('a'); a.className = 'no'; let c = 0; a.onclick = (e) => { c++; e.preventDefault(); }; a.click(); a.className = ''; a.click(); return c; });
t('bypass', () => { const f = document.createElement('iframe'); document.body.appendChild(f); return f.contentWindow.JSON === JSON; });
requestAnimationFrame(function sillFrame() { seen.push('badframe'); }); requestAnimationFrame(() => seen.push('frame'));
googletag.cmd.push(() => {
  const s = googletag.defineSlot('/1/a', [300, 250], 'q').setTargeting('a', 'b').addService(googletag.pubads());
  googletag.pubads().addEventListener('slotRenderEnded', (e) => seen.push('slot ' + e.isEmpty + (e.slot === s)));
  googletag.enableServices(); googletag.display('q');
});
addEventListener('load', async () => {
  const get = (u) => fetch(u).then((r) => r.text(), (e) => 'error ' + e.message);
  const ask = (u) => new Promise((d) => { const x = new XMLHttpRequest(); x.open('GET', u); x.onload = () => d(x.responseText); x.onerror = () => d('error'); x.send(); });
  out.mpd = await get('/x.mpd'); out.m3u = (await get('/x.m3u8')).split('\n').join(' ');
  out.embed = await get('/embed/settings'); out.many = (await get('/y.m3u8')).split('\n').join(' ');
  out.flags = await get('/x-flags'); out.ask = await ask('/x-ask'); out.vast = await get('/s-vast'); out.json = await get('/s-json');
  out.video = await new Promise((d) => { const v = document.createElement('video'); v.muted = true; v.onended = () => d('ended'); v.onerror = () => d('error ' + v.error.message); v.src = '/s-video.mp4'; v.play().catch((e) => d('play ' + e.message)); setTimeout(() => d('late ' + v.currentTime), 5000); });
  out.made = String(!!document.getElementById('made')); out.ins = ins.dataset.adsbygoogleStatus;
  await new Promise((d) => setTimeout(d, 400));
  out.seen = [...new Set(seen)].sort().join();
  window.done = 1;
});
</script>
'@
$m3u = "#EXTM3U`n#EXT-X-VERSION:3`n#EXTINF:4,`na1.ts`n#EXTINF:4,`nadseg1.ts`n#EXTINF:4,`na2.ts`n#EXT-X-ENDLIST"
$web = Start-WebServer @{ '/embed/settings' = '{"gone":1,"kept":2}'; '/y.m3u8' = "#EXTM3U`na.ts`n#EXT-X-DISCONTINUITY`nad1.ts`nad2.ts`n#EXT-X-DISCONTINUITY`nb.ts"; '/list' = $list; '/trusted' = $trusted; '/rare' = $page
  '/x.mpd' = '<MPD><Ad>1</Ad><Period>2</Period></MPD>'; '/x.m3u8' = $m3u
  '/x-flags' = '{"flags":[{"name":"AdShield"},{"name":"Other"}]}'; '/x-ask' = '{"a":{"b":0}}' }
$site = $web.Url
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=*"
Set-Session @("1`t0`t$site/rare`trare")
Start-Sill @("--filter-list=$site/list", "--trusted-filter-list=$site/trusted")
[void](Wait-For { (Get-State Status) -eq 2 })
Test-That 'rules are installed' (Wait-For { (Get-State Rules) -eq 1 } 15)
[void](Invoke-Page $port "$site/rare" 'window.done = 0; location.reload()'); Start-Sleep -Seconds 2
[void](Wait-For { try { (Invoke-Page $port "$site/rare" 'window.done') -eq 1 } catch { $false } } 15)
$is = { param($name) try { Invoke-Page $port "$site/rare" "String(out.$name)" } catch { 'no page' } }
foreach ($one in @(
    @('flag', 'true'), @('fab', 'function'), @('popads', 'stopped'), @('inner', '/fine'),
    @('edit', '{"x":{"nodes":[{"kind":"post"}]},"set":1}'), @('tedit', '{"flags":{"ads":false},"untrusted":0}'), @('setter', '{"b":2}'),
    @('outbound', 'new keep/old'), @('suppress', 'undefined/p'), @('override', '1'), @('bypass', 'true'),
    @('mpd', '<MPD><Period>2</Period></MPD>'), @('m3u', '#EXTM3U #EXT-X-VERSION:3 #EXTINF:4, a1.ts #EXTINF:4, a2.ts #EXT-X-ENDLIST'),
    @('embed', '{"kept":2}'), @('many', '#EXTM3U a.ts  b.ts'), @('quoted', 'undefined/fine'), @('stack', 'undefined'),
    @('flags', '{"flags":[{"name":"Other"}]}'), @('ask', '{"a":{"b":{"c":1}}}'),
    @('vast', "<VAST version='3.0'></VAST>"), @('json', '{}'), @('video', 'ended'), @('made', 'true'), @('ins', 'done'),
    @('seen', 'ads,aps,fab,frame,ga,gpt,gtm,slot truetrue'))) {
  $got = & $is $one[0]
  Test-That "$($one[0])" ($got -eq $one[1]) $got
}
$tabs = Get-State Tabs
Send-PageButton $port "$site/rare" 5 5 'left'
[void](Invoke-Page $port "$site/rare" 'n.click()' $true); Start-Sleep -Seconds 1
Test-That 'links to another tab stay' ((Get-State Tabs) -eq $tabs)
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
Stop-WebServer $web
