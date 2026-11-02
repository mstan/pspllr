# SPDX-License-Identifier: MIT
param(
    [Parameter(Mandatory=$true)][string]$SourceRoot,
    [Parameter(Mandatory=$true)][string]$Index,
    [Parameter(Mandatory=$true)][string]$Before,
    [Parameter(Mandatory=$true)][string]$OriginalAfter,
    [Parameter(Mandatory=$true)][string]$Output,
    [string]$Compiler='C:\msys64\mingw64\bin\g++.exe',
    [string]$AllocationAfter
)
$ErrorActionPreference='Stop'
function Pin-File([string]$Path) {
    $item=Get-Item -LiteralPath $Path
    @{path=$item.FullName;sha256=(Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLower();bytes=$item.Length}
}
$taskOut=[IO.Path]::GetFullPath($Output)
if(Test-Path -LiteralPath $taskOut){throw 'Use fresh output'}
$taskRoot=(Resolve-Path -LiteralPath $SourceRoot).Path
if($taskOut.StartsWith($taskRoot+'\',[StringComparison]::OrdinalIgnoreCase) -or
   $taskOut.StartsWith($PSScriptRoot+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Output overlaps source'}
New-Item -ItemType Directory -Path $taskOut | Out-Null
foreach($name in @('registry_integer_image.h','integer_image_test.cpp')){
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination (Join-Path $taskOut $name)
}
Copy-Item -LiteralPath $PSCommandPath -Destination (Join-Path $taskOut 'build_integer_image_test.ps1')
$taskExe=Join-Path $taskOut 'test.exe'
$taskArgs=@('-std=c++17','-O2','-Wall','-Wextra','-Werror','-DNDEBUG','-I',$taskOut,'-I',$taskRoot,
    (Join-Path $taskOut 'integer_image_test.cpp'),(Join-Path $taskRoot 'Common\Crypto\sha1.cpp'),'-o',$taskExe)
& $Compiler @taskArgs *> (Join-Path $taskOut 'build.log')
if($LASTEXITCODE){throw 'Codec test compilation failed; diagnostics retained'}
$taskPathBefore=$env:PATH
try {
    $env:PATH=(Split-Path -Parent $Compiler)+';'+$taskPathBefore
    $taskInputs=@($Index,$Before,$OriginalAfter)
    if($AllocationAfter){$taskInputs+=$AllocationAfter}
    & $taskExe @taskInputs *> (Join-Path $taskOut 'test.log')
    $taskExit=$LASTEXITCODE
} finally {$env:PATH=$taskPathBefore}
$taskReceipt=@{schema='psprecomp.registry-integer-codec-test.v1';exit_code=$taskExit;
    command=@($Compiler)+$taskArgs;test_command=@($taskExe)+$taskInputs;
    sources=@('registry_integer_image.h','integer_image_test.cpp','build_integer_image_test.ps1')|ForEach-Object {Pin-File (Join-Path $taskOut $_)};
    dependencies=@('Common\Crypto\sha1.h','Common\Crypto\sha1.cpp')|ForEach-Object {Pin-File (Join-Path $taskRoot $_)};
    compiler=Pin-File $Compiler;executable=Pin-File $taskExe;
    inputs=$taskInputs|ForEach-Object {Pin-File $_};
    outputs=@('build.log','test.log')|ForEach-Object {Pin-File (Join-Path $taskOut $_)};
    scope='Actual original integer/checksum effect, existing typed writes and optional complete allocated-key image; atomic codec rejection and preserved unrelated values. Not an API or full Registry qualification.'}
$taskReceipt|ConvertTo-Json -Depth 8|Set-Content -LiteralPath (Join-Path $taskOut 'receipt.json') -Encoding utf8
if($taskExit){throw 'Codec test failed; diagnostics retained'}
Get-Content -LiteralPath (Join-Path $taskOut 'test.log')
