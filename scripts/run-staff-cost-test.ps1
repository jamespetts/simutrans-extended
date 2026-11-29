<#
Building staff cost regression test (Windows).

Builds a synthetic building pak with staff[0]=2 and staff_hundredths[1]=50,
stages it into the installed pakset, and runs a scenario that checks the
descriptor reader and the player's building staff accumulator through a build
and remove cycle.

Run from the repository root:
  powershell -NoProfile -ExecutionPolicy Bypass -File scripts\run-staff-cost-test.ps1
#>
param(
  [string]$Exe,
  [string]$Makeobj,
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
$simutrans = Split-Path -Parent $Exe
$pakset = Join-Path $simutrans $ObjectsName
$scenarioSource = Join-Path $repo "tests\staff-costs"
$fixture = Join-Path $repo "tests\empty-16x16.sve"
$work = Join-Path $repo "ai\temp\staff-costs"
$imageDir = Join-Path $work "images"
$scenarioDir = Join-Path $pakset "scenario\staff-costs"
$pakName = "ai-staff-cost-test.pak"
$stagedPak = Join-Path $pakset $pakName
$outLog = Join-Path $work "stdout.log"
$errLog = Join-Path $work "stderr.log"
$scriptProcess = $null

foreach ($p in @($Exe, $Makeobj, $fixture, (Join-Path $scenarioSource "building.dat"), (Join-Path $scenarioSource "scenario.nut"))) {
  if (-not (Test-Path $p)) { Write-Output "FAIL: missing $p"; exit 1 }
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
New-Item -ItemType Directory -Force -Path $imageDir | Out-Null
New-Item -ItemType Directory -Force -Path $work | Out-Null

Add-Type -AssemblyName System.Drawing
$bitmap = New-Object System.Drawing.Bitmap 128,128
$graphics = [System.Drawing.Graphics]::FromImage($bitmap)
$graphics.Clear([System.Drawing.Color]::Green)
$graphics.Dispose()
$bitmap.Save((Join-Path $imageDir "test.png"), [System.Drawing.Imaging.ImageFormat]::Png)
$bitmap.Dispose()

Copy-Item (Join-Path $scenarioSource "building.dat") $work -Force
Copy-Item (Join-Path $scenarioSource "building-multi.dat") $work -Force
Push-Location $work
try {
  & $Makeobj pak $pakName building.dat building-multi.dat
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
$argLine = "-use_workdir -singleuser -objects `"$ObjectsName`" -scenario staff-costs -debug 1 -nomidi -nosound -fast_forward"
$scriptProcess = Start-Process -FilePath $Exe -ArgumentList $argLine -WorkingDirectory $simutrans -PassThru -WindowStyle Minimized -RedirectStandardOutput $outLog -RedirectStandardError $errLog
[void]$scriptProcess.Handle

$result = 1
$start = Get-Date
try {
  while ($true) {
    Start-Sleep -Seconds 1
    if (Test-Path $errLog) {
      if (Select-String -Path $errLog -Pattern "STAFF-COST PASS" -Quiet) { $result = 0; break }
      if (Select-String -Path $errLog -Pattern "STAFF-COST FAILED" -Quiet) { $result = 1; break }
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
  Write-Output "PASS: building staff cost test"
  Get-Content $errLog | Select-String -Pattern "STAFF-COST"
  exit 0
}

Write-Output "FAIL: building staff cost test"
if (Test-Path $errLog) { Get-Content $errLog -Tail 40 }
if (Test-Path $outLog) { Get-Content $outLog -Tail 40 }
exit 1
