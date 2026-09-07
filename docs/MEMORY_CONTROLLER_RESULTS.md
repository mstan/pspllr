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
