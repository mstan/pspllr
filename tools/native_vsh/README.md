# Genuine providers on the native Kernel

This is a bounded consumer of the retained native game's `Runtime`, `Kernel`
and guest memory. It does not attach the separate `NativeServices` allocator.
The real PAF, common-util and VSH images all return successfully; the first
registry call remains an explicit stop. There is no native XMB frame yet.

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
