# SysMem memory-protection MMIO research

This note bounds the next reached SysMem startup device work for PSP-1000 / 01g firmware 6.61. It is based on the user's local firmware bytes, uOFW source correspondence, existing runtime diagnostics, and compatibility references. It does not claim hardware reset values, full memory-controller behavior, guest exception behavior, or XMB progress.

Generated evidence is in `build-recovery/sysmem-memory-protection-research/`:

- `evidence.json` SHA-256 `53c71338f37460f7a7e5219a94ba9dae5ef6dda711fd088689a88167ef7d0cad`
- `memory_protect_init_entry_and_ram_size_rmw.txt`
- `memory_protect_first_protection_write.txt`
- `sysmem_callsite.txt`
- extractor: `extract_sysmem_memory_protection_evidence.py`

The reproduced current-runtime commands were:

```powershell
& build-recovery\runtime\psp-runtime.exe --handoff build-recovery\sysmem-isolated\handoff.txt --output-dir build-recovery\sysmem-memory-protection-research\repro-unconfigured --budget 300
& build-recovery\runtime\psp-runtime.exe --handoff build-recovery\sysmem-isolated\handoff-ram-mode1.txt --output-dir build-recovery\sysmem-memory-protection-research\repro-ram-mode1 --budget 300
```

Both commands exited `2`, the runtime's architectural stop code. Current report identities:

| Report | Stop | Retired instructions | SHA-256 |
| --- | --- | ---: | --- |
| `build-recovery/sysmem-memory-protection-research/repro-unconfigured/last_run_report.json` | `memory_access_rejected` | 206 | `8ca92271eb1de10d466cf491bcf4e365f68db27b52c010d39d92b6b07faa75c8` |
| `build-recovery/sysmem-memory-protection-research/repro-ram-mode1/last_run_report.json` | `memory_access_rejected` | 227 | `73083e48450aebe295b08a4de32cf22ba804684bc1adef80245cd3d045cc8885` |

Input identities recorded by the evidence artifact:

| Input | Path | Size | SHA-256 |
| --- | --- | ---: | --- |
| Decrypted SysMem PRX | `../dumps/firmware661/out/F0/kd/sysmem.prx` | 87,956 | `8e91e1968d2608da5f752e47be72b92d54fac5274bb1dae2b54979340dde8af9` |
| Original reboot image | `../dumps/firmware661/out/PSARDUMPER/reboot_01g.bin` | 77,320 | `89a0a8e97fd32c3087e1f183857a7b2180ed67004be22ad4b441530e9f8238f4` |
| uOFW SysMem memory ops | `../refs/uofw/src/kd/sysmem/memoryop.c` | | `bf5cc8fc668f84faf4c4d229b2479e4e79200d981839f6392b8550a72c7392f1` |
| uOFW SysMem init/suspend | `../refs/uofw/src/kd/sysmem/sysmem.c` | | `f2c062b5459c1a5e43b2824f42cb57f4ee986ed18cd181a9ca7315dccccd49b0` |
| uOFW hardware names | `../refs/uofw/include/common/hardware.h` | | `eef014adb932aff78148809c51a431288d22713c60dea175038a34fd08ad9826` |
| JPCSP memory-access-control compatibility reference | `../refs/jpcsp/src/jpcsp/memory/mmio/MMIOHandlerMemoryAccessControl.java` | | `ebcd26c08f747442d0b4c6be4b072edb2045020c7dcce3d8bbcaf9e9be27146c` |
| JPCSP system-control compatibility reference | `../refs/jpcsp/src/jpcsp/memory/mmio/MMIOHandlerSystemControl.java` | | `acd0285301b996245bac25b5e59909d715a26e40fc5968734920ea43a2b47316` |

The isolated runtime reports use the locked profile SHA-256 `6455c6dac80a433559beb42b43ca85fddbcf243f12acbb9213980e62d6bd787d`. They load relocated SysMem at `0x88000000` with runtime relocated-image identity `sha256:relocated-image-v1:df429a99547648941186467f4b5311f3f9826bc640c430c7b1ce477183e2eb75`.

## Reached raw path

The unconfigured isolated SysMem diagnostic stops after 206 retired instructions. The first unsupported access is exactly:

| PC | Word | Access | Guest address | Meaning |
| --- | --- | --- | --- | --- |
| `0x8800a4dc` | `0x8c630040` | `lw v1,0x40(v1)` after `v1=0xbc100000` | `0xbc100040` | read RAM-size/system-control register |

With the explicit mode-1 RAM configuration attached, the same isolated diagnostic reaches 227 retired instructions. The first unsupported access moves to:

| PC | Word | Access | Guest address | Value source |
| --- | --- | --- | --- | --- |
| `0x8800a33c` | `0xaca40000` | `sw a0,0(a1)` after `a1=0xbc000000` | `0xbc000000` | `a0=0xcccccccc` in the trace before the fault |

