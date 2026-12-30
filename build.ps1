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
    [string]$Output = 'build/app',
    [string]$Toolchain = 'C:/msys64/mingw64',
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
& python @arguments
if ($LASTEXITCODE -ne 0) { throw "PSPLLR build failed ($LASTEXITCODE)" }
