# Memory-controller stage3 seed research

This note records the memory-controller writes in an initialization routine in the 01g 6.61 stage3 NAND IPL. They supply an explicit producer-compatible seed for the reboot/SysMem experiment. The previous stage's transfer into this routine is not proven here. This does not establish complete IPL execution, hardware reset values, protection-denial behavior, or side effects of `0xbc000044`/`0xbc000048`.

Generated evidence is in workspace-relative `build-recovery/stage3-memctl-seed-research/evidence.json` (one directory above the source repository), SHA-256 `929c995850203230e9356ad24eaa5fb14ced4a236566b655473358f2ca4362d1`. Input paths below are also relative to that workspace.

## Inputs

| Input | Size | SHA-256 |
| --- | ---: | --- |
| `dumps/firmware661/out/PSARDUMPER/nandipl_01g.bin` | 126976 | `e2d97ec2594e7f91ba93f90a93c6b75a56a66f69be1b6e5df5ca0fc4dc2bab59` |
| `dumps/firmware661/out/PSARDUMPER/stage3_nandipl_01g.bin` | 66016 | `88495418741143eabc1dea3a1c5a2604af8190424f5987ec2996f3e356d56dae` |
| `dumps/firmware661/out/PSARDUMPER/reboot_01g.bin` | 77320 | `89a0a8e97fd32c3087e1f183857a7b2180ed67004be22ad4b441530e9f8238f4` |
| `dumps/firmware661/root_profile_parity_verification.log` | 59660 | `0d0555d9e335277739bd2dba220db733f0da2ee9bcb47714c1022fb8a85d4348` |

The parity log records `ipl:/nandipl_01g.bin` as expanded, saved, decrypted, linearized at `0x040ec000`, stage2 unscrambled/decompressed, kernel keys decrypted, and stage3 decrypted/decompressed. The stage3 binary itself contains absolute `0x8860...` address material, so this note decodes the relevant block with stage3 runtime base `0x88600000`.

## Stage3 table sequence

The block at `0x88602758` has a normal function prologue. No internal stage3 J/JAL to `0x88602758` was found, so the safest label is externally entered stage3 init routine, not an internally proven callee. Once entered, the table sequence below is unconditional before the first post-table call.

| PC | File offset | Word | Effect |
| ---: | ---: | ---: | --- |
| `0x886027bc` | `0x27bc` | `0x3c04cccc` | begin forming `0xcccccccc` |
| `0x886027c0` | `0x27c0` | `0x348bcccc` | `t3 = 0xcccccccc` |
| `0x886027c8` | `0x27c8` | `0xac2b0000` | `0xbc000000 = 0xcccccccc` |
| `0x886027d8` | `0x27d8` | `0xac2b0004` | `0xbc000004 = 0xcccccccc` |
| `0x886027e8` | `0x27e8` | `0xac2b0008` | `0xbc000008 = 0xcccccccc` |
| `0x886027f8` | `0x27f8` | `0xac2b000c` | `0xbc00000c = 0xcccccccc` |
| `0x88602800` | `0x2800` | `0xac200030` | `0xbc000030 = 0` |
| `0x88602808` | `0x2808` | `0xac200034` | `0xbc000034 = 0` |
| `0x88602810` | `0x2810` | `0xac200038` | `0xbc000038 = 0` |
| `0x88602818` | `0x2818` | `0xac20003c` | `0xbc00003c = 0` |
| `0x88602820` | `0x2820` | `0xac200040` | `0xbc000040 = 0` |
| `0x88602828` | `0x2828` | `0x8d4a0044` | read `0xbc000044` |
| `0x8860282c` | `0x282c` | `0x7c0a3144` | clear bits 5..6 in `t2` |
| `0x88602838` | `0x2838` | `0xac2a0044` | delay-slot write `0xbc000044 = old44 & 0xffffff9f` |

The first post-table call is `0x88602834 0x0e182d15`, targeting `0x8860b454`; its delay slot is the `0xbc000044` write above.

## Post-table memory clear

