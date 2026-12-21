# Builds the portable zip + SHA256SUMS.txt that the Launcher expects on a GitHub Release.
#   .\tools\make-release.ps1            -> .\release\BLACK_CORE_portable_win-x64.zip + .\release\SHA256SUMS.txt
# Then create a GitHub Release (tag must be v<VERSION>) in your PUBLIC release repo and upload BOTH files.
$ErrorActionPreference = "Stop"
$ver = (Get-Content (Join-Path (Split-Path -Parent $PSScriptRoot) "VERSION") -Raw).Trim()
if ($ver -notmatch '^\d+\.\d+\.\d+$') { throw "VERSION must contain MAJOR.MINOR.PATCH" }
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    & .\build.ps1
    $rel = Join-Path $root "build-msvc\Release"
    foreach ($f in "BLACK_CORE.exe", "BLACK_CORE_Launcher.exe", "web") {
        if (-not (Test-Path (Join-Path $rel $f))) { throw "Missing build output: $f" }
    }
    $out = Join-Path $root "release"
    New-Item -ItemType Directory -Force $out | Out-Null
    $zip = Join-Path $out "BLACK_CORE_portable_win-x64.zip"
    if (Test-Path $zip) { Remove-Item $zip -Force }
    Compress-Archive -Path (Join-Path $rel "BLACK_CORE.exe"), (Join-Path $rel "BLACK_CORE_Launcher.exe"), (Join-Path $rel "web") -DestinationPath $zip
    $hash = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
    # sha256sum format: "<hash>  <filename>" (ASCII, LF)
    [System.IO.File]::WriteAllText((Join-Path $out "SHA256SUMS.txt"), "$hash  BLACK_CORE_portable_win-x64.zip`n", (New-Object System.Text.UTF8Encoding($false)))
    Write-Host "Release files in $out" -ForegroundColor Green
    Write-Host "SHA-256: $hash"
} finally { Pop-Location }
