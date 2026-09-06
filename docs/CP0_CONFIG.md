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