The arguments for the first post-table call are directly derived from the nearby words:

| PC | Word | Effect |
| ---: | ---: | --- |
| `0x886027cc` | `0x3c0e8861` | `t6 = 0x88610000` |
| `0x886027d0` | `0x3c0d8863` | `t5 = 0x88630000` |
| `0x886027dc` | `0x25c40200` | `a0 = 0x88610200` |
| `0x886027e0` | `0x25ac6700` | `t4 = 0x88636700` |
| `0x886027ec` | `0x01843023` | `a2 = 0x88636700 - 0x88610200 = 0x26500` |
| `0x886027f0` | `0x00002821` | `a1 = 0` |

The callee at `0x8860b454` is a memset-like routine. This proves a zero fill of `0x88610200..0x886366ff` if the stage3 entry routine runs through this block. It does not prove a full 4-8 MiB RAM erase.

## Relationship to SysMem and hardware snapshots

The stage3 table gives a better producer seed than a synthetic all-`0xffffffff` assumption:

| Register | Stage3 value/effect | Later SysMem startup effect |
| --- | --- | --- |
| `0xbc000000` | `0xcccccccc` | reasserts `0xcccccccc` for current 4 MiB protected span |
| `0xbc000004` | `0xcccccccc` | reasserts `0xcccccccc` |
| `0xbc000008` | `0xcccccccc` | changes to `0xffffffff` |
| `0xbc00000c` | `0xcccccccc` | changes to `0xffffffff` |
| `0xbc000030..40` | zero | Main SysMem reasserts zero |
| `0xbc000044` | clears bits 5..6 | Main SysMem clears bits 5..6 again |
| `0xbc000048` | no access found in this stage3 block | SysMem writes `1` when extended kernel partition size is zero |

The read-only hardware snapshots `HW-MEMCTL-001-20260906` and `HW-MEMCTL-002-20260907` are current PSPLink/CFW state, not reset-state evidence. They match the stage3/SysMem zero state for `0xbc000030..40` and the masked value `0xbc000044 = 0x01ff009f`, but they show `0xbc000008/0c = 0` and `0xbc000048 = 0` in the live system.

## Limits

This evidence is enough to use the stage3 values as explicit producer-compatible initial state for the reboot/SysMem handoff model. It is not enough to model user-mode hardware-register apertures, denied-access exceptions, cache/protection ordering, or the hardware effect of `0xbc000048` beyond source-correlated extended-partition availability.

## Bounded runtime profile under validation

`stage3-01g-661-main-kernel-cf-v1` explicitly initializes the four table words
to `0xcccccccc`. Main/kernel aligned word stores may change C/F nibbles, with
each nibble covering 256 KiB of the first 8 MiB of physical Main RAM. Both
values preserve kernel read/write access. The table is checked on CPU loads,
stores, fetches, vectors, LL/SC preflight, cache operations and compiled memory
leases. User and ME accesses in this span remain unqualified even in F slots;
this is an implementation boundary, not a claimed hardware denial result.
Changing the table does not flush either cache. MMIO programming revokes host
dispatch and lease authority. Unprofiled behavior remains the prior baseline.

The first integration attempt rejected generic device DMA in this span. It
stopped earlier than SysMem: step 4,903, PC `0x88600b60`, instruction
`0xac25002c`, programming KIRK's source at `0xbde00002c` with physical scratch
address `0x08612e80`. This is evidence that the real reboot path requires KIRK
access to the protected range. It is not a hardware measurement of that access.
The runtime therefore identifies KIRK transactions separately from generic
device DMA. Admitting KIRK read/write through C/F slots is explicitly a
source-compatible inference pending the owned-buffer hardware experiment.
It retains physical backing access and scheduled completion: it does not make
CPU caches coherent. Other DMA masters remain unqualified in the covered span.

Host installation has separate authority. The launcher may inspect a seed's
previous physical word only after proving its range under the open installation
context; it still refuses to replace a nonzero word. That inspection must not
impersonate a guest DMA transaction.
