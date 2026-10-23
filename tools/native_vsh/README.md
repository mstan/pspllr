# Genuine providers on the native Kernel

This is a bounded consumer of the retained native game's `Runtime`, `Kernel`
and guest memory. It does not attach the separate `NativeServices` allocator.
The real PAF, common-util and VSH images return successfully. With the
key family selected, the reached Registry Open/category/integer-key/close
sequence also succeeds. With the RTC family and build-selected bridge
registration adapter, it now stops at `sceVshBridge::0xC949966C` after8,857
fetches. Without the bridge adapter the same family stops at DB7C3D5A after8,833.
The default Registry-family caller guard remains a separate earlier stop.
There is no native XMB frame yet.

Add `--bridge-registration-profile` to select the bounded registration adapter.
Add `--power-wakeup-profile` alongside it for the paired C949966C/BA566CD0
state-write subset. [Power results](../../docs/POWER_WAKEUP_RESULTS.md) record
its conditional scope and controls. The genuine consumer then stops at
61001D64 with zero frames; this does not qualify the whole provider prefix.
Its [original/native comparison](../../docs/VSH_BRIDGE_REGISTRATION_RESULTS.md)
checks three slot/error cases twice. This conditional level-8 contract does not
qualify original ThreadMan permissions or callback delivery. Unknown providers
still stop, and the inherited whole provider prefix remains unqualified.

Use the owned, decrypted ELF inputs recorded in the private source manifest.
All capsules, segments, build products and reports must remain in ignored F:/G:
storage. The capsule exporter refuses an existing output directory. It stages
and links only; it never executes the modules.

```powershell
$env:TEMP = "$work\tmp"
$env:TMP = $env:TEMP
& .\build-native-services\runtime\src\native_services\psp-native.exe `
  --prx "$owned\vshmain.elf" --load-address 0x08804000 `
  --module "$owned\paf.elf@0x08900000" `
  --module "$owned\common_util.elf@0x088c0000" `
  --output-dir "$work\capsule" --stage-only
python tools/native_kernel/build_family.py --candidate $candidate `
  --link-inputs $frozenLinkInputs --output "$work\family"
python tools/native_vsh/build_and_run.py --family-build "$work\family\receipt.json" `
  --capsule "$work\capsule" --output "$work\consumer"
```

The current host family declares `explicit-flash-mounts-v1`; rebuild it before
using the current consumer. To supply owned Registry files, add
`--flash1-root <owned-flash1-directory>` to `build_and_run.py`. The runner copies
only `registry/system.dreg` and `registry/system.ireg` into the new private output,
binds that copy to the same Kernel's flash1 root, and records source and staged
hashes before/after execution. Original inputs remain untouched. Disc and
memstick roots are separate output directories. Staging alone does not
implement or qualify a Registry API; the separately selected family and its
bounded result are described below.

The Kernel previously sent flash1 file requests to the disc root. The selected
family now routes flash0 to its existing flash root and flash1 to an explicit
root; unconfigured flash1 stops instead of reading a disc alias. Check this
through the actual file dispatcher without launching a game or GPU:

```powershell
python tools/native_vsh/run_mount_contract.py --family-build "$work\family\receipt.json" `
  --output "$work\mount-check"
```

The fixture makes four devices contain different bytes at the same relative
path, checks open/read/close and EOF guards, and rejects a private binary that
restores the old flash1/disc alias. This is host-storage routing evidence, not
original PSP IoFileMgr equivalence.

For a rejected provider link, the native-services runner's normal
`last_run_report.json` now includes `module_link_committed` and per-symbol
`module_link_errors`. A function-link rejection takes precedence over the
uncommitted-variable count in both normal and stage-only diagnostics. The
Registry fourth-provider attempt currently rejects syscall exports; it is not
evidence of missing variable providers or missing capsule export records.

The consumer checks every staged segment and its structured/text manifests,
reserves module spans in the same allocator, and starts the initializers in a
native loader thread with explicit VSH attributes. Provider-to-provider calls execute original code. Host imports
use the actual native dispatcher; unknown imports stop. The bounded interpreter
checks executable file-backed ranges and records a private instruction/import
ring. Registry input snapshots are private bring-up evidence, never public
firmware artifacts. Exit 2 denotes an explicit stop, not a completed XMB boot.

The build uses a consistent rebuilt host-header closure. It preserves the
existing game and generated archive. The 4,096-instruction interpreter chunk is
a host scheduling granularity, not a faster guest clock or performance claim.
The current VSH consumer is not a renderer or audio qualification runner.

The reached PSP-1000 profile has a runnable original-firmware comparison:

```powershell
python tools/pspref/sysmem/run_reference.py --reference-root $qualifiedReference `
  --family vsh-profile --seconds 120 --output "$work\reference"
python tools/native_vsh/run_profile_contract.py --family-build "$work\family\receipt.json" `
  --reference "$work\reference\reference.json" --output "$work\profile-pair"
