# PSPLLR synthesis group: original counterpart unavailable

PLAN A3, `beads-tud.30.17.4`. The fresh movie-failure validator directed one
`sceSasCore` counterpart viability check before implementing selection.
The native service remains unchanged. **No original synthesis counterpart or
selector is promoted.** This is a failed source-admission result, not a new
native synthesis defect or a performance result.
[Evidence index](reference-results/PSPLLR-SAS-COUNTERPART-VIABILITY-20261028.json).

The retained `route-services-19-native` 36-second profile contains3,461
`__sceSasCore` calls,3,460 end-flag reads,38 voice/ADSR/key-on calls and1,638
pitch/volume calls. It exercises native VAG synthesis; no SAS ATRAC voice call
is observed. Existing title/PCM evidence is reused. No game was run for this
item, and these counts do not qualify audio quality, A/V or matched performance.

The owned disc's6,832-byte `sc_sascore.prx` is read at its pinned ISO extent,
without copying or modifying the ISO. Its64-byte SCE wrapper is removed in a
private copy. The pinned Jpcsp PRX/KIRK implementation decrypts it to a13,120-byte
ELF, module `sceSAScore`, version1.03. A bounded PT_LOAD/import/export audit
identifies these dependencies:

| Library | Imported NIDs |
|---|---|
| `sceMeCore_driver` | `3D5F109C` |
| `sceMeMemory_driver` | `C86500E3`, `5AD660FA` |
| `UtilsForKernel` | `B435DEC5`, `34B9FA9E`, `BFA98062` |
| `ThreadManForKernel` | `D6DA4BA1`, `28B6489C`, `3F53E640`, `4E3A1105` |

The actual `__sceSasCore` body loads command`0x100` and calls the ME command
import at relativePC`0x218`; the mix variant loads`0x101` and calls it at`0x598`.
The imported stub is at`0x20fc`. The original library does not contain the
complete synthesis job. The current adopted domain registers native
`sceSasCore` and always hooks the module; it has no SAS disable flag. A bounded
scan of all200 immediate `Core/HLE` C++/header files finds neither required ME
provider nor the disc/6.61 ME NIDs. Forcing the original module would leave its
ME command/memory imports unresolved; no such game launch is necessary.

The owned6.61 SAS ELF is separately identified in the existing input manifest.
It imports analogous `sceMeCore_driver`/`sceMeMemory_driver` operations; it is a
different version, not a substitute that has passed. The owned `me_wrapper.prx`
adds Sysreg, DDR, interrupts, kernel services and other device dependencies.
Simply loading these files is not a runnable synthesis closure. The external
Jpcsp command HLE explicitly calls its native `__sceSasCore` implementation;
using that loop would not establish an independent original synthesis floor.
No working original SAS/ME consumer has been established in our strict runtime.

The private crypto audit initially failed because the reference's global module
bootstrap constructed display classes without their native library. A limited
crypto-only bootstrap avoids constructing the display; its first attempt omitted
the reference's `PreDecrypt.init`, then the corrected bootstrap succeeds. All
attempts and reservations are retained. Original donor PRX/KIRK/semaphore
algorithms remain unchanged. Decryption and import inspection execute no SAS
guest instructions and are not LLE correctness evidence.

The exact prerequisite is an original ME command/memory/synthesis closure that
can run within the existing single memory/kernel/UID/scheduler domain, with its
versioned imports, buffers, ownership, continuation and completion preserved.
Future native replacement must retain the caller-visible core/voice state,
output PCM, returns/errors, waits, memory lifetime and relevant timing. Do not
route the alleged original selection back through native synthesis, silently
fall back, or introduce a second kernel. Decoder dependencies beyond the reached
VAG workload remain unqualified; no exhaustive decoder comparison was attempted.

All nine parked WIP hashes and34 ATRAC source/private pins still match. Existing
builds, owner/native saves, genuine XMB and GoW remain preserved. No framework
runtime source, service policy, default, shared donor cache, owner session or
window was changed. Private evidence is small and retained for review/future
closure work; there is no new game build, ISO copy or native progress save.
Final LLE/native comparison remains required and deferred.

Fresh `terra_validate_a3_sas` PASS-failure-disposition independently verifies400
checks, including a fresh reserved decrypt and independently parsed imports and
actual command calls. Root reproduces all400 checks in a fresh reserved output.
Beads and PLAN explicitly defer this unresolved original ME closure; no success
PR or selector promotion. The validator directs ONE A4 executable boundary
inventory/admission contract, rejecting unavailable original/whole-game LLE
requests before output/lifecycle changes. No A5, gameplay or strict-boot excursion.
PLAN remains the sole execution queue.
