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