The rejected access record's `value` field is not evidence for the store data; the instruction word and pre-fault register state are. The raw instruction stores `a0`, and the trace before `0x8800a33c` has `a0=0xcccccccc`.

The raw listings below show on-disk PRX words at their corresponding runtime addresses. They have not had relocation applied: absolute J/JAL encodings in these listings differ from the instructions installed by the native PRX loader. The reported faulting LW/SW words are unchanged by relocation and were independently checked against both the original ELF PT_LOAD bytes and runtime traces.

Raw disassembly around the RAM-size branch is:

```text
0x8800a4b8 0x0c003ef3 jal ...        ; sceKernelDipsw(10)
0x8800a4bc 0x2404000a addiu a0,zero,0x0a
0x8800a4c0 0x1440ff89 bnez v0,0x8800a2e8
0x8800a4c8 0x0c003ef3 jal ...        ; sceKernelDipsw(12)
0x8800a4cc 0x2404000c addiu a0,zero,0x0c
0x8800a4d0 0x1440ff85 bnez v0,0x8800a2e8
0x8800a4d8 0x3c03bc10 lui v1,0xbc10
0x8800a4dc 0x8c630040 lw v1,0x40(v1)
0x8800a4e0 0x7c030804 ins v1,zero,0,2
0x8800a4e4 0x080028be j ...
0x8800a4e8 0x34620001 ori v0,v1,1
```

The common path then writes the RAM-size word and enters the protection loop:

```text
0x8800a2f8 0x3c060080 lui a2,0x80
0x8800a300 0x00d0382b sltu a3,a2,s0
0x8800a308 0x00c7800b movn s0,a2,a3     ; clamp size to <= 8 MiB
0x8800a30c 0x3c01bc10 lui at,0xbc10
0x8800a310 0xac220040 sw v0,0x40(at)    ; writes 0x00000001 in the diagnostic
0x8800a314 0x0090102b sltu v0,a0,s0     ; a0=0x001fffff
0x8800a318 0x1040000b beqz v0,0x8800a348
0x8800a31c 0x3c05bc00 lui a1,0xbc00
0x8800a328 0x3524cccc ori a0,t1,0xcccc  ; a0=0xcccccccc
0x8800a334 0x02068021 addu s0,s0,a2     ; subtract 0x00200000
0x8800a338 0x0070502b sltu t2,v1,s0
0x8800a33c 0xaca40000 sw a0,0(a1)       ; first protection write
0x8800a340 0x1540fffc bnez t2,0x8800a334
0x8800a344 0x24a50004 addiu a1,a1,4
```

At the reached run, `s0=0x00400000` before the loop. If the first four protection words are admitted and no other boundary appears first, source and raw code predict the following writes:

| Order | Register | Value | Basis |
| ---: | --- | --- | --- |
| 1 | `0xbc100040` | `(old & 0xfffffffc) | 1`, currently `0x00000001` | raw PC `0x8800a310`, uOFW `memoryop.c:13-18` |
| 2 | `0xbc000000` | `0xcccccccc` | raw PC `0x8800a33c`, uOFW `memoryop.c:22-27` |
| 3 | `0xbc000004` | `0xcccccccc` | same loop, current size `0x00400000` |
| 4 | `0xbc000008` | `0xffffffff` | uOFW `memoryop.c:39-41` |
| 5 | `0xbc00000c` | `0xffffffff` | uOFW `memoryop.c:39-41` |

The raw Main-core path then reaches additional non-protection registers:

| Register | Raw/source operation | Status |
| --- | --- | --- |
| `0xbc000048` | write `1` when `extSize == 0` | side effect unknown; not covered by current production candidate |
| `0xbc000030/34/38/3c/40` | write `0` on Main CPU | side effects unknown; not covered by current production candidate |
| `0xbc000044` | read-modify-write clearing bits `5..6` on Main CPU | read-before-write seed and side effects unknown; not covered by current production candidate |

The Main/ME branch depends on `mfc0 $v1,$s6,0` at `0x8800a3c8`. The source names this `pspCop0StateGet(COP0_STATE_CPUID)`. The table above is the Main-core path only. ME behavior writes different values to `0xbc000030/34/10..2c` and clears different bits in `0xbc000044`; it is not on this diagnostic path.

## Register meanings supported by source

uOFW names `0xbc100040` as `HW_RAM_SIZE` and defines mode constants 1 for 32 MiB and 2 for 64 MiB in `hardware.h:12-27`. The actual diagnostic needs only mode 1. The current `BootMemoryController` behavior is therefore correctly bounded as an explicit mode-1 input; it is not a hardware reset claim. The broader source shows later SysMem functions opening and closing memory size by changing only low bits of `0xbc100040` (`memoryop.c:75-124`), but changing visible RAM extent in the emulator still requires a separate bus-map contract.

uOFW `MemoryProtectInit` writes four protection words starting at `0xbc000000`, clamping the initialized protected span to 8 MiB (`memoryop.c:19-41`). uOFW `sceKernelSetDdrMemoryProtection` independently gives the indexed update structure (`memoryop.c:126-145`):

