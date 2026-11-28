<#
Distance-scale descriptor regression test (Windows).

Stages tests\scale-change into the pakset's scenario directory, runs the
scenario, and reports PASS only when the scenario prints "SCALE-CHANGE PASS".
The scenario changes a live world from 125 m/tile to 120 m/tile and back, and
asserts that the way descriptor prices and maintenance follow the settings in
both directions. It then builds one kilometre of wssri and asserts that the
player's monthly maintenance accumulator equals the descriptor's per-kilometre
figure.

Run from the repository root:
  powershell -NoProfile -ExecutionPolicy Bypass -File scripts\run-scale-change-test.ps1

The default executable is simutrans\Simutrans-Extended-debug.exe. The scenario
needs a Debug or Profile build (the test hooks are compiled into all builds, but
the debug level 1 output is what the runner reads).
#>
param(
  [string]$Exe,
  [string]$ObjectsName = "pak128.Britain-Ex",
  [int]$TimeoutSeconds = 180
)

$ErrorActionPreference = "Stop"
if (-not $PSScriptRoot) { Write-Output "FAIL: run via powershell -File"; exit 1 }
$repo = Split-Path -Parent $PSScriptRoot
if (-not $Exe) { $Exe = Join-Path $repo "simutrans\Simutrans-Extended-debug.exe" }
$Exe = [System.IO.Path]::GetFullPath($Exe)
$simutrans = Split-Path -Parent $Exe
$scenarioSource = Join-Path $repo "tests\scale-change"
$fixture = Join-Path $repo "tests\empty-16x16.sve"
$scenarioDir = Join-Path $simutrans "$ObjectsName\scenario\scale-change"
$logDir = Join-Path $repo "ai\temp\scale-change"
$outLog = Join-Path $logDir "stdout.log"
$errLog = Join-Path $logDir "stderr.log"

foreach ($p in @($Exe, (Join-Path $scenarioSource "scenario.nut"), $fixture)) {
  if (-not (Test-Path $p)) { Write-Output "FAIL: missing $p"; exit 1 }
}
if (-not (Test-Path $scenarioDir)) { New-Item -ItemType Directory -Path $scenarioDir -Force | Out-Null }
if (-not (Test-Path $logDir)) { New-Item -ItemType Directory -Path $logDir -Force | Out-Null }
Copy-Item (Join-Path $scenarioSource "scenario.nut") $scenarioDir -Force
Copy-Item $fixture (Join-Path $scenarioDir "empty-16x16.sve") -Force
Remove-Item $outLog, $errLog -Force -ErrorAction SilentlyContinue

$argLine = "-use_workdir -singleuser -objects `"$ObjectsName`" -scenario scale-change -debug 1 -nomidi -nosound -fast_forward"
$p = Start-Process -FilePath $Exe -ArgumentList $argLine -WorkingDirectory $simutrans -PassThru -WindowStyle Minimized -RedirectStandardOutput $outLog -RedirectStandardError $errLog
[void]$p.Handle

$result = 1
$start = Get-Date
while ($true) {
  Start-Sleep -Seconds 1
  if (Test-Path $errLog) {
    if (Select-String -Path $errLog -Pattern "SCALE-CHANGE PASS" -Quiet) { $result = 0; break }
    if (Select-String -Path $errLog -Pattern "SCALE-CHANGE FAILED" -Quiet) { $result = 1; break }
    if (Select-String -Path $errLog -Pattern "TEST FAILED" -Quiet) { $result = 1; break }
  }
  if ($p.HasExited) { break }
  if (((Get-Date) - $start).TotalSeconds -ge $TimeoutSeconds) { Write-Output "FAIL: timed out"; break }
}

if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
if (Test-Path $errLog) {
  Select-String -Path $errLog -Pattern "SCALE-CHANGE" | ForEach-Object { $_.Line }
}
Remove-Item -Recurse -Force $scenarioDir -ErrorAction SilentlyContinue
if ($result -eq 0) { Write-Output "PASS: distance-scale descriptor regression test"; exit 0 }
Write-Output "FAIL: distance-scale descriptor regression test (see $errLog)"
exit 1
