# Updates a really installed Companion, the way a user does. Changes this PC's
# installation, so it is meant for the build machine:
#   test-update.ps1 -Setup Ablaut-Companion-Setup.exe -Shots <folder>
param([Parameter(Mandatory)][string]$Setup, [Parameter(Mandatory)][string]$Shots)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Windows.Forms, System.Drawing
New-Item -ItemType Directory -Force $Shots | Out-Null
$exe = "$env:ProgramFiles\Ablaut Companion\Ablaut Companion.exe"
$key = "HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{9E4D2B7C-3A61-4F0E-B8D5-71C6A2E94F18}_is1"

function Wait-For([string]$what, [int]$seconds, [scriptblock]$test) {
  $end = (Get-Date).AddSeconds($seconds)
  while ((Get-Date) -lt $end) {
    $found = & $test
    if ($found) { Write-Host "ok: $what"; return $found }
    Start-Sleep -Milliseconds 500
  }
  Save-Screen "failed"
  Get-Process | Where-Object { $_.Name -match "Ablaut|Setup" } | Format-Table Id, Name, MainWindowTitle | Out-Host
  throw "Timed out: $what"
}
function Save-Screen([string]$name) {
  $b = [System.Windows.Forms.SystemInformation]::VirtualScreen
  $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
  [System.Drawing.Graphics]::FromImage($bmp).CopyFromScreen($b.Location, [System.Drawing.Point]::Empty, $b.Size)
  $bmp.Save((Join-Path $Shots "$name.png"))
}
function Companion { Get-CimInstance Win32_Process -Filter "Name='Ablaut Companion.exe'" }
function Installed { (Get-ItemProperty $key -ErrorAction SilentlyContinue).DisplayVersion }
function Find-Button([uint32]$id, [string]$pattern) {
  $mine = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty, [int]$id)
  $buttons = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::Button)
  foreach ($w in [System.Windows.Automation.AutomationElement]::RootElement.FindAll("Children", $mine)) {
    foreach ($b in $w.FindAll("Descendants", $buttons)) { if ($b.Current.Name -like $pattern) { return $b } }
  }
}
function Press($button) { $button.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke() }
function Install-This { Start-Process $Setup "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART" -Wait }

$latest = (Invoke-RestMethod "https://api.github.com/repos/ablaut-live/ablaut-companion/releases/latest" -Headers $(
  if ($env:GH_TOKEN) { @{ Authorization = "Bearer $env:GH_TOKEN" } } else { @{} })).tag_name.TrimStart("v")

# 1. In the app: find the latest release, download it, check it, install it.
Install-This
$built = Installed
Write-Host "Built $built, latest release $latest"
Start-Process $exe "--update-from 0.0.1"
$app = Wait-For "the app runs" 30 { Companion }
$button = Wait-For "the app offers $latest" 60 { Find-Button $app.ProcessId "Update to $latest" }
Save-Screen "1-offered"
Press $button
$button = Wait-For "it asks first" 10 { Find-Button $app.ProcessId "Update now" }
Save-Screen "2-asks"
Press $button
Wait-For "$latest is installed" 120 { (Installed) -eq $latest } | Out-Null
Wait-For "the old app closed" 30 { -not (Get-Process -Id $app.ProcessId -ErrorAction SilentlyContinue) } | Out-Null
Get-Process "Ablaut Companion" -ErrorAction SilentlyContinue | Stop-Process -Force
Wait-For "setup finished" 60 { -not (Get-Process "Ablaut-Companion-Setup*" -ErrorAction SilentlyContinue) } | Out-Null

# 2. This build's own installer, run as the updater runs it: closes the app,
# opens it again, and leaves "Start with Windows" alone.
Install-This
Start-Process $exe
$app = Wait-For "the app runs again" 30 { Companion }
Start-Sleep 5
Start-Process $Setup '/SILENT /SP- /NORESTART /CLOSEAPPLICATIONS /MERGETASKS="!autostart" /UPDATE=1 /RECONNECT=1'
$new = Wait-For "the new app opened" 120 { Companion | Where-Object { $_.ProcessId -ne $app.ProcessId } }
if (Get-Process -Id $app.ProcessId -ErrorAction SilentlyContinue) { throw "The old app is still running" }
if ($new.CommandLine -notlike "*--reconnect*") { throw "It would not connect again: $($new.CommandLine)" }
Start-Sleep 5
if (-not (Companion)) { throw "The new app did not stay open" }
Save-Screen "3-updated"
Write-Host "ok: updated and reopened"
