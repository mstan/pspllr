# Original RTC callback reference fixture

`run_callback_reference.py` runs the pinned original `rtc.prx` on a scheduled
Jpcsp PSP thread and records original PRX instruction traces, callback state,
return values, and a RAM window verified against the PRX PT_LOAD headers. RTC
Register/Unregister HLE exports are rejected; those tested calls must execute
the original loaded PRX instructions. The Java bridge keeps the historical
`RegistrySubsystemReference` class name because the existing pinned overlay
builder expects it.

The observations cover module start, forged and non-callback registration,
two same-owner callback registrations and removals, duplicate/forged removal,
and provider cleanup. The runner checks that invalid calls preserve the
observed callback/RAM state; valid registration stores the observed callback
UID and increments its pending notification count with argument zero; removal
clears that UID while preserving the pending notification. The callback leaf
is not executed, so this does not qualify delivery behavior or callback
scheduling.

The RTC image SHA-256 and both PT_LOAD headers are checked. The sampled
`text_start + 0x46f0` window is wholly within the loaded second PT_LOAD data/BSS
segment. The fixture also checks Jpcsp's runtime text/data addresses and sizes
against those headers before using the window.

All imported dependencies are source-pinned HLE providers in the receipt. A
narrow Syscon dependency group supplies initialized scratchpad, clock, and
alarm state for this CPU-only fixture; those values and hardware/reset/clock
semantics are unqualified. The fixture is not original ThreadMan execution,
an LLE firmware boot, a PSP hardware result, or a general RTC contract. It
does not exercise duplicate registration because the required pinned Syscon
alarm query is an unimplemented constant-zero provider. Rejected
`sceSysconWriteAlarm` stops before that provider method invocation, but
module-start initializer effects have already happened; no rollback or
side-effect-free claim is made.

Use a fresh output directory on G: for every invocation. For example, from
the repository root in PowerShell:

```powershell
$scratch = 'G:\Temp\Codex\rtc-callback-reference'
$task = Join-Path $scratch 'positive-01'
$env:TEMP = Join-Path $scratch 'bootstrap-tmp'
$env:TMP = $env:TEMP
$env:TMPDIR = $env:TEMP
New-Item -ItemType Directory -Force -Path $env:TEMP | Out-Null
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -X utf8 -B `
  tools/pspref/rtc/run_callback_reference.py `
  --reference-root F:\Projects\psprecomp\jpcsp-reference\20260907-02 `
  --output $task
```

The expected-negative selectors are `--deny-writealarm`,
`--inject-helper-word-mismatch`, and `--invalid-deny-nid`. Each requires a
structured matching error report, no timeout, and the expected Java exit code
before the runner exits successfully. `--smoke-only` builds the pinned
overlays and checks the JSON serializer without starting the reference run.
Use a new `$task` output path for each run; for example, repeat the command with
`negative-writealarm-01` and append `--deny-writealarm`, use
`negative-helper-01` with `--inject-helper-word-mismatch`, or use
`negative-invalid-nid-01` with `--invalid-deny-nid`.

The tracked fixture and runner are GPL-3.0-or-later. Generated Java is derived
from the GPL Jpcsp reference and remains under its pinned source identity.

## Selected native handler comparison

`run_native.py` consumes one complete positive report and receipt, then calls
the selected `sceRtc` handlers through `Runtime.invoke_import` in a separate
native Kernel. The selected family must include Registry handle, worker,
category, integer-key, and `rtc-registration-candidate-v1` capabilities. Its
builder selection is `--registry-family --registry-worker-caller
--registry-category-family --registry-key-family --rtc-registration-family`;
the RTC selector is separate from the default family.

The native driver starts a VSH-class parent, creates and starts a child with
the observed request attribute `0x00104000`, then creates two callback input
records through the native ThreadMan import on that scheduled child. It feeds
the eight original Register/Unregister calls in observed order. Callback and
worker IDs are translated by role; the remaining original argument words are
preserved. The comparison checks the logical registered callback slot,
callback existence/owner/function/common argument, pending state as implied by
the observed notification count, notification count and argument, return
values, order, and native call ABI. Creator GP is recorded against the native
worker context. Other private RTC data-layout bytes are not compared.

These callback records are native fixture inputs. This pair does not qualify
original ThreadMan creation/deletion, callback delivery, duplicate
registration, asynchronous scheduling, PSP hardware RTC behavior, or a full
firmware/game boot. The negative variants rebuild the selected source with a
single handler mutation (wrong return, omitted notification, or cleared
pending state); each must be rejected by the observed comparison.

Use a fresh output directory on G: for every run. For example:

```powershell
$base = 'G:\Temp\Codex\rtc-native'
$task = Join-Path $base 'positive-root-02'
$env:TEMP = Join-Path $task 'tmp'
$env:TMP = $env:TEMP
$env:TMPDIR = $env:TEMP
$env:PYTHONPYCACHEPREFIX = Join-Path $task 'pycache'
New-Item -ItemType Directory -Force -Path $env:TEMP,$env:PYTHONPYCACHEPREFIX | Out-Null
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -B `
  tools/pspref/rtc/run_native.py `
  --family-build 'G:\Temp\Codex\psprecomp\rtc-native-family-20261023\family-root-01\receipt.json' `
  --reference 'G:\Temp\Codex\rtc-public-20261023\positive-root-02\reference.json' `
  --output $task
```

Repeat with `positive-root-03` and a new output directory to use the second
fresh original report. The runner redirects Python, SDL, and WSL scratch paths
under that output tree, sets `RT_GE_GPU=0`, and uses one software GE worker.
The native dispatcher source is MIT-licensed; the selected RTC handler source
and its donor notice are retained and hash-recorded by the family receipt.
