# SPDX-License-Identifier: MIT
param(
    [Parameter(Mandatory=$true)][string]$Output,
    [switch]$MemoryCases,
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
Copy-Item -LiteralPath $PSCommandPath -Destination (Join-Path $taskOut 'build_adopted_model.ps1')
$taskKind=if($MemoryCases){'memory'}else{'model'}
$taskElf='adopted-'+$taskKind+'.elf'
$taskMake='adopted_'+$taskKind+'.mk'
$taskSources=@(('adopted_'+$taskKind+'_guest.c'),'adopted_lwmutex_invoke.S',$taskMake)
if($MemoryCases){$taskSources+='adopted_memory_imports.S'}
foreach($name in $taskSources){
    $source=if($name -eq 'adopted_lwmutex_invoke.S'){Join-Path $PSScriptRoot '..\threadman\adopted_lwmutex_invoke.S'}else{Join-Path $PSScriptRoot $name}
    Copy-Item -LiteralPath $source -Destination (Join-Path $taskOut $name)
}
$taskWsl='C:\Windows\System32\wsl.exe'
$taskLinuxSdk=Wsl-Path $taskSdk
$taskArgs=@('--cd',(Wsl-Path $taskOut),'--exec','/usr/bin/env',"PSPDEV=$taskLinuxSdk",('TMPDIR='+(Wsl-Path (Join-Path $taskOut 'tmp'))),"PATH=$taskLinuxSdk/bin:$taskLinuxSdk/psp/bin:/usr/bin:/bin",'/usr/bin/make','-f',$taskMake,$taskElf)
$taskStarted=[Diagnostics.Stopwatch]::StartNew()
$taskExit=& {
    # Capture native stderr even for a failed compiler, then retain its receipt.
    $ErrorActionPreference='Continue'
    & $taskWsl @taskArgs 2>&1 | Out-File -LiteralPath (Join-Path $taskOut 'build.log') -Encoding utf8
    $LASTEXITCODE
}
$taskStarted.Stop()
$taskResult=@{schema=('psprecomp.adopted-'+$taskKind+'-guest-build.v1');exit_code=$taskExit;wall_seconds=$taskStarted.Elapsed.TotalSeconds;command=@($taskWsl)+$taskArgs;sources=@($taskSources|ForEach-Object {Pin-File (Join-Path $taskOut $_)});producer=Pin-File (Join-Path $taskOut 'build_adopted_model.ps1');build_log=Pin-File (Join-Path $taskOut 'build.log');firmware_or_hardware_used=$false;toolchain_root=$taskSdk}
if($taskExit -eq 0){
    $taskNmArgs=@('--cd',(Wsl-Path $taskOut),'--exec',"$taskLinuxSdk/bin/psp-nm",'-n',$taskElf)
    & $taskWsl @taskNmArgs | Out-File -LiteralPath (Join-Path $taskOut 'symbols.txt') -Encoding utf8
    if($LASTEXITCODE -ne 0){throw 'Symbol inspection failed'}
    $taskResult.elf=Pin-File (Join-Path $taskOut $taskElf)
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
    if($MemoryCases){$taskResult.tools+=Pin-File (Join-Path $taskSdk 'psp\sdk\include\pspimport.s')}
    $taskResult.lto_intermediates=@(Get-ChildItem -LiteralPath $taskOut -File | Where-Object {$_.Name -match '\.ltrans' -or $_.Name -match '\.wpa\.'} | ForEach-Object {Pin-File $_.FullName})
}
$taskResult|ConvertTo-Json -Depth 8|Set-Content -LiteralPath (Join-Path $taskOut 'receipt.json') -Encoding utf8
if($taskExit -ne 0){Get-Content -LiteralPath (Join-Path $taskOut 'build.log') -Tail 20;throw 'Guest fixture build failed; retained diagnostics'}
Write-Output ('Built authored guest fixture: '+(Join-Path $taskOut 'receipt.json'))
