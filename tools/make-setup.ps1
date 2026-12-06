# Builds the first-time installer:  release\BLACK_CORE_Setup_<version>.exe   (needs Inno Setup 6.3+ / 7.x installed)
#   .\tools\make-setup.ps1                 # uses build\Release (runs .\build.ps1 first if the build output is missing)
#   .\tools\make-setup.ps1 -SkipBuild      # never run build.ps1, just package what is already in build\Release
#   .\tools\make-setup.ps1 -Iscc "C:\path\to\ISCC.exe"
param(
    [string]$Iscc = "",
    [switch]$SkipBuild
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    # 1) version = src\config.hpp (the same number the Launcher compares against GitHub tags)
    $cfg = Get-Content (Join-Path $root "src\config.hpp") -Raw
    if ($cfg -notmatch '#define\s+BC_APP_VERSION\s+"([^"]+)"') { throw "BC_APP_VERSION not found in src\config.hpp" }
    $ver = $Matches[1]
    Write-Host "Version: $ver"

    # 2) build output
    $rel = Join-Path $root "build\Release"
    $needBuild = -not ((Test-Path (Join-Path $rel "BLACK_CORE.exe")) -and (Test-Path (Join-Path $rel "BLACK_CORE_Launcher.exe")))
    if ($needBuild -and -not $SkipBuild) { & (Join-Path $root "build.ps1") }
    foreach ($f in "BLACK_CORE.exe", "BLACK_CORE_Launcher.exe", "web\launcher.html", "web\index.html") {
        if (-not (Test-Path (Join-Path $rel $f))) { throw "Missing build output: $f. Run .\build.ps1 first." }
    }
    # the exe must carry the same version as config.hpp, otherwise the Launcher would offer an endless update
    $bytes = [System.IO.File]::ReadAllBytes((Join-Path $rel "BLACK_CORE_Launcher.exe"))
    $text = [System.Text.Encoding]::ASCII.GetString($bytes)
    if (-not $text.Contains("`0$ver`0")) { throw "BLACK_CORE_Launcher.exe was built with a different version than $ver. Delete the build folder and rebuild." }

    # 3) find the Inno Setup command-line compiler
    if (-not $Iscc) {
        $cands = @()
        foreach ($v in "7", "6") {
            $cands += "${env:ProgramFiles(x86)}\Inno Setup $v\ISCC.exe"
            $cands += "${env:ProgramFiles}\Inno Setup $v\ISCC.exe"
            $cands += "${env:LOCALAPPDATA}\Programs\Inno Setup $v\ISCC.exe"
        }
        $Iscc = $cands | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
        if (-not $Iscc) { $cmd = Get-Command ISCC.exe -ErrorAction SilentlyContinue; if ($cmd) { $Iscc = $cmd.Source } }
    }
    if (-not $Iscc -or -not (Test-Path $Iscc)) { throw "ISCC.exe not found. Install Inno Setup, or pass -Iscc <path>." }
    Write-Host "Compiler: $Iscc"

    # 4) compile
    New-Item -ItemType Directory -Force (Join-Path $root "release") | Out-Null
    & $Iscc "/DAppVersion=$ver" "/DSrcDir=$rel" (Join-Path $root "installer\BLACK_CORE.iss")
    if ($LASTEXITCODE -ne 0) { throw "Inno Setup compile failed." }

    $out = Join-Path $root "release\BLACK_CORE_Setup_$ver.exe"
    if (-not (Test-Path $out)) { throw "Expected output not found: $out" }
    $hash = (Get-FileHash $out -Algorithm SHA256).Hash.ToLower()
    Write-Host "Setup created: $out" -ForegroundColor Green
    Write-Host "SHA-256: $hash"
} finally { Pop-Location }
