# Tools

Developer tooling lives here. Deterministic transforms and validation tools may
be source-controlled; firmware, game data, emulator binaries, captured secret
material, and derived native shards may not.

`crucible/` is the standalone P0 cache-coherency differential harness.
`profile/` validates and projects the locked machine-profile identity.
`baremetal/` inventories the hardware-derived CPU corpus and loads its PRX
inputs without executing guest instructions or binding services.
`census/` root-plans every catalog entry in every Flash0 module and groups the
rejections by the ISA row that blocked them, which is how the next emitter
tranche is prioritised. It is a `DEV_ORACLE` measurement, not a registered
test: the corpus sweep takes minutes. It accepts a single `.prx` so its first
result can be validated against a case the suite already pins before its
corpus-wide numbers are believed. Each row also reports the first root it saw,
that root's pc, the offending word's pc, and the structural grammar message that
refused it, because the outer diagnostic only says the window was not one
supported block: the grammar message is what distinguishes an inadmissible row
from an admitted row appearing in a position the grammar forbids. Later tool
families named by the plan include regeneration, cosimulation
coordination, coverage/miss collection, the `pspref` external-oracle frontend,
hardware-oracle protocol tooling, and runtime shard-worker support. Oracle
frontends are developer-only processes and never enter shipping target linkage.
The prioritized hardware questions, preparation state, structured capture
contract, and ask-again trigger live in `../docs/HARDWARE_ORACLE.md`; tooling
implements those specifications rather than owning a second status list.
