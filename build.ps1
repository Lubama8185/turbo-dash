# Builds Turbo Dash and installs it into Geometry Dash's Geode mods folder.
# Usage: double-click build.bat, or run:  powershell -ExecutionPolicy Bypass -File .\build.ps1
# Add -Clean to throw away the old build folder first (fixes most odd CMake errors).

param(
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'

$Root    = $PSScriptRoot
$Build   = Join-Path $Root 'build'
$ModFile = 'lubama8185.turbo-dash.geode'
$ModsDir = 'C:\Program Files (x86)\Steam\steamapps\common\Geometry Dash\geode\mods'

function Fail($msg) {
    Write-Host ""
    Write-Host "FAILED: $msg" -ForegroundColor Red
    exit 1
}

Set-Location $Root

# 1. Tools check
foreach ($tool in 'cmake', 'ninja', 'clang') {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
        Fail "'$tool' was not found. Install it (scoop install llvm ninja / CMake from cmake.org), then reopen PowerShell."
    }
}
if (-not $env:GEODE_SDK) {
    Fail "GEODE_SDK is not set. Run 'geode sdk install', then reopen PowerShell."
}

# 2. Geometry Dash must be closed, or the mod file is locked
if (Get-Process -Name 'GeometryDash' -ErrorAction SilentlyContinue) {
    Fail "Geometry Dash is running. Close it and run this again."
}

# 3. Configure (only when needed) and build
if ($Clean -and (Test-Path $Build)) {
    Write-Host "Removing old build folder..." -ForegroundColor Cyan
    Remove-Item -Recurse -Force $Build
}

if ((Test-Path $Build) -and -not (Test-Path (Join-Path $Build 'build.ninja'))) {
    # Left over from a failed or non-Ninja setup; start fresh.
    Remove-Item -Recurse -Force $Build
}

if (-not (Test-Path (Join-Path $Build 'build.ninja'))) {
    Write-Host "Configuring (first time takes a few minutes)..." -ForegroundColor Cyan
    cmake -B $Build -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=RelWithDebInfo
    if ($LASTEXITCODE -ne 0) { Fail "CMake configure failed. Try: .\build.ps1 -Clean" }
}

Write-Host "Building..." -ForegroundColor Cyan
$start = Get-Date
cmake --build $Build
if ($LASTEXITCODE -ne 0) { Fail "Build failed. Copy the error lines above and send them to Claude." }
$secs = [math]::Round(((Get-Date) - $start).TotalSeconds, 1)

# 4. Find the built mod
$built = Get-ChildItem -Path $Build -Filter $ModFile -Recurse -ErrorAction SilentlyContinue |
         Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $built) { Fail "Build finished but $ModFile was not found in the build folder." }

# 5. Install
if (-not (Test-Path $ModsDir)) { Fail "Mods folder not found: $ModsDir" }
$target = Join-Path $ModsDir $ModFile
if (Test-Path $target) {
    Copy-Item $target "$target.bak" -Force   # keep the previous version as a backup
}
try {
    Copy-Item $built.FullName $target -Force
} catch {
    Fail "Could not copy into the mods folder ($($_.Exception.Message)). Try running PowerShell as administrator."
}

Write-Host ""
Write-Host "Done in $secs s. Installed $ModFile ($([math]::Round($built.Length / 1KB)) KB)." -ForegroundColor Green
Write-Host "Previous version saved as $ModFile.bak in the mods folder."
Write-Host "Start Geometry Dash to use it."
