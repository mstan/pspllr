[CmdletBinding()]
param(
    [string]$BuildDirectory = "build-recovery",
    [string]$OutputDirectory = "",
    [string]$PythonPath = "",
    [ValidateSet("reboot-prefix", "reboot-producer")]
    [string]$Recipe = "reboot-prefix",
    [ValidateSet("decrypted", "encrypted", "personalized")]
    [string]$ModuleInput = "decrypted",
    [string]$ModuleInputRoot = "",
    [string]$PredecryptProfile = "",
    [string]$StatusSeed = "0",
    [string]$ConfigSeed = "",
    [string]$Cp0Register24Seed = "",
    [string]$RamConfigurationSeed = "",
    [ValidateSet("", "stage3-01g-661-main-kernel-cf-v1")]
    [string]$MemoryProtectionProfile = "",
    [ValidateSet("", "sysmem-01g-no-extended-partitions-v1")]
    [string]$MemoryStartupProfile = "",
    [ValidateSet("", "psp-1000-hw-cache14-20260906")]
    [string]$Cache14Profile = "",
    [ValidateSet("", "psp-1000-hw-cache18-20260906")]
    [string]$Cache18Profile = "",
    [ValidateSet("", "psp-1000-hw-icache-index-20260906")]
    [string]$IcacheIndexProfile = "",
    [ValidateSet("", "psp-1000-hw-cache4-20260907")]
    [string]$Cache4Profile = "",
    [ValidateSet("", "psp-1000-hw-cache8-20260907", "psp-1000-hw-cache8-unaligned-20260907", "psp-1000-src-cache8-enabled-latch-20261029")]
    [string]$Cache8Profile = "",
    [ValidateSet("", "psp-1000-hw-cache1a-20260907")]
    [string]$Cache1aProfile = "",
    [ValidateSet("", "psp-1000-hw-cache1b-20260907")]
    [string]$Cache1bProfile = "",
    [ValidateSet("", "psp-1000-hw-cache1b-bfc-miss-20260912")]
    [string]$Cache1bBfcProfile = "",
    [ValidateSet("", "memlmd-01g-bfc-buffers-checked-miss-v1", "memlmd-01g-bfc-buffers-and-scratch-tail-checked-miss-v2")]
    [string]$Cache1bMemlmdBuffersProfile = "",
    [ValidateSet("", "psp-1000-hw-kirk-async-irq-20260912")]
    [string]$KirkAsyncProfile = "",
    [ValidateSet("", "psp-1000-hw-kirk-cmd17-null-destination-20260922")]
    [string]$KirkCmd17NullDestinationProfile = "",
    [ValidateSet("", "psp-1000-hw-mtic-status-ie-20260912")]
    [string]$MticStatusIeProfile = "",
    [ValidateSet("", "exceptionman-01g-nmi-init-ack-v1")]
    [string]$NmiInitProfile = "",
    [ValidateSet("", "memlmd-01g-bus-clock-storage-v1")]
    [string]$BusClockProfile = "",
    [string]$BusClockSeed = "",
    [string]$BusClockEvidence = "",
    [ValidateSet("", "psp-1000-main-active-count-functional-v1")]
    [string]$CountClockProfile = "",
    [string]$CountSeed = "",
    [string]$CountSeedEvidence = "",
    [ValidateSet("", "interruptman-main-count-compare-functional-v1")]
    [string]$CountCompareProfile = "",
    [ValidateSet("", "exceptionman-main-cop0-init-v1")]
    [string]$ExceptionControlProfile = "",
    [ValidateSet("", "interruptman-01g-intc-init-v1")]
    [string]$IntcInitProfile = "",
    [ValidateSet("", "interruptman-01g-systemtime-init-v1")]
    [string]$SystemTimeInitProfile = "",
    [ValidateSet("", "systimer0-01g-timer0-init-prefix-v2", "systimer0-01g-timer0-init-prefix-read-v3")]
    [string]$Systimer0InitProfile = "",
    [ValidateSet("", "systimer1-01g-timer1-init-prefix-read-v1")]
    [string]$Systimer1InitProfile = "",
    [ValidateSet("", "systimer2-01g-timer2-init-prefix-read-v1")]
    [string]$Systimer2InitProfile = "",
    [ValidateSet("", "systimer3-01g-timer3-init-prefix-read-v1")]
    [string]$Systimer3InitProfile = "",
    [ValidateSet("", "interruptman-main-cop0-init-v1")]
    [string]$InterruptControlProfile = "",
    [ValidateSet("", "interruptman-main-cp0-status-im-v1")]
    [string]$StatusImProfile = "",
    [ValidateSet("", "interruptman-01g-interrupt-dispatch-v1")]
    [string]$InterruptDispatchProfile = "",
    [string]$Cp0Control23Seed = "",
    [string]$Cp0Control23SeedEvidence = "",
    [ValidateRange(1, 1000000000)][long]$Budget = 1000000,
    [Nullable[int]]$InterruptControl = $null,
    [Nullable[long]]$KirkLatencyCycles = $null,
    [string]$BootDataWindow = "",
    [string]$BootDataProfile = "",
    [string]$BootDataEvidence = "",
    [ValidateSet("", "memlmd-01g-a00-guest-written-scratch-v1")]
    [string]$BootDataScratchProfile = "",
    [string]$BootDataScratchEvidence = "",
    [string]$KirkStaticKeys = "",
    [string]$KirkStaticProfile = "",
    [string]$KirkStaticEvidence = "",
    [string]$KirkCmd15Profile = ""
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
$argsList = @(
    (Join-Path $PSScriptRoot "run_boot.py"),
    "--runtime", $runtime,
    "--output-dir", $OutputDirectory,
    "--recipe", $Recipe,
    "--module-input", $ModuleInput,
    "--status-seed", $StatusSeed,
    "--budget", $Budget
)
if ($null -ne $InterruptControl) {
    if ($InterruptControl -ne 0 -and $InterruptControl -ne 1) {
        throw "InterruptControl must be 0 or 1."
    }
    $argsList += @("--interrupt-control", $InterruptControl)
}
if ($null -ne $KirkLatencyCycles) {
    if ($KirkLatencyCycles -le 0) {
        throw "KirkLatencyCycles must be positive."
    }
    $argsList += @("--kirk-latency-cycles", $KirkLatencyCycles)
}
if (-not [string]::IsNullOrWhiteSpace($ModuleInputRoot)) {
    $argsList += @("--module-input-root", [IO.Path]::GetFullPath($ModuleInputRoot))
}
if ($KirkCmd15Profile) {
    $argsList += @("--kirk-cmd15-profile", [IO.Path]::GetFullPath($KirkCmd15Profile))
}
if ($KirkStaticKeys -or $KirkStaticProfile -or $KirkStaticEvidence) {
    if (-not ($KirkStaticKeys -and $KirkStaticProfile -and $KirkStaticEvidence)) {
        throw "KirkStaticKeys, KirkStaticProfile, and KirkStaticEvidence must be supplied together."
    }
    $argsList += @("--kirk-static-keys", [IO.Path]::GetFullPath($KirkStaticKeys),
                   "--kirk-static-profile", $KirkStaticProfile,
                   "--kirk-static-evidence", $KirkStaticEvidence)
}
if ($BootDataWindow -or $BootDataProfile -or $BootDataEvidence) {
    if (-not ($BootDataWindow -and $BootDataProfile -and $BootDataEvidence)) {
        throw "BootDataWindow, BootDataProfile, and BootDataEvidence must be supplied together."
    }
    $argsList += @("--boot-data-window", [IO.Path]::GetFullPath($BootDataWindow),
                   "--boot-data-profile", $BootDataProfile,
                   "--boot-data-evidence", $BootDataEvidence)
}
if ($BootDataScratchProfile -or $BootDataScratchEvidence) {
    if (-not ($BootDataScratchProfile -and $BootDataScratchEvidence -and $BootDataWindow)) {
        throw "BootDataScratchProfile and BootDataScratchEvidence require BootDataWindow."
    }
    $argsList += @("--boot-data-scratch-profile", $BootDataScratchProfile,
                   "--boot-data-scratch-evidence", $BootDataScratchEvidence)
}
if (-not [string]::IsNullOrWhiteSpace($ConfigSeed)) {
    $argsList += @("--config-seed", $ConfigSeed)
}
if (-not [string]::IsNullOrWhiteSpace($Cp0Register24Seed)) {
    $argsList += @("--cp0-register24-seed", $Cp0Register24Seed)
}
if (-not [string]::IsNullOrWhiteSpace($RamConfigurationSeed)) {
    $argsList += @("--ram-configuration-seed", $RamConfigurationSeed)
}
if (-not [string]::IsNullOrWhiteSpace($MemoryProtectionProfile)) {
    $argsList += @("--memory-protection-profile", $MemoryProtectionProfile)
}
if (-not [string]::IsNullOrWhiteSpace($MemoryStartupProfile)) {
    $argsList += @("--memory-startup-profile", $MemoryStartupProfile)
}
if (-not [string]::IsNullOrWhiteSpace($Cache14Profile)) {
    $argsList += @("--cache14-profile", $Cache14Profile)
}
if (-not [string]::IsNullOrWhiteSpace($IcacheIndexProfile)) {
    $argsList += @("--icache-index-profile", $IcacheIndexProfile)
}
if (-not [string]::IsNullOrWhiteSpace($Cache4Profile)) {
    $argsList += @("--cache4-profile", $Cache4Profile)
}
if (-not [string]::IsNullOrWhiteSpace($Cache8Profile)) {
    if ($Cache8Profile -eq "psp-1000-src-cache8-enabled-latch-20261029" -and
        [string]::IsNullOrWhiteSpace($MticStatusIeProfile)) {
        throw "Cache8Profile enabled-latch model requires MticStatusIeProfile."
    }
    $argsList += @("--cache8-profile", $Cache8Profile)
}
if (-not [string]::IsNullOrWhiteSpace($Cache1aProfile)) {
    $argsList += @("--cache1a-profile", $Cache1aProfile)
}
if (-not [string]::IsNullOrWhiteSpace($Cache1bProfile)) {
    $argsList += @("--cache1b-profile", $Cache1bProfile)
}
if (-not [string]::IsNullOrWhiteSpace($Cache1bBfcProfile)) {
    if ([string]::IsNullOrWhiteSpace($Cache1bProfile)) {
        throw "Cache1bBfcProfile requires Cache1bProfile."
    }
    $argsList += @("--cache1b-bfc-profile", $Cache1bBfcProfile)
}
if (-not [string]::IsNullOrWhiteSpace($Cache1bMemlmdBuffersProfile)) {
    if ([string]::IsNullOrWhiteSpace($Cache1bProfile)) {
        throw "Cache1bMemlmdBuffersProfile requires Cache1bProfile."
    }
    if ([string]::IsNullOrWhiteSpace($Cache1bBfcProfile)) {
        throw "Cache1bMemlmdBuffersProfile requires Cache1bBfcProfile."
    }
    if ($Cache1bMemlmdBuffersProfile -eq "memlmd-01g-bfc-buffers-and-scratch-tail-checked-miss-v2" -and
        [string]::IsNullOrWhiteSpace($BootDataScratchProfile)) {
        throw "Cache1bMemlmdBuffersProfile v2 requires BootDataScratchProfile."
    }
    $argsList += @("--cache1b-memlmd-buffers-profile", $Cache1bMemlmdBuffersProfile)
}
if (-not [string]::IsNullOrWhiteSpace($KirkAsyncProfile)) {
    if ([string]::IsNullOrWhiteSpace($IntcInitProfile)) {
        throw "KirkAsyncProfile requires IntcInitProfile."
    }
    $argsList += @("--kirk-async-profile", $KirkAsyncProfile)
}
if (-not [string]::IsNullOrWhiteSpace($KirkCmd17NullDestinationProfile)) {
    if ($Recipe -ne "reboot-producer" -or $ModuleInput -ne "personalized") {
        throw "KirkCmd17NullDestinationProfile requires Recipe reboot-producer and ModuleInput personalized."
    }
    if ($null -eq $KirkLatencyCycles -or $KirkLatencyCycles -le 0) {
        throw "KirkCmd17NullDestinationProfile requires positive KirkLatencyCycles."
    }
    if ([string]::IsNullOrWhiteSpace($KirkAsyncProfile)) {
        throw "KirkCmd17NullDestinationProfile requires KirkAsyncProfile."
    }
    if ([string]::IsNullOrWhiteSpace($IntcInitProfile)) {
        throw "KirkCmd17NullDestinationProfile requires IntcInitProfile."
    }
    $argsList += @("--kirk-cmd17-null-destination-profile", $KirkCmd17NullDestinationProfile)
}
if (-not [string]::IsNullOrWhiteSpace($MticStatusIeProfile)) {
    $argsList += @("--mtic-status-ie-profile", $MticStatusIeProfile)
}
if (-not [string]::IsNullOrWhiteSpace($NmiInitProfile)) {
    $argsList += @("--nmi-init-profile", $NmiInitProfile)
}
if ($BusClockProfile -or $BusClockSeed -or $BusClockEvidence) {
    if (-not ($BusClockProfile -and $BusClockSeed -and $BusClockEvidence)) {
        throw "BusClockProfile, BusClockSeed, and BusClockEvidence must be supplied together."
    }
    $argsList += @("--bus-clock-profile", $BusClockProfile,
                   "--bus-clock-seed", $BusClockSeed,
                   "--bus-clock-evidence", $BusClockEvidence)
}
if (-not [string]::IsNullOrWhiteSpace($Cache18Profile)) {
    $argsList += @("--cache18-profile", $Cache18Profile)
}
if ($CountClockProfile -or $CountSeed -or $CountSeedEvidence) {
    if (-not ($CountClockProfile -and $CountSeed -and $CountSeedEvidence)) {
        throw "CountClockProfile, CountSeed, and CountSeedEvidence must be supplied together."
    }
    $argsList += @("--count-clock-profile", $CountClockProfile,
                   "--count-seed", $CountSeed,
                   "--count-seed-evidence", $CountSeedEvidence)
}
if (-not [string]::IsNullOrWhiteSpace($CountCompareProfile)) {
    $argsList += @("--count-compare-profile", $CountCompareProfile)
}
if (-not [string]::IsNullOrWhiteSpace($ExceptionControlProfile)) {
    $argsList += @("--exception-control-profile", $ExceptionControlProfile)
}
if (-not [string]::IsNullOrWhiteSpace($IntcInitProfile)) {
    $argsList += @("--intc-init-profile", $IntcInitProfile)
}
if (-not [string]::IsNullOrWhiteSpace($SystemTimeInitProfile)) {
    $argsList += @("--system-time-init-profile", $SystemTimeInitProfile)
}
if (-not [string]::IsNullOrWhiteSpace($Systimer0InitProfile)) {
    $argsList += @("--systimer0-init-profile", $Systimer0InitProfile)
}
if (-not [string]::IsNullOrWhiteSpace($Systimer1InitProfile)) {
    $argsList += @("--systimer1-init-profile", $Systimer1InitProfile)
}
if (-not [string]::IsNullOrWhiteSpace($Systimer2InitProfile)) {
    $argsList += @("--systimer2-init-profile", $Systimer2InitProfile)
}
if (-not [string]::IsNullOrWhiteSpace($Systimer3InitProfile)) {
    $argsList += @("--systimer3-init-profile", $Systimer3InitProfile)
}
if (-not [string]::IsNullOrWhiteSpace($InterruptControlProfile)) {
    $argsList += @("--interrupt-control-profile", $InterruptControlProfile)
}
if (-not [string]::IsNullOrWhiteSpace($StatusImProfile)) {
    $argsList += @("--status-im-profile", $StatusImProfile)
}
if (-not [string]::IsNullOrWhiteSpace($InterruptDispatchProfile)) {
    $argsList += @("--interrupt-dispatch-profile", $InterruptDispatchProfile)
}
if ($Cp0Control23Seed -or $Cp0Control23SeedEvidence) {
    if (-not ($Cp0Control23Seed -and $Cp0Control23SeedEvidence)) {
        throw "Cp0Control23Seed and Cp0Control23SeedEvidence must be supplied together."
    }
    $argsList += @("--cp0-control23-seed", $Cp0Control23Seed,
                   "--cp0-control23-seed-evidence", $Cp0Control23SeedEvidence)
}
if (-not [string]::IsNullOrWhiteSpace($PredecryptProfile)) {
    $argsList += @("--predecrypt-profile", [IO.Path]::GetFullPath($PredecryptProfile))
}
& $python @argsList
exit $LASTEXITCODE
