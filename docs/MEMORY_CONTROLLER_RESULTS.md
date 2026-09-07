# PSP memory-controller observations

On 2026-09-06 the connected PSP-1000, running 6.60ME-1.6 and PSPLink 3.2.1,
returned two identical read-only snapshots:

| Address | Current value |
|---|---|
| `0xbc100040` | `0x30000001` |
| `0xbc000000` | `0xcccccccc` |
| `0xbc000004` | `0xcccccccc` |
| `0xbc000008` | `0x00000000` |
| `0xbc00000c` | `0x00000000` |
| `0xbc000044` | `0x01ff009f` |

These are current values, not reset-state evidence. In particular, the two
zero protection words differ from values written during the source-backed
startup sequence; the snapshot does not establish permission enforcement or
register-write side effects. The reached canonical SysMem read of
`0xbc100040` can consume the measured full word as an explicitly labeled
experimental input. Its upper bits must be preserved by the existing mode-1
reassertion behavior.

GPT-5.5 high prepared [the probe](../tools/psp/memory_controller_snapshot/README.md).
Astra required an exact linked-leaf contract, rebuilt it independently,
reproduced 12 host tests including instruction-mutation rejections, and
inspected the actual linked caller and all 28 leaf instructions. The 3,202-byte
PRX has a 1,980-byte load extent and reads only these six words. Its stores
target its own record and stack; output uses an exclusive host0 file. No MMIO,
flash or Memory Stick writes occur. Both independent builds match byte for byte.

The capture returned 480 bytes under module UID `0x04064a2d`. Explicit stop and
unload returned zero. Pre/post module and memory logs are byte-identical, and
PSPLink still responds. Root independently unpacked every raw field, matched
all source/profile hashes and UID, and checked both snapshots and cleanup.

- Raw SHA-256: `d7c63c4d7ec7f68ced47e850e51de7a3e319473eef05864675f3e7373850bdc8`.
- Normalized SHA-256: `f4d63d710b47509ee6a96a15abb3c920e7c74cb0f194d0cc8659973580c7c941`.
- PRX SHA-256: `ff6938d847782d796e3ee4a944dbd9ef9c5c9992c1ec851105a32a8e4df41c1d`.
- [Lossless owned raw export](hardware-results/HW-MEMCTL-001-20260906.raw.json).
- [Independent root review](hardware-results/HW-MEMCTL-001-20260906.review.json).

The external package `../psp-probe-host/memory-controller-snapshot-20260906-01`
preserves `source`, `root-source`, `build_final.sh`, `build_root.sh`, build logs,
the exact source reference, and `capture-01`. Broader open questions remain in
[the source research](SYSMEM_MEMORY_PROTECTION_RESEARCH.md).

## Additional startup-register snapshot

The 2026-09-07 v2 capture adds `0xbc000030/34/38/3c/40/48`, still using two
read-only snapshots. The original six values are unchanged. All six added
registers read **zero** in both snapshots. This supports current-state seeds
for the five zero reassertions at `0x30..0x40`; it does **not** make SysMem's
subsequent `0xbc000048 = 1` a reassertion. That transition still needs a bounded
source-backed effect contract. The real PSP was not subjected to that write.

Root independently rebuilt the 3,298-byte PRX, matched all four artifact hashes,
reproduced 16 host tests, inspected the actual linked caller and 52-instruction
leaf, and unpacked every field of the 576-byte record. The two 100-byte rows
stay inside the owned record. UID `0x04064a41` stopped/unloaded with status zero;
pre/post module and memory logs are byte-identical, and PSPLink responds.

- Raw SHA-256: `80a851f3f1f41abbc8b85b4ca07832e93e9b15884e99fc1478fe1acc42306d53`.
- Normalized SHA-256: `fb7fbcfa7a0f6ff5c22275cd8fc8a867747c9d35da64f942bfc9a5f81849d662`.
- PRX SHA-256: `a0b480563a440c25a817def8c74893ccdbda6d2dacf2e7eff1812aa429556334`.
- [Lossless owned raw export](hardware-results/HW-MEMCTL-002-20260907.raw.json).
- [Independent root review](hardware-results/HW-MEMCTL-002-20260907.review.json).

The same external package preserves `source-capture02`, `root-source-capture02`,
`build_root_capture02.sh`, `root-build-capture02.log`, and `capture-02`.
The original v1 source, parser, binaries and capture remain unchanged.

## KIRK CMD11 over C-slot protected RAM

The 2026-09-07 KIRK memory-protection probe runs KIRK CMD11 over owned kernel
buffers while the captured protection table reports C nibbles for both spans.
The input is cached address `0x88073080`, physical `0x08073080`; the output is
cached address `0x88072fc0`, physical `0x08072fc0`. Both are in protection slot
1 with nibble `0xc`. The service returns zero and writes the expected SHA-1
`31f7f4a85e75914af63b6017906dbc674f039db6`; the output prefix/suffix guards
and input guards are unchanged.

This is bounded evidence for a firmware KIRK service operating on the measured
C-nibble slot, and it supports the runtime's explicit KIRK bus-master
distinction. It does not qualify generic DMA, F nibbles, user/ME/GE
perspectives, cache-coherence side effects, reset state, or arbitrary
memory-controller writes.

Root independently rebuilt the frozen package byte-for-byte, reproduced the ten
host tests, manually reviewed the linked ELF, and decoded all 1,420 raw bytes:
six provenance hashes, both snapshots, command fields, guards, addresses and
padding. UID `0x04064a55` unloaded with status zero; pre/post module and
memory logs are byte-identical, and PSPLink responds.

- Raw SHA-256: `02b14360cdfe46aafb10d05b339c6ce11756b31c611b9bf5a6312b67d0c84403`.
- Normalized SHA-256: `8cd3466d2b7f1331e95fba546eaf51f0545db21216ac7e32bfb5993570de182e`.
- PRX SHA-256: `061048e13356c5dcfd2fcdf44d9b1f7954bd6a0c192a2a569fdcbf00947d8988`.
- [Lossless owned raw export](hardware-results/HW-KIRK-MEMPROT-001-20260907.raw.json).
- [Independent root review](hardware-results/HW-KIRK-MEMPROT-001-20260907.review.json).

The external package `../psp-probe-host/kirk-memory-protection-20260907-01`
preserves `source`, `root-source`, `build_root.sh`, the exact references and
`capture-01`.
