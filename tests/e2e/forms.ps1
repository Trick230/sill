# Addresses and cards: kept in the settings, offered in forms, and filled where they belong. Run by
# run.ps1 -Only forms, with its helpers.

'addresses and cards'
if (-not $process.HasExited) {
  Test-That 'clean exit' (Stop-Sill)
  [void](Wait-For { (Get-Engine).Count -eq 0 })
}
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$A = [System.Windows.Automation.AutomationElement]
function Get-Parts([IntPtr]$window) {
  return @($A::FromHandle($window).FindAll([System.Windows.Automation.TreeScope]::Children, [System.Windows.Automation.Condition]::TrueCondition))
}
function Invoke-Named([IntPtr]$window, [string]$name, [string]$help = '') {
  $part = Get-Parts $window | Where-Object { $_.Current.Name -eq $name -and (-not $help -or $_.Current.HelpText -eq $help) } | Select-Object -First 1
  if (-not $part) { throw "no part $name $help" }
  $part.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
}
function Get-Window([string]$class) {
  $h = [IntPtr]::Zero
  while (($h = [Native]::FindWindowExW([IntPtr]::Zero, $h, $class, [NullString]::Value)) -ne [IntPtr]::Zero) {
    $owner = 0; [void][Native]::GetWindowThreadProcessId($h, [ref]$owner)
    if ($owner -eq $process.Id) { return $h }
  }
}
# Writes the fields of the dialog, in order, and saves.
function Save-Entry([string]$help, [string[]]$texts) {
  Invoke-Named $hwnd 'Add' $help
  [void](Wait-For { (Get-State Dialog) -eq 1 } 3); Start-Sleep -Milliseconds 800
  $dialog = Get-Window 'SillDialog'
  $fields = @(); $h = [IntPtr]::Zero
  while (($h = [Native]::FindWindowExW($dialog, $h, 'Edit', [NullString]::Value)) -ne [IntPtr]::Zero) { $fields += $h }
  if ($fields.Count -ne $texts.Count) { throw "the dialog has $($fields.Count) fields" }
  for ($i = 0; $i -lt $texts.Count; $i++) { [void][Native]::SendMessageW($fields[$i], 0xC, [IntPtr]::Zero, $texts[$i]) }
  Invoke-Named $dialog 'Save'
  [void](Wait-For { (Get-State Dialog) -eq 0 } 3)
}
function Choose-First {
  [void][Native]::PostMessageW((Get-Window 'SillMenu'), 0x100, [IntPtr]40, [IntPtr]::Zero)
  [void][Native]::PostMessageW((Get-Window 'SillMenu'), 0x100, [IntPtr]13, [IntPtr]::Zero)
}
$field = 'style="display:block;width:200px;height:30px;box-sizing:border-box"'
$shop = "<title>shop</title><body style=`"margin:0`"><form><input id=n autocomplete=name $field><input id=s autocomplete=`"shipping street-address`" $field>" +
  "<input id=z name=zip $field><select id=c autocomplete=country $field><option value=ES>Spain<option value=PT>Portugal</select>" +
  "<input id=h autocomplete=tel style=`"display:none`"><input id=o autocomplete=address-level2 value=kept $field disabled></form>"
$pay = "<title>pay</title><body style=`"margin:0`"><form><input id=n autocomplete=cc-number $field><input id=e autocomplete=cc-exp $field>" +
  "<input id=v autocomplete=cc-csc $field><input id=a autocomplete=cc-name $field></form>"
$search = "<title>search</title><body style=`"margin:0`"><form><input id=n name=address $field></form>"
# Fields the user does not see, and one already written.
$trap = "<title>trap</title><body style=`"margin:0`"><form><input id=n autocomplete=name $field><input id=s autocomplete=street-address $field value=mine>" +
  "<input id=z autocomplete=postal-code $field><div style=`"opacity:0`"><input id=t autocomplete=tel $field></div>" +
  "<input id=f autocomplete=email style=`"position:absolute;left:-9999px`"><input id=y autocomplete=address-level2 style=`"width:1px;height:1px;padding:0;border:0`">" +
  "<div style=`"position:relative`"><input id=k autocomplete=country-name $field><div style=`"position:absolute;inset:0;background:#fff`">over</div></div></form>"
# A page that moves the field under the pointer, and one that clicks it itself.
$move = "<title>move</title><body style=`"margin:0`"><form><input id=n autocomplete=name $field><input id=s autocomplete=street-address $field></form>" +
  "<script>n.addEventListener('mousedown', () => document.forms[0].style.marginTop = '5px')</script>"
$click = "<title>click</title><body style=`"margin:0`"><button id=b $field>b</button><form><label id=l for=n>x</label><input id=n autocomplete=name $field><input id=s autocomplete=street-address $field></form>" +
  "<script>b.onclick = () => l.click()</script>"
