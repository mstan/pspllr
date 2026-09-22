# Memlmd BFC buffer cache misses

The new opt-in profile `memlmd-01g-bfc-buffers-checked-miss-v1` extends the
existing BFC CACHE1B checked-miss class to the two firmware-owned buffers in
the initial boot-data window. Repeated canonical replays pass the reached
0x340/0x380 operations; the original profile still rejects them. The owning
issue is `beads-tud.25.10` under Step 9.

The prior canonical replay stops at PC `0x88000960`, executing CACHE `0x1B`
on `0xBFC00340`. Memlmd has completed SHA-1 job 75 and is preparing a 100-byte
command-17 input. SysMem's range helper executes the instruction in its loop's
delay slot, visiting lines `0x340` and `0x380` for this request.

| Firmware buffer | Byte extent (exclusive end) | Containing cache lines |
|---|---|---|
| `hwbuff_280` | `[0x280, 0x310)` | `0x280`, `0x2c0`, `0x300` |
| `hwbuff_340` | `[0x340, 0x3f4)` | `0x340`, `0x380`, `0x3c0` |

The firmware-source class covers both buffers at once. The reference source
declares them in `refs/uofw/src/kd/memlmd/memlmd_02.c:161,167` and its cleanup
loops at lines 448/450 bound their sizes to `0x90`/`0xb4`. The disassembly-style
`memlmd.c` corroborates the copies and cleanup; its command-17 calls pass
100 bytes at lines 1192/1217. `sysmem/start.S:690-700` supplies the containing-line
loop. Source SHA-256 identities:

- `memlmd.c`: `be538fad903c34b513929821fa083f8ee7502f7688438b4783ac7c6e190944cf`
- `memlmd_02.c`: `47710c9c4564c1e3959ab5612d24a29b65101df9267f6c115603c558f6a90521`
- `sysmem/start.S`: `8c2ef1e27d16989f9d7caf7b767c8049d4147dd77924b7b71bafccfdea394cdd`

Only BFC00A00 was directly measured by
[HW-CACHE1B-BFC-001](hardware-results/HW-CACHE1B-BFC-MISS-20260912.md).
The new addresses are an explicit geometry/tag inference, supported by those
buffer extents. The capture establishes that the D-cache tag includes segment
bits; cached Main-RAM peers cannot match a K1 BFC tag. The functional model
cannot fill a BootRom line, and still checks for a resident match before
admitting each miss. The enabled-latch case retains the previously documented
CACHE1B enabled-latch inference. This is not a new hardware measurement.

The new policy retains all Main/kernel, LL, latch-validity, Config, TagLo/TagHi,
geometry, address translation and residency guards. It requires each complete
containing line to lie inside the explicitly configured initial byte window.
K0 BFC aliases, K1 Main RAM and neighboring BFC lines remain outside the class.
The existing A00 scratch class is inherited unchanged. The older profile keeps
its original rejection at BFC00340.

Offsets 0x280/0x340 already lie inside the canonical 1024-byte initial window,
where scalar guest stores are admitted. This admission changes neither mapping
nor byte validity and provides no new seed. It does not relabel the synthetic
initial bytes as guest-written. CACHE touches no buffer bytes and cannot mark
unknown A00 bytes known; the 0x400..0x9ff gap remains unmapped.

The handoff adds one line to the previously validated dispatch handoff:

```text
cache1b_memlmd_buffers_profile "memlmd-01g-bfc-buffers-checked-miss-v1"
```

It requires the existing `cache1b_bfc_profile` and base CACHE1B profile.
The launcher exposes `--cache1b-memlmd-buffers-profile` and its PowerShell
equivalent. The repeated canonical result, negative control, final binary
identity and test results are recorded in
[integration evidence](reference-results/MEMLMD-BFC-BUFFERS-INTEGRATION-20260921.json).

The next failure is a store at `0x88059670`, word `0xac320030`, writing zero
to the KIRK destination register `0xBDE00030` for command 17. Its source
`0x1FC00340` was accepted, but the generic DMA pointer qualifier rejects zero.
The final CPU PC `0x88021440` is the resulting exception entry; it is not the
instruction that failed. Both canonical reports retire 20,663,807 instructions
and 21,226,177 cycles and hash to
`cea89cc103e7c52ed2e8e102f5c774a7f1bec66db7f9fb7812670874cd57a1fb`.
The negative control reproduces the original
`4e202e7fb2fd839e324cef2a811d452f9b3df1dfd629636d3ce5c86cb9422345` report.

This cache slice does not alter KIRK. The new dependency is tracked separately
as `beads-tud.25.11`; existing evidence must be checked before changing the
treatment of an unused destination. Step 7 remains 3/4 and Step 9 remains 2/5.
