<#
Coupling constraints and per-consist staff regression test (Windows).

Compiles the synthetic vehicle pak in tests/coupling-and-crew with makeobj,
stages it into the installed pakset, and runs the scenario that checks the pak
reader, the coupling pairing rule, the crew rule and the salary rule.

Run from the repository root:
  powershell -NoProfile -ExecutionPolicy Bypass -File scripts\run-coupling-and-crew-test.ps1
#>
param(
  [string]$Exe,
  [string]$Makeobj,
  [string]$DataDir,
  [string]$ObjectsName = "pak128.Britain-Ex",
  [int]$TimeoutSeconds = 180
)

$ErrorActionPreference = "Stop"
if (-not $PSScriptRoot) { Write-Output "FAIL: run via powershell -File"; exit 1 }
$repo = Split-Path -Parent $PSScriptRoot
if (-not $Exe) { $Exe = Join-Path $repo "simutrans\Simutrans-Extended-debug.exe" }
if (-not $Makeobj) { $Makeobj = Join-Path $repo "simutrans\Makeobj-Extended.exe" }
$Exe = [System.IO.Path]::GetFullPath($Exe)
$Makeobj = [System.IO.Path]::GetFullPath($Makeobj)
if ($DataDir) {
  $simutrans = [System.IO.Path]::GetFullPath($DataDir)
} else {
  $simutrans = Split-Path -Parent $Exe
}
$pakset = Join-Path $simutrans $ObjectsName
$scenarioSource = Join-Path $repo "tests\coupling-and-crew"
$fixture = Join-Path $repo "tests\empty-16x16.sve"
$work = Join-Path $repo "ai\temp\coupling-and-crew"
$imageDir = Join-Path $work "images"
$scenarioDir = Join-Path $pakset "scenario\coupling-and-crew"
$pakName = "ai-coupling-and-crew-test.pak"
$stagedPak = Join-Path $pakset $pakName
$outLog = Join-Path $work "stdout.log"
$errLog = Join-Path $work "stderr.log"
$scriptProcess = $null

$datFiles = @("loco.dat", "coach.dat", "coach2.dat", "senior.dat", "wagon.dat", "aircoach.dat", "turnable.dat", "doubleloco.dat", "distinctloco.dat", "pipe.dat")

foreach ($p in @($Exe, $Makeobj, $fixture, (Join-Path $scenarioSource "scenario.nut"))) {
  if (-not (Test-Path $p)) { Write-Output "FAIL: missing $p"; exit 1 }
}
foreach ($dat in $datFiles) {
  if (-not (Test-Path (Join-Path $scenarioSource $dat))) { Write-Output "FAIL: missing $dat"; exit 1 }
}

function Remove-StagedFiles
{
  if ($scriptProcess -ne $null -and -not $scriptProcess.HasExited) {
    Stop-Process -Id $scriptProcess.Id -Force -ErrorAction SilentlyContinue
  }
  Remove-Item $stagedPak -Force -ErrorAction SilentlyContinue
  if (Test-Path $scenarioDir) {
    Remove-Item -Recurse -Force $scenarioDir -ErrorAction SilentlyContinue
  }
}

Remove-StagedFiles
New-Item -ItemType Directory -Force -Path $imageDir, $work | Out-Null

