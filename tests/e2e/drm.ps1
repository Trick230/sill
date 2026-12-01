# Protected video: what the engine offers, and a stream with Widevine that plays. Run by run.ps1 -Only drm,
# with its helpers. Needs the internet (a public test stream and its player).

'protected video'
if (-not $process.HasExited) { [void](Stop-Sill); [void](Wait-For { (Get-Engine).Count -eq 0 }) }
$page = @'
<title>drm</title><video id=v muted autoplay width=320></video>
<script src="https://cdnjs.cloudflare.com/ajax/libs/shaka-player/4.11.7/shaka-player.compiled.js"></script>
<script>
window.state = 'start';
(async () => {
  try {
    const player = new shaka.Player();
    await player.attach(v);
    player.configure({ drm: { servers: { 'com.widevine.alpha': 'https://cwip-shaka-proxy.appspot.com/no_auth' } } });
    player.addEventListener('error', e => window.state = 'error ' + e.detail.code);
    await player.load('https://storage.googleapis.com/shaka-demo-assets/angel-one-widevine/dash.mpd');
    window.state = 'loaded'; v.play();
  } catch (e) { window.state = 'error ' + (e.code || e.message); }
})();
</script>
'@
$web = Start-WebServer @{ '/drm' = $page }
$site = $web.Url
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=*"
Set-Session @("1`t0`t$site/drm`tdrm")
Start-Sill @()
[void](Wait-For { (Get-State Status) -eq 2 })
function Await([string]$script) {
  (Invoke-Protocol $port "$site/drm" 'Runtime.evaluate' @{ expression = $script; awaitPromise = $true; returnByValue = $true }).result.result.value
}
$config = '[{initDataTypes:["cenc"],videoCapabilities:[{contentType:"video/mp4; codecs=\"avc1.42E01E\""}]}]'
$offered = @('com.widevine.alpha', 'com.microsoft.playready' | Where-Object {
  (Await "navigator.requestMediaKeySystemAccess('$_', $config).then(() => true, () => false)") -eq $true })
Test-That 'Widevine and PlayReady are offered' ($offered.Count -eq 2) ($offered -join ', ')
$state = { Invoke-Page $port "$site/drm" '`${window.state} ${v.currentTime.toFixed(1)} ${!!v.mediaKeys}`' }
$playing = { (& $state) -match '^loaded (\d+)\.\d true$' -and [double]$Matches[1] -ge 3 }
Test-That 'a stream with Widevine plays, with the blocker on' (Wait-For $playing 30) (& $state)
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
Stop-WebServer $web
