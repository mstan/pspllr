# SPDX-License-Identifier: MIT
[CmdletBinding(DefaultParameterSetName='Fresh')]
param(
    [Parameter(Mandatory,ParameterSetName='Fresh')][string]$BuildReceipt,
    [Parameter(Mandatory,ParameterSetName='Fresh')][string]$FoundationReceipt,
    [Parameter(Mandatory,ParameterSetName='Fresh')][string]$Output,
    [Parameter(Mandatory,ParameterSetName='Existing')][string]$PreparedProfile
)
$ErrorActionPreference = 'Stop'
$taskPython = 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe'
$taskPythonWindowless = 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\pythonw.exe'
if (-not (Test-Path -LiteralPath $taskPythonWindowless -PathType Leaf)) { throw 'Python windowless executable unavailable' }
if ($PSCmdlet.ParameterSetName -eq 'Fresh') {
    & $taskPython -X utf8 -B (Join-Path $PSScriptRoot 'xmb_desktop.py') --prepare-only --build-receipt $BuildReceipt --foundation-receipt $FoundationReceipt --output $Output
    if ($LASTEXITCODE -ne 0) { throw 'XMB preparation failed; no application was launched' }
    $PreparedProfile = $Output
}
$taskProfileRoot = (Resolve-Path -LiteralPath $PreparedProfile).Path.TrimEnd('\')
$taskLauncher = Join-Path $taskProfileRoot 'tools\xmb_desktop.py'
& $taskPython -X utf8 -B $taskLauncher --prepared-profile $taskProfileRoot --check-prepared
if ($LASTEXITCODE -ne 0) { throw 'Prepared XMB validation failed; no application was launched' }
# Windows paths cannot contain a quote. Neither argument ends in a backslash.
if ($taskProfileRoot.Contains('"') -or $taskLauncher.Contains('"')) { throw 'Invalid shortcut path' }
$taskArguments = '"' + $taskLauncher + '" --prepared-profile "' + $taskProfileRoot + '"'
$taskPrepared = Get-Content -LiteralPath (Join-Path $taskProfileRoot 'prepared.json') -Raw | ConvertFrom-Json
$taskBuild = Get-Content -LiteralPath $taskPrepared.build.path -Raw | ConvertFrom-Json
$taskShell = New-Object -ComObject WScript.Shell
$taskShortcutPath = Join-Path $taskProfileRoot 'PSP XMB.lnk'
$taskShortcut = $taskShell.CreateShortcut($taskShortcutPath)
$taskShortcut.TargetPath = $taskPythonWindowless
$taskShortcut.Arguments = $taskArguments
$taskShortcut.WorkingDirectory = $taskProfileRoot
$taskShortcut.IconLocation = $taskBuild.executable.path + ',0'
$taskShortcut.WindowStyle = 1
$taskShortcut.Description = 'Open the owned PSP XMB development preview'
$taskShortcut.Save()
$taskReadback = $taskShell.CreateShortcut($taskShortcutPath)
if ($taskReadback.Arguments -ne $taskArguments -or $taskReadback.TargetPath -ne $taskPythonWindowless -or $taskReadback.WindowStyle -ne 1) {
    throw 'Shortcut readback differs; no application was launched'
}
$taskLicense = $taskBuild.frozen_sources | Where-Object { $_.relative -eq 'LICENSE.TXT' }
if (@($taskLicense).Count -ne 1) { throw 'Expected the frozen core license' }
Copy-Item -LiteralPath $taskLicense.file.path -Destination (Join-Path $taskProfileRoot 'LICENSE-core.txt')
Copy-Item -LiteralPath $PSCommandPath -Destination (Join-Path $taskProfileRoot 'prepare_preview.ps1')
$taskExecution = 'the instruction interpreter'
$taskGraphics = 'software GE'
if ($taskBuild.kind -in @('xmb-aot','xmb-live')) {
    $taskOverlay = Get-Content -LiteralPath $taskBuild.overlay.path -Raw | ConvertFrom-Json
    if (-not $taskOverlay.reference) { $taskExecution = 'a static native firmware batch with interpreted fallback' }
    if ($taskOverlay.native_frame_backend -eq 'd3d11') { $taskGraphics = 'the build-selected accelerated D3D11 frame service' }
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot '..\..\docs\licenses\GPL-3.0.txt') -Destination (Join-Path $taskProfileRoot 'LICENSE-native-aot.txt')
    @'
Native CPU experiment: GPL-3.0-only combined material.
Compiler donor: DrummingBird1/gow-psp-recomp, revision ef886b037bf936921835f563e03008dea87dfa3e.
Allegrex decoder/scalar generation adapted from recomp/allegrex.py and recomp/emitc.py.
CPU scheduling and FPU behavior derive from PPSSPP Project code under GPL-2.0-or-later.
SHA-256 implementation: Christophe Devine, GPL-2.0-or-later, retained in the pinned core.
Source, generator and component identities are retained by the referenced build/overlay receipts.
Owned firmware and derived translations remain private; this is not distribution clearance.
'@ | Set-Content -LiteralPath (Join-Path $taskProfileRoot 'NOTICE-native-aot.txt') -Encoding UTF8
}
@"
PSP XMB development preview

Double-click PSP XMB.lnk when you choose to test it. Preparation does not launch an application.
Arrows navigate; Z confirms; X returns; use the window close button to exit.
The normal launch is windowed with audio enabled. Controller/audio/input QA remains pending.
Your Registry/settings persist in this private profile. No game image is mounted.

This is a development host around the pinned PPSSPP GPL core, using $taskExecution and $taskGraphics.
Profiling is disabled by default. Runtime speed and inherited HLE contracts are not product-qualified.
Core license: LICENSE-core.txt; source/build identity is in prepared.json and its referenced build receipt.
Existing component terms and redistribution qualification remain with the pinned source checkout.
"@ | Set-Content -LiteralPath (Join-Path $taskProfileRoot 'README.txt') -Encoding UTF8
$taskObservations = Join-Path $taskProfileRoot 'OWNER-CHECKS.md'
if (-not (Test-Path -LiteralPath $taskObservations)) {
    @'
# XMB preview observations

All checks start unverified. Record Pass, Fail or Deferred and any notes below.
Use this private profile; no owner settings or game saves have been imported.

| Check | Result | Notes |
|---|---|---|
| Navigate several categories with keyboard/controller; release input and check it stops | Unverified | |
| Enter Saved Data Utility or another available item and return | Unverified | |
| Change a harmless setting, close/reopen this preview, and check persistence | Unverified | |
| Judge scrolling/input responsiveness and note visible stalls | Unverified | |
| Inspect icons, text and background for visible rendering problems | Unverified | |
| Listen for sound, crackling, dropouts or delayed effects | Unverified | |

Arrows navigate, Z confirms and X returns. Close the window to exit; use the same
shortcut to restart without resetting Registry/settings. Do not use Format or
Restore Defaults for this check. Report a failing screen/action rather than
repeating the entire checklist. This preview is not full hardware qualification.
'@ | Set-Content -LiteralPath $taskObservations -Encoding UTF8
}
[pscustomobject]@{
    Shortcut=$taskShortcutPath; Target=$taskReadback.TargetPath; Arguments=$taskReadback.Arguments
    WindowStyle=$taskReadback.WindowStyle; ApplicationLaunched=$false; RegistryRestaged=$false
} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $taskProfileRoot 'shortcut-provenance.json') -Encoding UTF8
Write-Output "Prepared without launching: $taskShortcutPath"
