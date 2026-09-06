[CmdletBinding()]
param(
    [string]$BuildDirectory = "build",
    [string]$CMakePath = "",
    [switch]$Full,
    [switch]$RuntimeOnly
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

$root = [IO.Path]::GetFullPath($PSScriptRoot)
if ([string]::IsNullOrWhiteSpace($CMakePath)) {
    if (-not [string]::IsNullOrWhiteSpace($env:PSPRECOMP_CMAKE)) {
        $CMakePath = $env:PSPRECOMP_CMAKE
    } else {
        $CMakePath = "C:\msys64\mingw64\bin\cmake.exe"
    }
}
$cmake = [IO.Path]::GetFullPath($CMakePath)
$toolDirectory = Split-Path -Parent $cmake
$ctest = Join-Path $toolDirectory "ctest.exe"
$ninja = Join-Path $toolDirectory "ninja.exe"

foreach ($tool in @($cmake, $ctest, $ninja)) {
    if (-not (Test-Path -LiteralPath $tool -PathType Leaf)) {
        throw "Required native build tool is absent: $tool"
    }
}

if ([IO.Path]::IsPathRooted($BuildDirectory)) {
    $build = [IO.Path]::GetFullPath($BuildDirectory)
} else {
    $build = [IO.Path]::GetFullPath((Join-Path $root $BuildDirectory))
}
if ($build -eq $root) {
    throw "In-source builds are forbidden: $build"
}

function Invoke-Checked {
    param(
        [Parameter(Mandatory = $true)][string]$Program,
        [Parameter(Mandatory = $true)][string[]]$Arguments
    )
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "Command failed with exit code $LASTEXITCODE`: $Program $($Arguments -join ' ')"
    }
}

Invoke-Checked -Program $cmake -Arguments @("--version")
Invoke-Checked -Program $ctest -Arguments @("--version")

if ($Full -and $RuntimeOnly) {
    throw "-Full and -RuntimeOnly are mutually exclusive"
}

$foundation = if ($Full) { "OFF" } else { "ON" }
$recompiler = if ($Full) { "ON" } else { "OFF" }
$runtime = if ($Full -or $RuntimeOnly) { "ON" } else { "OFF" }
Invoke-Checked -Program $cmake -Arguments @(
    "-S", $root,
    "-B", $build,
    "-G", "Ninja",
    "-DCMAKE_MAKE_PROGRAM=$ninja",
    "-DPSPRECOMP_FOUNDATION_ONLY=$foundation",
    "-DPSPRECOMP_BUILD_RECOMPILER=$recompiler",
    "-DPSPRECOMP_BUILD_RUNTIME=$runtime"
)
Invoke-Checked -Program $cmake -Arguments @("--build", $build, "--parallel")
Invoke-Checked -Program $ctest -Arguments @(
    "--test-dir", $build,
    "--output-on-failure",
    "--no-tests=error"
)
