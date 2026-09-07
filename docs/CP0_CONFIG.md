# CP0 Config seed tranche

`MFC0 Config` (`rd=16`) is admitted only as a bounded Main-core kernel read
from an explicit valid seed. The runtime stores this as `CpuState::cop0.config`
plus `config_valid`; reset construction leaves it invalid, and boot handoff code
must set both fields from reviewed profile evidence before guest code can read
it.

The evidence source is
`docs/hardware-results/PSP-1000-660ME-20260728.profile.json`, whose reviewed
scope accepts `cp0-config` as a narrow profile identity field. That record gives
Main/MXC0 Config `0x00000480` from `pspsh -e cop0`. The same review explicitly
excludes cold/reset CP0 values, dynamic CP0 state, kernel semantics, 6.61
firmware semantics, and cache geometry. Therefore this tranche does not claim a
hardware reset value and does not prove Allegrex cache geometry; it only lets the
guest consume the profile-backed word it was explicitly handed.

Interpreter guards:

- core must be Main;
- effective privilege must be kernel;
- `cop0.config_valid` must be true;
- user-mode, ME, and unseeded reads fail closed before GPR effects.

With extracted wrapped modules, the producer first reaches Config at
`0x88600b10` (word `0x40038000`) after 4,120 scheduler steps. With an explicit
`0x480` seed it reaches `CACHE 0x14` at `0x88600b30` after 4,128 steps. This
whole-D-cache loop precedes KIRK command 8. The separately disassembled
`0x88600880` helper reads CP0 `$24`, then Config at `0x88600890`, using bits
11:9 for I-cache maintenance. Those code observations do not qualify cache
geometry or establish that the later helper has executed successfully.

## Adjacent open questions

The raw PSPLink COP0 log referenced by the reviewed profile records Main/MXC0
`$24 = 0xEC400000`, with bit 0 clear, but the reviewed JSON did not accept `$24`
as a selected identity field. Standard MIPS debug references do not by
themselves identify Allegrex no-select CP0 rd24 as the Debug register: the
standard Debug register is CP0 register 23 select 0, while register 24 is
debug-PC/implementation state in those references. A future `MFC0 $24` read
should therefore use an explicit PSP debug/control seed or a reviewed extension
of the profile, not an implicit reset or architecture claim.

The older `tools/psp/cache_line` bundle is not ready to qualify Allegrex CACHE
selector names. It used standard MIPS naming for the selector table, while the
reboot path and PSP sources use Allegrex-specific contracts. Local uOFW
`src/kd/loadcore/cache.S` names `cache 0x14` in `sceKernelDcacheWBinvAll`, and
`src/reboot/hw.c` uses `cache 0x01`/`0x03` after zeroing TagLo/TagHi for the
boot I-cache loop. The PSPdev MediaEngine stub likewise defines `IXIST = 0x01`
and `DXIST = 0x11`, then writes zero to TagLo/TagHi before executing those index
store-tag operations.

Nominal contracts from those PSP sources are enough to plan a bounded
whole-cache-maintenance tranche, but not enough to execute arbitrary CACHE rows.
The remaining hardware work is to confirm Main-core effects for the exact
reboot selectors and the way/tag interaction after TagLo/TagHi zero writes.

## Reached register 24 input, 2026-09-06

After CACHE18 admission (`03718ce`), canonical firmware reaches `0x88600880`
after 8,767,567 instructions. Root disassembled the locked image and confirmed
`0x4018c000` is the no-select Main state-bank read of register 24. Its value is
masked with 1 to select an additional cache-controller path; a clear bit falls
through to Config, TagLo/TagHi zero writes and the CACHE1/CACHE3 loop.

Root repeated `pspsh -e cop0` on the connected PSP. The
[preserved log](hardware-results/HW-CP0-RD24-20260906.txt) again reports
**MXC0 `$24=0xec400000`**, matching the earlier July capture. Its CXC0 `$24=0`
belongs to a different bank and is not this instruction's input. The UTF-8
log SHA-256 is
`0350b34e501fcc2541947cdd76a3aed49a1b2882b589b0d539f23ba122c526c4`;
the original PowerShell log remains in
`build-recovery/psplink-cop0-20260906-root.log`, SHA-256
`9d3d43ab5b3481db0cdaf70b1985c8e1272012077a51236c041905616962b742`.

This supports an explicit Main/kernel register-24 seed, following the Config
contract. The neutral name `register24` avoids assigning a standard MIPS
debug-register meaning. It does not establish a cold/reset value, ME value,
write semantics, or the meaning of other bits. Writes stay unsupported.
The existing paired CACHE1/CACHE3 physical loop demonstrates its combined
instruction-cache effect, but does not distinguish index tag/data effects or
the individual selector's way selection. Those remain separate work.

## Zero TagLo/TagHi writes

The next two reached transfers are exact `0x4080e000` and `0x4080e800` at
`0x886008a8` and `0x886008ac`. The locked firmware, local uOFW
`src/reboot/hw.c` and `src/kd/sysmem/start.S`, and the accepted
`HW-CACHE-001-20260906` paired physical loop all use zero writes before the
indexed instruction-cache sequence.

The interpreter records these Main/kernel writes in separate `tag_lo` and
`tag_hi` latches, each with explicit validity. Any source register whose value
is zero is accepted; nonzero writes, reads, and ME remain unsupported. CPU
equality, cosim and execution reports retain the latch values and validity.
Neither latch is implicitly seeded at handoff. This state operation does not
itself change cache contents or grant execution of CACHE1/CACHE3. Their
individual effects require the separate focused physical capture.
