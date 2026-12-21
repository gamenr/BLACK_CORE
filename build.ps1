$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $root

# Always use a dedicated build directory. This prevents stale CMake/MSBuild
# projects copied from older BLACK_CORE folders from being reused accidentally.
$buildDir = Join-Path $root "build-msvc"
$logFile = Join-Path $root "build-latest.log"
if (Test-Path $logFile) { Remove-Item $logFile -Force }

# CMake caches are machine- and source-path-specific. Older repository copies
# accidentally tracked build-msvc/CMakeCache.txt, which points at the original
# developer directory and breaks GitHub Actions after checkout to D:\a\... .
# Remove only this generated build directory when its cached source is stale.
$cacheFile = Join-Path $buildDir "CMakeCache.txt"
if (Test-Path -LiteralPath $cacheFile) {
    $cacheText = Get-Content -LiteralPath $cacheFile -Raw
    $sourceMatch = [regex]::Match(
        $cacheText,
        '(?m)^CMAKE_HOME_DIRECTORY:INTERNAL=(.*)$'
    )
    $cachedSource = if ($sourceMatch.Success) { $sourceMatch.Groups[1].Value.Trim() } else { "" }
    $normalRoot = $root.Replace('/', '\').TrimEnd([char[]]@('\', '/'))
    $normalCached = $cachedSource.Replace('/', '\').TrimEnd([char[]]@('\', '/'))
    if ([string]::IsNullOrWhiteSpace($normalCached) -or
        -not [string]::Equals($normalCached, $normalRoot, [System.StringComparison]::OrdinalIgnoreCase)) {
        Write-Host "Stale CMake cache detected; removing generated build directory: $buildDir" -ForegroundColor Yellow
        Remove-Item -LiteralPath $buildDir -Recurse -Force
    }
}

function Invoke-NativeLogged {
    param([Parameter(Mandatory=$true)][string]$FilePath,
          [Parameter(Mandatory=$true)][string[]]$Arguments,
          [Parameter(Mandatory=$true)][string]$FailureMessage)
    "`r`n> $FilePath $($Arguments -join ' ')" | Out-File -FilePath $logFile -Append -Encoding utf8
    & $FilePath @Arguments 2>&1 | Tee-Object -FilePath $logFile -Append
    if ($LASTEXITCODE -ne 0) { throw "$FailureMessage (exit code $LASTEXITCODE). See build-latest.log." }
}

if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    throw "CMake is required. Install CMake and add it to PATH."
}
if (-not (Get-Command ctest -ErrorAction SilentlyContinue)) {
    throw "CTest is required. Install CMake with CTest and add it to PATH."
}

# The current diagnostics source defines its own documented 6-ULONG
# CpuPowerInfo record. Do not depend on PROCESSOR_POWER_INFORMATION being
# exposed by a particular Windows SDK version.
$diagFile = Join-Path $root "src\diagnostics.cpp"
$diagSource = Get-Content -LiteralPath $diagFile -Raw
if ($diagSource -notmatch 'struct\s+CpuPowerInfo\s*\{\s*ULONG\s+Number\s*,\s*MaxMhz\s*,\s*CurrentMhz\s*,\s*MhzLimit\s*,\s*MaxIdleState\s*,\s*CurrentIdleState\s*;\s*\}') {
    throw "diagnostics.cpp is missing the SDK-independent CpuPowerInfo definition. Check that you are building the current BLACK_CORE source, not an older v0.4.0 copy."
}
if ($diagSource -match '\bPROCESSOR_POWER_INFORMATION\b') {
    throw "diagnostics.cpp still references PROCESSOR_POWER_INFORMATION. Use the SDK-independent CpuPowerInfo record."
}

$nuget = Join-Path $root ".tools\nuget.exe"
New-Item -ItemType Directory -Force -Path (Split-Path $nuget) | Out-Null
if (-not (Test-Path $nuget)) {
    Invoke-WebRequest "https://dist.nuget.org/win-x86-commandline/latest/nuget.exe" -OutFile $nuget
}

# -ExcludeVersion => packages\Microsoft.Web.WebView2 (the path CMakeLists expects)
& $nuget install Microsoft.Web.WebView2 -Version 1.0.2903.40 -OutputDirectory (Join-Path $root "packages") -ExcludeVersion -NonInteractive 2>&1 | Tee-Object -FilePath $logFile -Append
if ($LASTEXITCODE -ne 0) { throw "NuGet install failed. See build-latest.log." }

# A fresh directory is intentionally used rather than deleting the user's old build.
Invoke-NativeLogged -FilePath "cmake" -Arguments @("-S", $root, "-B", $buildDir, "-A", "x64") -FailureMessage "CMake configure failed"
Invoke-NativeLogged -FilePath "cmake" -Arguments @("--build", $buildDir, "--config", "Release", "--parallel") -FailureMessage "Build failed"
Invoke-NativeLogged -FilePath "ctest" -Arguments @("--test-dir", $buildDir, "-C", "Release", "--output-on-failure") -FailureMessage "CTest failed"

Write-Host ""
Write-Host "Build complete. Look in .\build-msvc\Release\BLACK_CORE.exe" -ForegroundColor Green
Write-Host "Full build log: .\build-latest.log" -ForegroundColor Green
