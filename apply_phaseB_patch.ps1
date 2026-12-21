$ErrorActionPreference = 'Stop'
$projectRoot = (Get-Location).Path
if (-not (Test-Path -LiteralPath (Join-Path $projectRoot 'CMakeLists.txt'))) {
  $candidateRoot = Split-Path -Parent $PSScriptRoot
  if (Test-Path -LiteralPath (Join-Path $candidateRoot 'CMakeLists.txt')) { $projectRoot = $candidateRoot }
}
$patchRoot = Join-Path $PSScriptRoot 'phaseB_patch'
$files = @(
  'src\telemetry.cpp',
  'src\telemetry.hpp',
  'src\main.cpp',
  'web\app.js',
  'web\vfx.js'
)
foreach ($relative in $files) {
  $source = Join-Path $patchRoot $relative
  $target = Join-Path $projectRoot $relative
  if (-not (Test-Path -LiteralPath $source)) { throw "Patch file missing: $source" }
  if (-not (Test-Path -LiteralPath $target)) { throw "Project file missing: $target. Run this script from the BLACK_CORE project root." }
}
$stamp = Get-Date -Format 'yyyyMMdd_HHmmss'
$backupRoot = Join-Path $projectRoot ".phaseB-backup_$stamp"
New-Item -ItemType Directory -Path $backupRoot | Out-Null
foreach ($relative in $files) {
  $source = Join-Path $patchRoot $relative
  $target = Join-Path $projectRoot $relative
  $backup = Join-Path $backupRoot $relative
  New-Item -ItemType Directory -Force -Path (Split-Path $backup) | Out-Null
  Copy-Item -LiteralPath $target -Destination $backup -Force
  Copy-Item -LiteralPath $source -Destination $target -Force
}
Write-Host "Phase B patch applied." -ForegroundColor Green
Write-Host "Original files backed up to: $backupRoot"
Write-Host 'Next: .\build.ps1'
