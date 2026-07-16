# Tools

Developer tooling lives here. Deterministic transforms and validation tools may
be source-controlled; firmware, game data, emulator binaries, captured secret
material, and derived native shards may not.

`crucible/` is the standalone P0 cache-coherency differential harness.
`profile/` validates and projects the locked machine-profile identity.
`baremetal/` inventories the hardware-derived CPU corpus and loads its PRX
inputs without executing guest instructions or binding services. Later tool
families named by the plan include regeneration, cosimulation
coordination, coverage/miss collection, the `pspref` external-oracle frontend,
hardware-oracle protocol tooling, and runtime shard-worker support. Oracle
frontends are developer-only processes and never enter shipping target linkage.
The prioritized hardware questions, preparation state, structured capture
contract, and ask-again trigger live in `../docs/HARDWARE_ORACLE.md`; tooling
implements those specifications rather than owning a second status list.
