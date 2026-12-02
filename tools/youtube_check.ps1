# Checks what the YouTube script of Sill relies on, over plain HTTP and without a browser: the page still
# gives the player its first answer in ytInitialPlayerResponse, that answer names its ads with the fields
# the script renames, and the code of the player still has the functions and the event the script uses.
# Whether a player asked for as the script asks comes without ads cannot be seen this way: YouTube
# refuses such requests from outside a browser.
# Usage: tools\youtube_check.ps1 [-Video ID]   Exit code 0 when all of it holds, 1 when YouTube changed.
param([string]$Video = 'dQw4w9WgXcQ')
$ErrorActionPreference = 'Stop'

$agent = 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36'
$known = @('adPlacements', 'adSlots', 'playerAds', 'adBreakHeartbeatParams')
$failures = 0
function Check([string]$what, [bool]$ok, [string]$detail = '') {
  '{0}  {1} {2}' -f $(if ($ok) { 'ok  ' } else { 'FAIL' }), $what, $detail
  if (-not $ok) { $script:failures++ }
}
# Agrees to nothing: the page of consent of the European Union would come instead.
$session = New-Object Microsoft.PowerShell.Commands.WebRequestSession
$session.Cookies.Add((New-Object Net.Cookie 'SOCS', 'CAI', '/', '.youtube.com'))
function Get-Text([string]$url) {
  return (Invoke-WebRequest $url -UserAgent $agent -WebSession $session -UseBasicParsing).Content
}

$page = Get-Text "https://www.youtube.com/watch?v=$Video&hl=en"
$initial = [regex]::Match($page, 'var ytInitialPlayerResponse = (\{.+?\});(?:var |</script>)').Groups[1].Value
Check 'the page gives the player its first answer' ($initial -ne '')
if ($initial) {
  $answer = $initial | ConvertFrom-Json
  Check 'and the video plays' ($answer.playabilityStatus.status -eq 'OK') $answer.playabilityStatus.status
  $keys = @($answer.PSObject.Properties.Name | Where-Object { $_ -cmatch '^(ad[A-Z]|playerAds)' })
  $unknown = @($keys | Where-Object { $known -notcontains $_ })
  Check 'its ads are in the fields the script renames' ($unknown.Count -eq 0) "(seen: $($keys -join ', '))"
  if (-not ($keys | Where-Object { $_ -ne 'adBreakHeartbeatParams' })) {
    'note  no ads in this answer, so most of their names were not seen; try another video'
  }
}

$player = [regex]::Match($page, '"jsUrl":"([^"]+base\.js)"').Groups[1].Value
Check 'the page names the code of its player' ($player -ne '') $player
if ($player) {
  $code = Get-Text "https://www.youtube.com$player"
  $missing = @('loadVideoById', 'getPlayerState', 'getCurrentTime', 'movie_player' | Where-Object { -not $code.Contains($_) })
  Check 'which still has what the script calls' ($missing.Count -eq 0) "($($missing -join ', '))"
}
$app = [regex]::Match($page, '<script id="base-js"[^>]*? src="([^"]+)"').Groups[1].Value
if ($app) {
  $code = Get-Text $(if ($app.StartsWith('http')) { $app } else { "https://www.youtube.com$app" })
  Check 'the page still says when it moved to another video' ($code.Contains('yt-navigate-finish'))
} else {
  Check 'the page names the code of its pages' $false
}

"$failures failed checks"
exit [int]($failures -ne 0)