```

Repeat with fresh output directories. This compares six calls: caller user
level, privileged model query, primary-user partition size, the reached SDK
setter, its readback and the compiler setter with VSH's actual value. Native
calls execute on the same selected Kernel/profile as the provider consumer.
The tool also injects a wrong model result, which must be rejected. The original
driver runs these six calls plus the existing 35 allocator cases; its raw
instruction witness and firmware stay private. The reference's tested calls
allow neither host syscalls nor emulator instructions.

Supported starting state is the owned PSP-1000 profile with a scheduled loader
caller configured with VSH attributes (user level 4), legal pointers and no
pending asynchronous work. Original calls are fixture-injected at the VSH
module-start boundary, not captured as six natural VSH call sites. SDK version
`0x06060110` is established by the guest before readback; there is no invented
reset seed. The getter rejects readback before that write. A mismatched SDK
version is explicitly unsupported; original firmware asserts for the tested
incompatible version. No ownership, callback or wait is created by these calls.
Returns, ABI including K1, and continuation compare exactly; private kernel
storage and instruction histories do not. This does not qualify the other
imports already implemented by the donor, registry, contention, callback/time
ordering or XMB performance.

See [results](../../docs/NATIVE_VSH_KERNEL_RESULTS.md) and the sole queue in
[PLAN.md](../../PLAN.md).

The separate `--registry-family` host build has a bounded handle comparison
and retains the required GPL source and notices. The default family still
stops the genuine consumer at Open's VSH-role guard. The separately selected
`--registry-worker-caller` candidate passes Registry Open and reaches
`/CONFIG/SYSTEM` OpenCategory. Adding `--registry-category-family` selects a
third candidate that parses the owned Registry image and passes this one
category Open. It then reaches `sceReg` NID `0xc5768d02`, a
`GetKeyInfoByName` request for `exh_mode`, and stops because that operation is
unsupported. This is not original ThreadMan equivalence and does not qualify
attribute inheritance, general caller permissions or Registry key lookup. The
worker's exact-attribute and mapped-PSP-RAM checks remain specific to the
comparison candidate. The consumer reached 8,686 instruction fetches and
rendered zero frames; no XMB navigation follows. Raw whole-consumer reports
vary with host time and are not canonical byte-identical replays. See the
[worker-caller evidence](../../docs/REGISTRY_WORKER_CALLER_RESULTS.md),
[category evidence](../../docs/REGISTRY_CATEGORY_RESULTS.md), and
[category receipt](../../docs/reference-results/REGISTRY-CATEGORY-CONTRACT-20261023.json).
To select category support, add `--registry-family --registry-worker-caller
--registry-category-family` to the `tools/native_kernel/build_family.py`
command above. The default `--registry-family` build remains available for the
retained VSH-role guard control.

Adding `--registry-key-family` to all three selectors passes the reached
`exh_mode` metadata/value calls and both closes. This candidate matches the
bounded original nine-call sequence, including short-buffer and missing-key
effects, and rejects result/value/guard mutations. Genuine VSH now stops at
`sceRtcRegisterCallback` (`0xfb3b18cd`) after 8,801 fetches. There are still
zero rendered frames. See the [key results](../../docs/REGISTRY_KEY_RESULTS.md)
and [receipt](../../docs/reference-results/REGISTRY-KEY-CONTRACT-20261023.json).

The separately selected `--rtc-registration-family` adds the conditional RTC
registration pair. The genuine consumer returns zero from that call, then stops
at `sceVshBridge::0xDB7C3D5A` after 8,833 fetches; the retained family control
stays at RTC after 8,801. There is no XMB frame. Callback creation is a declared
input provider and direct Notify/Delete/Check remain explicit stops. See the
[RTC results](../../docs/RTC_REGISTRATION_RESULTS.md) for qualification limits
and [commands](../pspref/rtc/README.md) for the source-selected family/pair.