- each part is 256 KiB: `part = ((addr & 0x1fffffff) >> 18) & 0x1f`
- each 32-bit register covers eight parts: `0xbc000000 + (part / 8) * 4`
- each part occupies one four-bit slot: `(part % 8) * 4`
- the source writes `(old & ~(0xf << partLo)) | (set << partLo)`; it does not mask `set` to a low nibble at this site, so the caller-side constraint on `set` remains a source audit/hardware question unless separately proved

[YAPSPD's hardware-register notes](https://hitmen.c02.at/files/yapspd/psp_doc/chap8.html) identify the same four words and describe the slot bits as user read, user write, kernel read, and kernel write enables. The source table in that document has some printed range-end typos, but its 256 KiB grouping matches uOFW's shifts and strides. JPCSP stores these four words as `memoryProtection[0..3]`, and treats `0xbc100040` low bits as RAM-size mode, but those emulator choices are compatibility evidence, not hardware proof.

For the current 01g SysMem diagnostic, the source-derived table after `MemoryProtectInit(size=0x00400000, extSize=0)` is:

| Physical RAM range | Register/slots | Value | Source-backed permission interpretation |
| --- | --- | --- | --- |
| `0x08000000..0x083fffff` | `0xbc000000` and `0xbc000004`, all slots | `0xc` | kernel read/write bits set; user read/write bits clear |
| `0x08400000..0x087fffff` | `0xbc000008` and `0xbc00000c`, all slots | `0xf` | kernel/user read/write bits set |
| outside first 8 MiB | not covered by these four words | unchanged | do not infer coverage from these registers |

That bit meaning is enough to keep the current Main/kernel startup accesses allowed after the table is written. It is not enough to emulate denied guest faults, cache transition ordering, reset values, DMA gating, or broader hardware behavior.

## Bounded implementation recommendation

The current production candidate should be narrower than a general memory-controller implementation:

1. Keep the existing explicit mode-1 handling for physical `0x1c100040`. It may read the seeded word and admit the reached reassertion of mode 1. Any mode transition that would resize/remap RAM should continue to reject until a bus-map contract exists.
2. Add only the four protection-word registers at physical `0x1c000000`, `0x1c000004`, `0x1c000008`, and `0x1c00000c`. Admit aligned 32-bit Main/kernel uncached scalar reads/writes. Other widths, cached aliases, user-mode MMIO, ME accesses, vector paths, and instruction fetches remain rejected.
3. Store these four words and derive the 32 four-bit permission slots for physical `0x08000000..0x087fffff`. For the current startup path this only establishes that Main/kernel accesses in those slices are not rejected by the model after `0xc` or `0xf` has been programmed.
4. Do not implement `0x1c000010..0x1c00002c` or `0x1c000030..0x1c000048` as generic stateful registers yet. The raw path predicts later writes, but write value plus source names do not prove their side effects. `0x1c000044` also needs an initial read value before the Main-core RMW can be admitted without inventing state.
5. For unqualified denied permissions, cached accesses during permission transitions, and any agent other than Main CPU scalar access, reject before side effects at the model boundary. Do not synthesize guest exception state until denied-access hardware behavior is measured or specified.
6. Include validity bits, raw protection words, derived slots, explicit seed identities, and enforcement mode in checkpoints. Do not include host pointers or wall time.
7. Compose this controller with KIRK through an aggregate/routed `MmioDevice` or equivalent platform device. The current native boot wiring intentionally keeps `kirk_runtime` and `ram_configuration` mutually exclusive, so another single standalone endpoint would block the next combined producer path.

With this candidate, the next expected frontier should advance past the first `0xbc000000` write and probably through the first four protection words. It may then stop at `0xbc000048`, `0xbc000030`, or `0xbc000044`; those are real remaining non-protection register effects, not covered by this recommendation.

## Remaining hardware/source questions

These must remain open before claiming full protection-device fidelity:

- reset/initial values for `0xbc000000..0xbc000048`, especially read-before-write `0xbc000044`
- side effects of `0xbc000048`, `0xbc000030..0x40`, and `0xbc000044`
- caller constraints for `sceKernelSetDdrMemoryProtection`'s unmasked `set << partLo`
- exact denied-access behavior: exception type, `Cause`, `BadVAddr`, `EPC/BD`, and side effects
- whether a valid cached line can be read or written after permissions change, and how dirty-line eviction interacts with protection
- whether KIRK, DMAC, GE, ME, or other bus masters are gated by the same protection table
- whether `0xbc100040` upper bits have hardware identity fields beyond the explicit mode seed used here

A hardware probe should target those questions only when a later reached path depends on them. It should not be required for the current four protection-word writes or for the source-backed 256 KiB slot indexing.
Root independently reran both isolated commands with the current native runtime and reproduced the exact report hashes above. `build-recovery/sysmem-memory-protection-root/verification.json` records that comparison. This accepts the research findings and unresolved boundaries; it does not admit additional production MMIO behavior.