Add-Type -AssemblyName System.Drawing
$vehicles = @(
  @{ Name = "loco";         Color = [System.Drawing.Color]::FromArgb(200, 40, 40) },
  @{ Name = "coach";        Color = [System.Drawing.Color]::FromArgb(40, 80, 200) },
  @{ Name = "coach2";       Color = [System.Drawing.Color]::FromArgb(80, 160, 220) },
  @{ Name = "senior";       Color = [System.Drawing.Color]::FromArgb(100, 180, 220) },
  @{ Name = "wagon";        Color = [System.Drawing.Color]::FromArgb(110, 90, 50) },
  @{ Name = "aircoach";     Color = [System.Drawing.Color]::FromArgb(40, 160, 90) },
  @{ Name = "turnable";     Color = [System.Drawing.Color]::FromArgb(150, 60, 170) },
  @{ Name = "doubleloco";   Color = [System.Drawing.Color]::FromArgb(220, 80, 60) },
  @{ Name = "distinctloco"; Color = [System.Drawing.Color]::FromArgb(230, 120, 50) },
  @{ Name = "pipe";         Color = [System.Drawing.Color]::FromArgb(60, 140, 160) }
)
$directions = @("E", "SE", "S", "SW", "W", "NW", "N", "NE")
foreach ($v in $vehicles) {
  foreach ($d in $directions) {
    $bitmap = New-Object System.Drawing.Bitmap 128,128
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    $graphics.Clear([System.Drawing.Color]::Transparent)
    $brush = New-Object System.Drawing.SolidBrush $v.Color
    $graphics.FillRectangle($brush, 24, 46, 80, 36)
    $wheelBrush = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::Black)
    $graphics.FillEllipse($wheelBrush, 32, 76, 16, 16)
    $graphics.FillEllipse($wheelBrush, 80, 76, 16, 16)
    $wheelBrush.Dispose()
    $brush.Dispose()
    $graphics.Dispose()
    $bitmap.Save((Join-Path $imageDir ("{0}_{1}.png" -f $v.Name, $d)), [System.Drawing.Imaging.ImageFormat]::Png)
    $bitmap.Dispose()
  }
}

foreach ($dat in $datFiles) {
  Copy-Item (Join-Path $scenarioSource $dat) $work -Force
}
Push-Location $work
try {
  & $Makeobj pak $pakName @datFiles
  if ($LASTEXITCODE -ne 0) {
    Write-Output "FAIL: makeobj failed with exit code $LASTEXITCODE"
    exit 1
  }
}
finally {
  Pop-Location
}

Copy-Item (Join-Path $work $pakName) $stagedPak -Force
New-Item -ItemType Directory -Force -Path $scenarioDir | Out-Null
Copy-Item (Join-Path $scenarioSource "scenario.nut") $scenarioDir -Force
Copy-Item $fixture (Join-Path $scenarioDir "empty-16x16.sve") -Force

Remove-Item $outLog, $errLog -Force -ErrorAction SilentlyContinue
$argLine = "-use_workdir -singleuser -objects `"$ObjectsName`" -scenario coupling-and-crew -debug 1 -nomidi -nosound -fast_forward"
$scriptProcess = Start-Process -FilePath $Exe -ArgumentList $argLine -WorkingDirectory $simutrans -PassThru -WindowStyle Minimized -RedirectStandardOutput $outLog -RedirectStandardError $errLog
[void]$scriptProcess.Handle

$result = 1
$start = Get-Date
try {
  while ($true) {
    Start-Sleep -Seconds 1
    if (Test-Path $errLog) {
      if (Select-String -Path $errLog -Pattern "CREW-TEST PASS" -Quiet) { $result = 0; break }
      if (Select-String -Path $errLog -Pattern "CREW-TEST FAILED" -Quiet) { $result = 1; break }
      if (Select-String -Path $errLog -Pattern "TEST FAILED" -Quiet) { $result = 1; break }
    }
    if ($scriptProcess.HasExited) { break }
    if (((Get-Date) - $start).TotalSeconds -gt $TimeoutSeconds) { break }
  }
}
finally {
  Remove-StagedFiles
}

if ($result -eq 0) {
  Write-Output "PASS: coupling and crew test"
  Get-Content $errLog | Select-String -Pattern "CREW-TEST"
  exit 0
}

Write-Output "FAIL: coupling and crew test"
if (Test-Path $errLog) { Get-Content $errLog -Tail 60 }
if (Test-Path $outLog) { Get-Content $outLog -Tail 60 }
exit 1
