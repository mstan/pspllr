# Bounded VSH Power state contract

The build-selected native `C949966C` replacement matches two fresh original
firmware runs through the existing Kernel scheduler and import dispatcher.
Both linked wrong-return and omitted-write faults are rejected. Genuine VSH
then follows its successful return and stops at `sceVshBridge::61001D64` after
8,871 fetches; two selected runs agree on the recorded frontier fields. The
Power-disabled control retains the previous C949 stop at8,857. All three
initializers still return zero. There is no native XMB frame.

The exercised request is the consumer's actual `[0x28,0,0,0,0]` tuple on a
level-8 worker. Original C949 calls `scePower_driver::BA566CD0`; that four-word
body stores the first argument into its private module word and returns zero.
The loaded store immediate is decoded with its relocated LUI and checked
against the owned PT_LOAD range. The store executes in the `JR` delay slot.
Native state holds the logical value after the call and is explicitly invalid
before its first write. This supplies no reset seed, power-device behavior or
implementation of the other Power exports.

The runnable original reference uses `Processor.step` on the same already
scheduled RuntimeThread, CPU bank, owned stack and module GP. It selects that
backend before the first validated instruction of the authored caller, then
executes its real JALR/delay,18 original C949 instructions, the original Power
body and the caller continuation. Each positive records38 top-level steps and
46 guarded instruction fetches, including delay slots. No CPU snapshot is
copied between threads. The bounded route avoids the reference compiler's
function substitution and code-generation failure.

Dependencies are explicit: pinned HLE loader/SysMem/ThreadMan establishes the
caller. At the exact verified GetUserLevel syscall slot, the fixture invokes
the pinned HLE method directly, observes raw4, and supplies8 as the conditional
permission input before the original branch. The Power import's HLE stub is
replaced by a checked jump to the owned original export. Neither tested body
is a success stub. Original ThreadMan permissions, the syscall exception path,
callback lifetime/delivery and the inherited Power04B provider remain
unqualified. The Power module initializer is not run.

The native adapter collapses this synchronous operation into one import. It
uses the current Kernel's level and preserves its own caller registers, stack
argument and continuation. Private addresses, UID numbers and internal attr
normalization may differ. No wait or callback is observed in this leaf; this
does not qualify general scheduler or guest-time behavior. One authoritative
Kernel/memory/UID/scheduler domain remains in each process.

Root reproduced both original runs, both specific rejection probes, both
native pairs and the fresh default registration pair. The default registration
Java remains byte-identical to its earlier qualified fixture. Root additionally
rejected22 observation mutations and five malformed numeric witnesses,
including missing completion, wrong ownership, broken caller link and missing
Power delay-slot evidence. Altering captured returns or logical state causes
the comparison to fail; expected effects come from original observations.

The [structured receipt](reference-results/POWER-WAKEUP-CONTRACT-20261023.json)
pins all sources, original/native reports, injected faults and consumer runs.
Raw reports vary in host identity/time fields; no byte-identical replay claim
is made. No game, GPU or PSP hardware ran for this integration. Full game
playtests remain suspended and all product/performance gates remain open.

From the worktree root, use fresh G: output directories:

```powershell
$env:TEMP = 'G:\Temp\Codex\psprecomp\native-resume-20261023\tmp'
$env:TMP = $env:TEMP
$py = 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe'
& $py -X utf8 -B tools/pspref/vshbridge/run_reference.py `
  --reference-root 'F:\Projects\psprecomp\jpcsp-reference\20260907-02' `
  --family power-wakeup --seconds 30 `
  --output 'G:\Temp\Codex\psprecomp\vsh-power-wakeup-20261023\repro-01'
& $py -X utf8 -B tools/pspref/vshbridge/run_native.py `
  --family power-wakeup `
  --family-build 'G:\Temp\Codex\psprecomp\rtc-native-family-20261023\family-root-01\receipt.json' `
  --reference 'G:\Temp\Codex\psprecomp\vsh-power-wakeup-20261023\repro-01\reference.json' `
  --reference-receipt 'G:\Temp\Codex\psprecomp\vsh-power-wakeup-20261023\repro-01\receipt.json' `
  --output 'G:\Temp\Codex\psprecomp\vsh-power-native-20261023\repro-01'
```

The native runner builds all three variants and requires the two defects to
fail comparison. Original `--inject-power-target-mismatch` and
`--inject-helper-word-mismatch` each require a fresh output; CLI0 means the
expected rejection was verified, not that the corrupted call succeeded.

For the bounded genuine consumer, add `--power-wakeup-profile` alongside
`--bridge-registration-profile` to
[the native VSH builder](../tools/native_vsh/build_and_run.py). Omit only the
Power flag for the recorded control. Child exit2 is an explicit unsupported
stop, not an XMB boot. The next61001D64 call remains unsupported: the reference
HLE implementation is an unimplemented return0 placeholder, not qualifying
evidence for that request.
