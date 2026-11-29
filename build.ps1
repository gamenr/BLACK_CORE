$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $root

if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    throw "CMake is required. Install CMake and add it to PATH."
}

$nuget = Join-Path $root ".tools\nuget.exe"
New-Item -ItemType Directory -Force -Path (Split-Path $nuget) | Out-Null
if (-not (Test-Path $nuget)) {
    Invoke-WebRequest "https://dist.nuget.org/win-x86-commandline/latest/nuget.exe" -OutFile $nuget
}

# -ExcludeVersion => packages\Microsoft.Web.WebView2 (the path CMakeLists/vcxproj expect)
& $nuget install Microsoft.Web.WebView2 -Version 1.0.2903.40 -OutputDirectory (Join-Path $root "packages") -ExcludeVersion -NonInteractive
if ($LASTEXITCODE -ne 0) { throw "NuGet install failed." }

cmake -S $root -B (Join-Path $root "build") -A x64
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed." }

cmake --build (Join-Path $root "build") --config Release
if ($LASTEXITCODE -ne 0) { throw "Build failed." }

Write-Host ""
Write-Host "Build complete. Look in .\build\Release\BLACK_CORE.exe" -ForegroundColor Green
