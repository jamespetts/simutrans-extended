<#
Large-price descriptor regression test (Windows).

Builds synthetic infrastructure and vehicle paks with costs above 2^31, checks
the appended 64-bit values in the compiled pak, stages the pak into the
installed pakset, and runs a scenario that loads the descriptors and asserts
their costs.

The test covers the 64-bit capital-price scheme:
makeobj writes the low 32 bits into the old field and the full value into the
appended 64-bit field; the engine reader must read the appended field. It covers
vehicles (including fixed and overhaul costs), ways, bridges, tunnels (including
the subsea, subbuilding, subwaterline, subway and depth sub-costs, and the subsea
and subwaterline sub-maintenances), way objects, roadsigns and piers.

The pier descriptor has no Squirrel class, so piers are covered by the
compiled-pak check only; the scenario covers the other descriptor families and,
through scenario-only hooks, the vehicle fixed and overhaul costs.

Run from the repository root:
  powershell -NoProfile -ExecutionPolicy Bypass -File scripts\run-large-price-test.ps1

The default executables are simutrans\Simutrans-Extended-debug.exe and
simutrans\Makeobj-Extended.exe. The test stages a temporary pak in the
installed pakset directory and removes it afterwards; it never modifies the
pakset source repository.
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
$scenarioSource = Join-Path $repo "tests\large-price"
$fixture = Join-Path $repo "tests\empty-16x16.sve"
$work = Join-Path $repo "ai\temp\large-price"
$imageDir = Join-Path $work "images"
$scenarioName = "large-price"
$scenarioDir = Join-Path $pakset "scenario\$scenarioName"
$pakName = "ai-large-price-test.pak"
$stagedPak = Join-Path $pakset $pakName
$outLog = Join-Path $work "stdout.log"
$errLog = Join-Path $work "stderr.log"
$scriptProcess = $null