$web = Start-WebServer @{ '/shop' = $shop; '/pay' = $pay; '/search' = $search; '/trap' = $trap; '/move' = $move; '/click' = $click }
$site = $web.Url
$port = Get-Random -Minimum 20000 -Maximum 40000
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = "--remote-debugging-port=$port --remote-allow-origins=*"
Set-Session @("1`t0`t$site/shop`tshop")
Start-Sill
function Open-Page([string]$path) {
  Send-Command $cmd.SelectTab; [void](Wait-For { (Get-State Status) -eq 2 } 5)
  [void](Invoke-Page $port "$site/" "void (location.href = '$path')" $true)
  [void](Wait-For { try { (Invoke-Page $port "$site$path" 'document.readyState') -eq 'complete' } catch { $false } } 8)
  Start-Sleep -Seconds 1
}
[void](Wait-For { (Get-State Status) -eq 2 }); Start-Sleep -Seconds 2
Send-PageButton $port "$site/shop" 50 15 'left'; Start-Sleep -Seconds 1
Test-That 'nothing is offered while none is kept' ((Get-State Menu) -eq 0)

Send-Command $cmd.Settings; [void](Wait-For { (Get-State Status) -eq 5 } 3); Start-Sleep -Milliseconds 400
Invoke-Named $hwnd 'Addresses and cards'; Start-Sleep -Milliseconds 400
Save-Entry 'Addresses' @('Ana Reis', 'Rua A, 1', '1000-001', 'Lisboa', '', 'Portugal', 'a@b.test', '912')
Save-Entry 'Cards' @('Ana Reis', '4242 4242 4242 4241', '03/31')
Test-That 'a card with a wrong number is not kept' (@(Get-Parts $hwnd | Where-Object { $_.Current.Name -like 'Card ending*' }).Count -eq 0)
Save-Entry 'Cards' @('Ana Reis', '4242 4242 4242 4242', '03/31')
Test-That 'both are in the settings' (Wait-For { $n = @(Get-Parts $hwnd | ForEach-Object { $_.Current.Name }); ($n -contains 'Card ending in 4242') -and ($n -contains 'Ana Reis, Rua A, 1') } 3)
$raw = { $b = [IO.File]::ReadAllBytes("$data\forms.bin"); [Text.Encoding]::UTF8.GetString($b) + [Text.Encoding]::Unicode.GetString($b) }
Test-That 'and out of sight in the file' ((Test-Path "$data\forms.bin") -and -not (& $raw).Contains('4242') -and -not (& $raw).Contains('Reis') -and -not (Test-Path "$data\forms.bin.bak"))

Open-Page '/shop'
Send-PageButton $port "$site/shop" 50 15 'left'
Test-That 'an address is offered' (Wait-For { (Get-State Menu) -eq 1 } 4)
Choose-First
$got = { Invoke-Page $port "$site/shop" '[n.value, s.value, z.value, c.value, h.value, o.value].join("|")' }
Test-That 'and filled, not in what is hidden or disabled' (Wait-For { (& $got) -eq 'Ana Reis|Rua A, 1|1000-001|PT||kept' } 4) (& $got)

Open-Page '/search'
Send-PageButton $port "$site/search" 50 15 'left'; Start-Sleep -Seconds 1
Test-That 'a field that stands alone is left' ((Get-State Menu) -eq 0)

Open-Page '/trap'
Send-PageButton $port "$site/trap" 50 15 'left'
[void](Wait-For { (Get-State Menu) -eq 1 } 4); Choose-First
$got = { Invoke-Page $port "$site/trap" '[n.value, s.value, z.value, t.value, f.value, y.value, k.value].join("|")' }
Test-That 'only what is in sight is filled, and what was written stays' (Wait-For { (& $got) -eq 'Ana Reis|mine|1000-001||||' } 4) (& $got)
foreach ($path in '/move', '/click') {
  Open-Page $path
  Send-PageButton $port "$site$path" 50 15 'left'; Start-Sleep -Seconds 1
  Test-That "nothing is offered on $path" ((Get-State Menu) -eq 0)
}

Open-Page '/pay'
$card = { Invoke-Page $port "$site/pay" '[n.value, e.value, v.value, a.value].join("|")' }
foreach ($answer in 'refused', 'none', 'given') {
  [IO.File]::WriteAllText("$data\consent.txt", $answer)
  Send-PageButton $port "$site/pay" 50 15 'left'
  Test-That "a card is offered ($answer)" (Wait-For { (Get-State Menu) -eq 1 } 4)
  Choose-First; Start-Sleep -Seconds 1
  if ($answer -eq 'given') {
    Test-That 'and filled once Windows Hello agrees, without its code' (Wait-For { (& $card) -eq '4242424242424242|03/31||Ana Reis' } 4) (& $card)
  } else {
    Test-That "and not filled: $answer" ((& $card) -eq '|||') (& $card)
  }
  if ((Get-State Dialog) -eq 1) {
    Start-Sleep -Milliseconds 500
    [void][Native]::PostMessageW((Get-Window 'SillDialog'), 0x100, [IntPtr]27, [IntPtr]::Zero)
    [void](Wait-For { (Get-State Dialog) -eq 0 } 3)
  }
}
Test-That 'clean exit' (Stop-Sill)
Start-Sill; Send-Command $cmd.Settings; Start-Sleep -Milliseconds 800
Invoke-Named $hwnd 'Addresses and cards'; Start-Sleep -Milliseconds 400
Invoke-Named $hwnd 'Remove' 'Card ending in 4242'
Test-That 'they stay after a restart, and one is removed' (Wait-For { $n = @(Get-Parts $hwnd | ForEach-Object { $_.Current.Name }); -not ($n -contains 'Card ending in 4242') -and ($n -contains 'Ana Reis, Rua A, 1') } 3)
Remove-Item Env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS
Stop-WebServer $web
