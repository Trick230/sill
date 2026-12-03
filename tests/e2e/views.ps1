# Other ways to see a page, from the card of its site: its video floating over the other windows, and
# only the text of its article. Run by run.ps1 -Only views, with its helpers.

'floating video'
if (-not $process.HasExited) {
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
}
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$A = [System.Windows.Automation.AutomationElement]
function Get-Inside([IntPtr]$window) {
  return @($A::FromHandle($window).FindAll([System.Windows.Automation.TreeScope]::Children, [System.Windows.Automation.Condition]::TrueCondition))
}
function Invoke-Named([IntPtr]$window, [string]$name) {
  $part = Get-Inside $window | Where-Object { $_.Current.Name -eq $name } | Select-Object -First 1
  $part.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
}
function Get-Owned([string]$class) {
  $h = [IntPtr]::Zero
  while (($h = [Native]::FindWindowExW([IntPtr]::Zero, $h, $class, [NullString]::Value)) -ne [IntPtr]::Zero) {
    $owner = 0; [void][Native]::GetWindowThreadProcessId($h, [ref]$owner)
    if ($owner -eq $process.Id) { return $h }
  }
}
# A video made by the page itself, as no file is needed then.
$page = '<title>video</title><canvas id=c width=64 height=48></canvas><video id=v muted autoplay playsinline width=320 height=240></video>' +
  '<script>const c = document.getElementById("c"), x = c.getContext("2d"); setInterval(() => { x.fillStyle = "#" + Math.floor(Math.random() * 4095).toString(16).padStart(3, "0"); x.fillRect(0, 0, 64, 48) }, 50);' +
  ' document.getElementById("v").srcObject = c.captureStream(20);</script>'
$web = Start-WebServer @{ '/video' = $page }
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=*"
Set-Session @("1`t0`t$($web.Url)/video`tvideo")
Start-Sill @('--no-blocking')
[void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 2
$floating = { try { Invoke-Page $port "$($web.Url)/video" 'String(!!document.pictureInPictureElement)' } catch { '' } }
foreach ($want in 'true', 'false') {
  Invoke-Named $hwnd 'Site settings'
  [void](Wait-For { (Get-State Popover) -eq 1 } 3); Start-Sleep -Milliseconds 300
  Invoke-Named (Get-Owned 'SillPopover') 'Floating video'
  Test-That "the video floats: $want" (Wait-For { (& $floating) -eq $want } 4) (& $floating)
}

'reading view'
$article = '<title>story</title><nav>menu one two three</nav><div class=side><p>An advert here.</p></div><article><h1>The story</h1>' +
  '<p>First paragraph of the story, long enough to count as text.</p><script>window.ran = 1</script><p>Second paragraph, with more of it.</p></article>'
Stop-WebServer $web
$web = Start-WebServer @{ '/story' = $article }
Test-That 'clean exit' (Stop-Sill)
[void](Wait-For { (Get-Engine).Count -eq 0 })
Set-Session @("1`t0`t$($web.Url)/story`tstory")
Start-Sill @('--no-blocking')
[void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 1
$reading = { try { Invoke-Page $port "$($web.Url)/story" 'String(document.getElementById("sill-reading")?.dataset.paragraphs ?? "none")' } catch { '' } }
foreach ($want in '2', 'none') {
  Invoke-Named $hwnd 'Site settings'
  [void](Wait-For { (Get-State Popover) -eq 1 } 3); Start-Sleep -Milliseconds 300
  Invoke-Named (Get-Owned 'SillPopover') 'Reading view'
  Test-That "the reading view is there: $want" (Wait-For { (& $reading) -eq $want } 4) (& $reading)
}

'side panel'
# Of a page of the site, as an extension with one cannot be added in the tests: the docking is the same.
$width = { try { [int](Invoke-Page $port "$($web.Url)/story" 'innerWidth') } catch { 0 } }
$before = & $width
[void](Get-State ToggleSidePanel)
Test-That 'a side panel opens at the right of the pages' (Wait-For { (Get-State SidePanel) -eq 1 } 3)
$views = { @(Invoke-RestMethod "http://127.0.0.1:$port/json/list" | ForEach-Object { $_ } | Where-Object { $_.type -eq 'page' -and $_.url -like '*/side-panel' }).Count }
Test-That 'with its page in it' (Wait-For { (& $views) -eq 1 } 5) "($(& $views))"
Test-That 'and the pages make room for it' (Wait-For { $before - (& $width) -ge 350 } 3) "($before -> $(& $width))"
[void](Get-State ToggleSidePanel)
Test-That 'and it closes again' (Wait-For { (Get-State SidePanel) -eq 0 -and (& $width) -eq $before } 3) "($(& $width))"
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
Stop-WebServer $web