$templateNames = @(
  "a.dat",
  "b.dat",
  "way-template.dat",
  "bridge-template.dat",
  "tunnel-template.dat",
  "wayobj-template.dat",
  "roadsign-template.dat",
  "pier-template.dat",
  "building-template.dat",
  "groundobj-template.dat",
  "scenario.nut"
)
foreach ($p in @($Exe, $Makeobj, $fixture)) {
  if (-not (Test-Path $p)) { Write-Output "FAIL: missing $p"; exit 1 }
}
foreach ($t in $templateNames) {
  $p = Join-Path $scenarioSource $t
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

function Expand-Template([string]$templateName, [string]$outputName, [hashtable]$values)
{
  $text = Get-Content (Join-Path $scenarioSource $templateName) -Raw
  foreach ($key in $values.Keys) {
    $text = $text.Replace($key, $values[$key])
  }
  Set-Content (Join-Path $work $outputName) -Value $text -Encoding ASCII
}

Remove-StagedFiles
New-Item -ItemType Directory -Force -Path $imageDir | Out-Null
Copy-Item (Join-Path $scenarioSource "a.dat") $work -Force
Copy-Item (Join-Path $scenarioSource "b.dat") $work -Force
Copy-Item (Join-Path $scenarioSource "scenario.nut") $work -Force

# The two descriptors of each type differ only in name and costs; generate
# them from one template so the image keys stay in step.
Expand-Template "way-template.dat" "way-a.dat" @{
  "@NAME@" = "AI-Large-Price-Way-A"; "@COST@" = "2147483648"; "@WAY_ONLY_COST@" = "2147483648"
}
Expand-Template "way-template.dat" "way-b.dat" @{
  "@NAME@" = "AI-Large-Price-Way-B"; "@COST@" = "7608981835"; "@WAY_ONLY_COST@" = "7608981836"
}

Expand-Template "bridge-template.dat" "bridge-a.dat" @{
  "@NAME@" = "AI-Large-Price-Bridge-A"; "@COST@" = "2147483648"
}
Expand-Template "bridge-template.dat" "bridge-b.dat" @{
  "@NAME@" = "AI-Large-Price-Bridge-B"; "@COST@" = "5000000000"
}

# Both tunnels use all four optional sub-cost groups. Tunnel A forbids
# construction beneath a building, so its appended subbuilding cost is the
# 64-bit "not allowed" sentinel. All other values, including the >UINT32_MAX
# depth-squared cost and the >UINT32_MAX sub-maintenances, exercise the
# appended 64-bit fields.
Expand-Template "tunnel-template.dat" "tunnel-a.dat" @{
  "@NAME@" = "AI-Large-Price-Tunnel-A"
  "@COST@" = "2147483648"
  "@SUBSEA@" = "3000000000"
  "@SUBSEA_MAINT@" = "5000000000"
  "@SUBWATER@" = "4000000000"
  "@SUBWATER_MAINT@" = "6000000000"
  "@SUBBUILDING@" = "forbid_subbuilding=1"
  "@SUBWAY@" = "2500000000"
  "@DEPTH@" = "2147483648"
  "@DEPTH2@" = "6000000000"
}
Expand-Template "tunnel-template.dat" "tunnel-b.dat" @{
  "@NAME@" = "AI-Large-Price-Tunnel-B"
  "@COST@" = "5000000000"
  "@SUBSEA@" = "3000000001"
  "@SUBSEA_MAINT@" = "5000000001"
  "@SUBWATER@" = "4000000001"
  "@SUBWATER_MAINT@" = "6000000001"
  "@SUBBUILDING@" = "subbuilding_cost=5000000001"
  "@SUBWAY@" = "2500000001"
  "@DEPTH@" = "2147483649"
  "@DEPTH2@" = "6000000001"
}

Expand-Template "wayobj-template.dat" "wayobj-a.dat" @{
  "@NAME@" = "AI-Large-Price-Wayobj-A"; "@COST@" = "2147483648"
}
Expand-Template "wayobj-template.dat" "wayobj-b.dat" @{
  "@NAME@" = "AI-Large-Price-Wayobj-B"; "@COST@" = "5000000000"
}

Expand-Template "roadsign-template.dat" "sign-a.dat" @{
  "@NAME@" = "AI-Large-Price-Sign-A"; "@COST@" = "2147483648"; "@UPGRADE@" = "3000000000"
}
Expand-Template "roadsign-template.dat" "sign-b.dat" @{
  "@NAME@" = "AI-Large-Price-Sign-B"; "@COST@" = "5000000000"; "@UPGRADE@" = "8000000000"
}

Expand-Template "pier-template.dat" "pier-a.dat" @{
  "@NAME@" = "AI-Large-Price-Pier-A"; "@COST@" = "2147483648"
}
Expand-Template "pier-template.dat" "pier-b.dat" @{
  "@NAME@" = "AI-Large-Price-Pier-B"; "@COST@" = "5000000000"
}

# Building C omits cost, so it exercises the reader's PRICE_MAGIC path and
# must load with the 64-bit sentinel price.
Expand-Template "building-template.dat" "building-a.dat" @{
  "@NAME@" = "AI-Large-Price-Building-A"; "@COST_LINE@" = "cost=2147483648"
}
Expand-Template "building-template.dat" "building-b.dat" @{
  "@NAME@" = "AI-Large-Price-Building-B"; "@COST_LINE@" = "cost=5000000000"
}
Expand-Template "building-template.dat" "building-c.dat" @{
  "@NAME@" = "AI-Large-Price-Building-C"; "@COST_LINE@" = ""
}

Expand-Template "groundobj-template.dat" "groundobj-a.dat" @{
  "@NAME@" = "AI-Large-Price-Groundobj-A"; "@COST@" = "2147483648"
}
Expand-Template "groundobj-template.dat" "groundobj-b.dat" @{
  "@NAME@" = "AI-Large-Price-Groundobj-B"; "@COST@" = "5000000000"
}

# makeobj crops images from a 128-pixel grid, so the test image must be at
# least one 128x128 cell. A transparent image is enough; the test never draws
# the objects.
Add-Type -AssemblyName System.Drawing
$bitmap = New-Object System.Drawing.Bitmap 128,128
$bitmap.Save((Join-Path $imageDir "test.png"), [System.Drawing.Imaging.ImageFormat]::Png)
$bitmap.Dispose()

Push-Location $work
try {
  & $Makeobj pak test.pak a.dat b.dat way-a.dat way-b.dat `
    bridge-a.dat bridge-b.dat tunnel-a.dat tunnel-b.dat `
    wayobj-a.dat wayobj-b.dat sign-a.dat sign-b.dat pier-a.dat pier-b.dat `
    building-a.dat building-b.dat building-c.dat groundobj-a.dat groundobj-b.dat
  if ($LASTEXITCODE -ne 0) {
    Write-Output "FAIL: makeobj failed with exit code $LASTEXITCODE"
    exit 1
  }
}
finally {
  Pop-Location
}

$pakPath = Join-Path $work "test.pak"
$bytes = [System.IO.File]::ReadAllBytes($pakPath)

# Walk the flat sequence of pak nodes. Each header is 8 bytes (4-byte type,
# 2-byte child count, 2-byte data size) followed by the data; a data size of
# 0xFFFF means a 12-byte header with the real size in the following 4 bytes.
function Get-Nodes([string]$nodeType)
{
  $nodes = @()
  # The file starts with a text preamble ending in 0x1A followed by a
  # 4-byte compiler version code. The first node header follows.
  $pos = [Array]::IndexOf($bytes, [byte]0x1A) + 1 + 4
  while ($pos + 8 -le $bytes.Length) {
    $type = [System.Text.Encoding]::ASCII.GetString($bytes, $pos, 4)
    $size = [BitConverter]::ToUInt16($bytes, $pos + 6)
    $header = 8
    if ($size -eq 0xFFFF) {
      $size = [BitConverter]::ToInt32($bytes, $pos + 8)
      $header = 12
    }
    if ($type -eq $nodeType) {
      $nodes += @{ data = $pos + $header; size = $size }
    }
    $pos += $header + $size
  }
  return $nodes
}

# Check that each node's last (8 * values) data bytes, before any trailing
# bytes, equal the expected 64-bit values in order. This is the appended
# 64-bit tail.
function Test-NodeTail([string]$nodeType, [array]$expected, [int]$trailing = 0)
{
  $nodes = @(Get-Nodes $nodeType)
  if ($nodes.Count -ne $expected.Count) {
    throw "expected $($expected.Count) $nodeType nodes, found $($nodes.Count)"
  }
  for ($i = 0; $i -lt $expected.Count; $i++) {
    $values = @($expected[$i])
    $tailBytes = $values.Count * 8
    if ($nodes[$i].size -lt ($tailBytes + $trailing)) {
      throw "$nodeType node $i is too short for $($values.Count) appended values"
    }
    $base = $nodes[$i].data + $nodes[$i].size - $tailBytes - $trailing
    for ($k = 0; $k -lt $values.Count; $k++) {
      $actual = [BitConverter]::ToUInt64($bytes, $base + ($k * 8))
      if ($actual -ne $values[$k]) {
        throw "$nodeType node $i value $k is $actual, expected $($values[$k])"
      }
    }
  }
}

try {
  Test-NodeTail -nodeType "VHCL" -expected @(
    @([uint64]2147483648, [uint64]2147483648, [uint64]2147483649,
      [uint64]2147483650, [uint64]2147483651),
    @([uint64]7608981835, [uint64]7608981836, [uint64]5000000000,
      [uint64]5000000001, [uint64]6000000000)
  ) -trailing 2
  Test-NodeTail "WAY" @(
    @([uint64]2147483648, [uint64]2147483648),
    @([uint64]7608981835, [uint64]7608981836)
  )
  Test-NodeTail "BRDG" @(
    @([uint64]2147483648),
    @([uint64]5000000000)
  )
  Test-NodeTail "TUNL" @(
    @([uint64]2147483648, [uint64]3000000000, [uint64]::MaxValue,
      [uint64]4000000000, [uint64]2500000000, [uint64]2147483648, [uint64]6000000000,
      [uint64]5000000000, [uint64]6000000000),
    @([uint64]5000000000, [uint64]3000000001, [uint64]5000000001,
      [uint64]4000000001, [uint64]2500000001, [uint64]2147483649, [uint64]6000000001,
      [uint64]5000000001, [uint64]6000000001)
  )
  Test-NodeTail "WYOB" @(
    @([uint64]2147483648),
    @([uint64]5000000000)
  )
  Test-NodeTail "SIGN" @(
    @([uint64]214748364800, [uint64]300000000000),
    @([uint64]500000000000, [uint64]800000000000)
  )
  Test-NodeTail "PIER" @(
    @([uint64]2147483648),
    @([uint64]5000000000)
  )
  Test-NodeTail "BUIL" @(
    @([uint64]2147483648),
    @([uint64]5000000000),
    @([uint64]9223372036854775807)
  )
  Test-NodeTail "GOBJ" @(
    @([uint64]2147483648),
    @([uint64]5000000000)
  )
}
catch {
  Write-Output "FAIL: $($_.Exception.Message)"
  exit 1
}
Write-Output "PASS: makeobj wrote the expected 64-bit cost fields"

Copy-Item $pakPath $stagedPak -Force
New-Item -ItemType Directory -Force -Path $scenarioDir | Out-Null
Copy-Item (Join-Path $scenarioSource "scenario.nut") $scenarioDir -Force
Copy-Item $fixture (Join-Path $scenarioDir "empty-16x16.sve") -Force
Remove-Item $outLog, $errLog -Force -ErrorAction SilentlyContinue

$argLine = "-use_workdir -singleuser -objects `"$ObjectsName`" -lang en -scenario $scenarioName -debug 1 -nomidi -nosound -fast_forward"
$scriptProcess = Start-Process -FilePath $Exe -ArgumentList $argLine -WorkingDirectory $simutrans -PassThru -WindowStyle Minimized -RedirectStandardOutput $outLog -RedirectStandardError $errLog

$result = 1
$start = Get-Date
while ($true) {
  Start-Sleep -Seconds 1
  if (Test-Path $errLog) {
    if (Select-String -Path $errLog -Pattern "LARGE-PRICE PASS" -Quiet) { $result = 0; break }
    if (Select-String -Path $errLog -Pattern "LARGE-PRICE FAILED" -Quiet) { $result = 1; break }
    if (Select-String -Path $errLog -Pattern "TEST FAILED" -Quiet) { $result = 1; break }
  }
  if ($scriptProcess.HasExited) { break }
  if (((Get-Date) - $start).TotalSeconds -ge $TimeoutSeconds) { Write-Output "FAIL: timed out"; break }
}

if (Test-Path $errLog) {
  Select-String -Path $errLog -Pattern "LARGE-PRICE" | ForEach-Object { $_.Line }
}
Remove-StagedFiles
if ($result -eq 0) { Write-Output "PASS: large-price descriptor regression test"; exit 0 }
Write-Output "FAIL: large-price descriptor regression test (see $errLog)"
exit 1
