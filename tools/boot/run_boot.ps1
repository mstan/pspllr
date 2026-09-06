[CmdletBinding()]
param(
    [string]$BuildDirectory = "build-recovery",
    [string]$OutputDirectory = "",
    [string]$PythonPath = "",
    [string]$StatusSeed = "0",
    [ValidateRange(1, 1000000000)][long]$Budget = 1000000
)
$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot "../.."))
$build = if ([IO.Path]::IsPathRooted($BuildDirectory)) {
    [IO.Path]::GetFullPath($BuildDirectory)
} else {
    [IO.Path]::GetFullPath((Join-Path $root $BuildDirectory))
}
if ([string]::IsNullOrWhiteSpace($PythonPath)) {
    $cache = Join-Path $build "CMakeCache.txt"
    $entry = Get-Content -LiteralPath $cache | Where-Object {
        $_ -match '^_Python3_EXECUTABLE:INTERNAL='
    } | Select-Object -First 1
    if ([string]::IsNullOrWhiteSpace($entry)) {
        throw "Native Python was not recorded in $cache. Pass -PythonPath explicitly."
    }
    $PythonPath = $entry.Substring($entry.IndexOf('=') + 1)
}
$python = [IO.Path]::GetFullPath($PythonPath)
$runtime = Join-Path $build "runtime/psp-runtime.exe"
foreach ($program in @($python, $runtime)) {
    if (-not (Test-Path -LiteralPath $program -PathType Leaf)) {
        throw "Required executable is missing: $program"
    }
}
if ([string]::IsNullOrWhiteSpace($OutputDirectory)) {
    $OutputDirectory = Join-Path $build "boot"
}
& $python (Join-Path $PSScriptRoot "run_boot.py") --runtime $runtime `
    --output-dir $OutputDirectory --status-seed $StatusSeed --budget $Budget
exit $LASTEXITCODE
