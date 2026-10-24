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
Copy-Item -LiteralPath $PSCommandPath -Destination (Join-Path $taskOut 'build_adopted_sysmem.ps1')
$taskReference=(Resolve-Path -LiteralPath $Reference).Path
$taskObserved=Get-Content -LiteralPath $taskReference -Raw | ConvertFrom-Json
if($taskObserved.status -ne 'complete' -or $taskObserved.execution -ne 'original-firmware-interpreter' -or $taskObserved.calls.Count -ne 35){throw 'Require complete original 35-call reference'}
$taskSpan=[Convert]::ToUInt32($taskObserved.calls[0].result.Substring(2),16)
$taskBase=[Convert]::ToUInt32($taskObserved.calls[3].result.Substring(2),16)
if($taskSpan -lt 4096 -or $taskSpan -gt 0x01800000 -or ($taskSpan -band 255) -ne 0 -or ($taskBase -band 255) -ne 0){throw 'Invalid original heap shape'}
$taskHeader=('#define CONTRACT_SPAN 0x{0:x8}u' -f $taskSpan)+[char]10+('#define CONTRACT_RESIDUE 0x{0:x8}u' -f ($taskBase -band 4095))+[char]10
[IO.File]::WriteAllText((Join-Path $taskOut 'contract_input.h'),$taskHeader,[Text.UTF8Encoding]::new($false))
$taskSources=@('adopted_sysmem_guest.c','adopted_sysmem.mk')
foreach($name in $taskSources){Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination (Join-Path $taskOut $name)}
if($InjectPayloadMismatch){
    $taskGuest=Join-Path $taskOut 'adopted_sysmem_guest.c'
    $taskText=[IO.File]::ReadAllText($taskGuest)
    $taskNeedle='    if(write_value)*word=PATTERN;'
    if($taskText.IndexOf($taskNeedle) -lt 0 -or $taskText.IndexOf($taskNeedle) -ne $taskText.LastIndexOf($taskNeedle)){throw 'Expected one caller payload injection point'}
    $taskText=$taskText.Replace($taskNeedle,$taskNeedle+[char]10+'    if(!write_value)*word=PATTERN^1u; /* deliberate caller-only mismatch */')
    [IO.File]::WriteAllText($taskGuest,$taskText,[Text.UTF8Encoding]::new($false))
}
Copy-Item -LiteralPath (Join-Path $PSScriptRoot '..\threadman\adopted_lwmutex_invoke.S') -Destination (Join-Path $taskOut 'adopted_sysmem_invoke.S')
$taskSources+=@('adopted_sysmem_invoke.S','contract_input.h')
# These are new frozen copies, with no existing objects. Account for the
# observed subsecond Windows/WSL clock skew without modifying original files.
foreach($name in $taskSources){[IO.File]::SetLastWriteTimeUtc((Join-Path $taskOut $name),[DateTime]::UtcNow.AddSeconds(-2))}
$taskWsl='C:\Windows\System32\wsl.exe'
$taskLinuxSdk=Wsl-Path $taskSdk
$taskArgs=@('--cd',(Wsl-Path $taskOut),'--exec','/usr/bin/env',"PSPDEV=$taskLinuxSdk",('TMPDIR='+(Wsl-Path (Join-Path $taskOut 'tmp'))),"PATH=$taskLinuxSdk/bin:$taskLinuxSdk/psp/bin:/usr/bin:/bin",'/usr/bin/make','-f','adopted_sysmem.mk','adopted-sysmem.elf')
$taskStarted=[Diagnostics.Stopwatch]::StartNew()
$taskExit=& {
    # Capture native stderr even for a failed compiler, then retain its receipt.
    $ErrorActionPreference='Continue'
    & $taskWsl @taskArgs 2>&1 | Out-File -LiteralPath (Join-Path $taskOut 'build.log') -Encoding utf8
    $LASTEXITCODE
}
$taskStarted.Stop()
$taskResult=@{schema='psprecomp.adopted-sysmem-guest-build.v1';exit_code=$taskExit;wall_seconds=$taskStarted.Elapsed.TotalSeconds;command=@($taskWsl)+$taskArgs;sources=@($taskSources|ForEach-Object {Pin-File (Join-Path $taskOut $_)});producer=Pin-File (Join-Path $taskOut 'build_adopted_sysmem.ps1');build_log=Pin-File (Join-Path $taskOut 'build.log');firmware_or_hardware_used=$false;toolchain_root=$taskSdk;reference=Pin-File $taskReference;heap_span=$taskSpan;heap_residue=($taskBase -band 4095);guest_payload_fault=[bool]$InjectPayloadMismatch}
if($taskExit -eq 0){
    $taskNmArgs=@('--cd',(Wsl-Path $taskOut),'--exec',"$taskLinuxSdk/bin/psp-nm",'-n','adopted-sysmem.elf')
    & $taskWsl @taskNmArgs | Out-File -LiteralPath (Join-Path $taskOut 'symbols.txt') -Encoding utf8
    if($LASTEXITCODE -ne 0){throw 'Symbol inspection failed'}
    $taskResult.elf=Pin-File (Join-Path $taskOut 'adopted-sysmem.elf')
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
