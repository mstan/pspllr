# SPDX-License-Identifier: MIT
param(
    [Parameter(Mandatory=$true)][string]$Output,
    [Parameter(Mandatory=$true)][string]$Reference,
    [switch]$InjectPayloadMismatch,
    [string]$Pspdev='F:\Projects\psprecomp\psp-probe-host\toolchains\pspdev-v20260701\root\pspdev'
)
$ErrorActionPreference='Stop'
function Pin-File([string]$Path) {
    $item=Get-Item -LiteralPath $Path
    @{path=$item.FullName;sha256=(Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLower();bytes=$item.Length}
}
function Wsl-Path([string]$Path) {
    if($Path -notmatch '^([A-Za-z]):[\\/](.*)$'){throw 'Expected absolute Windows drive path'}
    '/mnt/'+$Matches[1].ToLower()+'/'+$Matches[2].Replace('\','/')
}
$taskOut=[IO.Path]::GetFullPath($Output)
if(Test-Path -LiteralPath $taskOut){throw 'Use fresh output; retain prior evidence'}
$taskSdk=(Resolve-Path -LiteralPath $Pspdev).Path
if($taskOut.StartsWith($taskSdk+'\',[StringComparison]::OrdinalIgnoreCase) -or $taskOut.StartsWith($PSScriptRoot+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Output overlaps permanent source/toolchain'}
New-Item -ItemType Directory -Path $taskOut | Out-Null
New-Item -ItemType Directory -Path (Join-Path $taskOut 'tmp') | Out-Null
Copy-Item -LiteralPath $PSCommandPath -Destination (Join-Path $taskOut 'build_adopted_write.ps1')
$taskReference=(Resolve-Path -LiteralPath $Reference).Path
$taskObserved=Get-Content -LiteralPath $taskReference -Raw | ConvertFrom-Json
if($taskObserved.status -ne 'complete' -or $taskObserved.registry_operations.Count -notin @(9,14)){throw 'Require complete original Registry reference'}
$taskReadOnly=$taskObserved.registry_operations.Count -eq 9
$taskValue=0
if(-not $taskReadOnly){
    $taskWrite=@($taskObserved.registry_operations|Where-Object {$_.nid -eq '0x17768e14'})
    if($taskWrite.Count -ne 1 -or $taskWrite[0].input.before_hex -notmatch '^[0-9a-f]{8}$'){throw 'Missing original caller write word'}
    $taskHex=$taskWrite[0].input.before_hex
    $taskValue=[Convert]::ToUInt32(($taskHex.Substring(6,2)+$taskHex.Substring(4,2)+$taskHex.Substring(2,2)+$taskHex.Substring(0,2)),16)
}
$taskHeader=('#define CONTRACT_VALUE 0x{0:x8}u' -f $taskValue)+[char]10+('#define CONTRACT_READ_ONLY {0}' -f [int]$taskReadOnly)+[char]10
[IO.File]::WriteAllText((Join-Path $taskOut 'contract_input.h'),$taskHeader,[Text.UTF8Encoding]::new($false))
$taskSources=@('adopted_write_guest.c','adopted_write.mk')
foreach($name in $taskSources){Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination (Join-Path $taskOut $name)}
if($InjectPayloadMismatch){
    $taskGuest=Join-Path $taskOut 'adopted_write_guest.c'
    $taskText=[IO.File]::ReadAllText($taskGuest)
    $taskNeedle='    W(0x300,CONTRACT_VALUE);'
    if($taskText.IndexOf($taskNeedle) -lt 0 -or $taskText.IndexOf($taskNeedle) -ne $taskText.LastIndexOf($taskNeedle)){throw 'Expected one caller payload injection point'}
    $taskText=$taskText.Replace($taskNeedle,'    W(0x300,CONTRACT_VALUE^1u); /* deliberate caller-only mismatch */')
    [IO.File]::WriteAllText($taskGuest,$taskText,[Text.UTF8Encoding]::new($false))
}
Copy-Item -LiteralPath (Join-Path $PSScriptRoot '..\threadman\adopted_lwmutex_invoke.S') -Destination (Join-Path $taskOut 'adopted_write_invoke.S')
$taskSources+=@('adopted_write_invoke.S','contract_input.h')
# These are new frozen copies, with no existing objects. Account for the
# observed subsecond Windows/WSL clock skew without modifying original files.
foreach($name in $taskSources){[IO.File]::SetLastWriteTimeUtc((Join-Path $taskOut $name),[DateTime]::UtcNow.AddSeconds(-2))}
$taskWsl='C:\Windows\System32\wsl.exe'
$taskLinuxSdk=Wsl-Path $taskSdk
$taskArgs=@('--cd',(Wsl-Path $taskOut),'--exec','/usr/bin/env',"PSPDEV=$taskLinuxSdk",('TMPDIR='+(Wsl-Path (Join-Path $taskOut 'tmp'))),"PATH=$taskLinuxSdk/bin:$taskLinuxSdk/psp/bin:/usr/bin:/bin",'/usr/bin/make','-f','adopted_write.mk','adopted-registry.elf')
$taskStarted=[Diagnostics.Stopwatch]::StartNew()
$taskExit=& {
    # Capture native stderr even for a failed compiler, then retain its receipt.
    $ErrorActionPreference='Continue'
    & $taskWsl @taskArgs 2>&1 | Out-File -LiteralPath (Join-Path $taskOut 'build.log') -Encoding utf8
    $LASTEXITCODE
}
$taskStarted.Stop()
$taskResult=@{schema='psprecomp.adopted-registry-guest-build.v1';exit_code=$taskExit;wall_seconds=$taskStarted.Elapsed.TotalSeconds;command=@($taskWsl)+$taskArgs;sources=@($taskSources|ForEach-Object {Pin-File (Join-Path $taskOut $_)});producer=Pin-File (Join-Path $taskOut 'build_adopted_write.ps1');build_log=Pin-File (Join-Path $taskOut 'build.log');firmware_or_hardware_used=$false;toolchain_root=$taskSdk;reference=Pin-File $taskReference;read_only=$taskReadOnly;write_value=$taskValue;guest_payload_fault=[bool]$InjectPayloadMismatch}
if($taskExit -eq 0){
    $taskNmArgs=@('--cd',(Wsl-Path $taskOut),'--exec',"$taskLinuxSdk/bin/psp-nm",'-n','adopted-registry.elf')
    & $taskWsl @taskNmArgs | Out-File -LiteralPath (Join-Path $taskOut 'symbols.txt') -Encoding utf8
    if($LASTEXITCODE -ne 0){throw 'Symbol inspection failed'}
    $taskResult.elf=Pin-File (Join-Path $taskOut 'adopted-registry.elf')
    $taskResult.symbols=Pin-File (Join-Path $taskOut 'symbols.txt')
    $taskResult.link_map=Pin-File (Join-Path $taskOut 'link.map')
    $taskLibraries=@(Get-Content -LiteralPath (Join-Path $taskOut 'link.map') | ForEach-Object {if($_ -match '^LOAD (.+)$'){$Matches[1]}} | Sort-Object -Unique)
    $taskResult.link_inputs=@($taskLibraries|ForEach-Object {
        $linux=$_
        if($linux -match '\.ltrans[0-9]+\.ltrans\.o$'){
            # GCC removes the final LTO assembler object even with save-temps.
            # Record this explicitly, preserving its assembly/IR and final ELF.
            @{path=$linux;retained=$false;role='disposable compiler LTO output; not claimed as a hashed input'}
        } elseif($linux -match '^/mnt/([a-z])/(.*)$'){
            Pin-File ($Matches[1].ToUpper()+':\'+$Matches[2].Replace('/','\'))
        } elseif($linux -notmatch '^/' -and $linux -notmatch '\.\.'){
            Pin-File (Join-Path $taskOut $linux)
        } else {throw ('Unexpected linker input: '+$linux)}
    })
    $taskResult.tools=@('bin\psp-gcc','bin\psp-ld','bin\psp-fixup-imports','bin\psp-nm','psp\sdk\lib\build.mak')|ForEach-Object {Pin-File (Join-Path $taskSdk $_)}
    $taskResult.lto_intermediates=@(Get-ChildItem -LiteralPath $taskOut -File | Where-Object {$_.Name -match '\.ltrans' -or $_.Name -match '\.wpa\.'} | ForEach-Object {Pin-File $_.FullName})
}
$taskResult|ConvertTo-Json -Depth 8|Set-Content -LiteralPath (Join-Path $taskOut 'receipt.json') -Encoding utf8
if($taskExit -ne 0){Get-Content -LiteralPath (Join-Path $taskOut 'build.log') -Tail 20;throw 'Guest fixture build failed; retained diagnostics'}
Write-Output ('Built authored guest fixture: '+(Join-Path $taskOut 'receipt.json'))
