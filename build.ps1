[CmdletBinding()]
param(
    [ValidateSet('native','lle','qa-stop-on-miss')][string]$Build = 'native',
    [ValidateSet('quick','release')][string]$Profile = 'quick',
    [string]$Title = '',
    [string]$Image = '',
    [string]$Nand = '',
    [string]$SourceArchive = '',
    [string]$Package = '',
    [string]$Cache = $env:PSPLLR_BUILD_CACHE,
    [string]$SharedCache = $env:PSPLLR_SHARED_CACHE,
    [string]$Output = 'build/app',
    [string]$Toolchain = 'C:/msys64/mingw64',
    [string]$Python = '',
    [int]$Jobs = 2,
    [switch]$VisualRemix,
    [switch]$RemixSampleCore,
    [string]$RemixCoreDir = ''
)
$ErrorActionPreference = 'Stop'
$arguments = @('-B', (Join-Path $PSScriptRoot 'tools/pspref/native_build.py'), '--build', $Build, '--profile', $Profile, '--output', $Output, '--toolchain', $Toolchain, '--jobs', $Jobs)
if ($Title) { $arguments += @('--title', $Title) }
if ($Image) { $arguments += @('--image', $Image) }
if ($Nand) { $arguments += @('--nand', $Nand) }
if ($SourceArchive) { $arguments += @('--source-archive', $SourceArchive) }
if ($Package) { $arguments += @('--package', $Package) }
if ($Cache) { $arguments += @('--cache', $Cache) }
if ($VisualRemix) { $arguments += @('--visual-remix') }
if ($RemixSampleCore) { $arguments += @('--remix-sample-core') }
if ($RemixCoreDir) { $arguments += @('--remix-core-dir', $RemixCoreDir) }
if ($SharedCache) { $arguments += @('--shared-cache', $SharedCache) }
# The first Python 3.11 or newer: the one named, else the one on PATH, else what the Python launcher knows.
# MSYS2's own Python does not serve: it is another platform to the build.
$found = $null
foreach ($command in $(if ($Python) { $Python } else { 'python', 'py', 'python3' })) {
    if (-not (Get-Command $command -ErrorAction SilentlyContinue)) { continue }
    $first = @(if ($command -eq 'py') { '-3' })
    try { & $command @first -c "import sys; sys.exit(0 if sys.version_info >= (3, 11) and (sys.platform != 'win32' or 'MSC' in sys.version) else 1)" 2>$null | Out-Null } catch { continue }
    if ($LASTEXITCODE -eq 0) { $found = $command; break }
}
if (-not $found) { throw 'PSPLLR needs Python 3.11 or newer from python.org. Put it on PATH, or name it with -Python <path to python.exe>.' }
$arguments = $first + $arguments
& $found @arguments
if ($LASTEXITCODE -ne 0) { throw "PSPLLR build failed ($LASTEXITCODE)" }
