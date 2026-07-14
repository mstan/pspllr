# Dynamic PRX and code contract

PSP modules are represented first as relocation-neutral templates, then as
runtime instances created by the real guest loader. Native artifacts are
guarded specializations of instances; they are never the authority for loader
state.

## Template and instance

A module template contains decoded instructions, CFG/entry evidence, symbolic
relocations, segment-relative block dependencies, import/export metadata, and a
template digest. A module instance supplies the segment-base vector, sizes,
relocation result, import-binding epoch, text-visibility epoch, and exact
post-relocation bytes.

`PT_PRX_RELOC2` and HI16/LO16 ordering/carry are first-class. Relocations use
address- and offset-segment indices, so one scalar load base cannot represent
identity.

## Mutation epochs

Relocation, import/export or syscall-stub binding, and true self-modification
are separate mutation classes. Loader-written stubs do not blacklist a module.
Only pages that remain unstable after a linked epoch may stay interpreted.

Runtime capture reads the bytes visible to the dispatching CPU's I-fetch, not
the bytes that originally landed in physical RAM. Per-PC dispatch maintains
content-keyed candidates with exact per-block byte dependencies. DMA mutation
invalidates native dependency claims even before a later cache operation makes
new instructions visible.

## Artifact activation

Identity covers exact code bytes, relative entry, segment layout, CPU profile,
relocation manifest, binding epoch, emitter version, compiler and flags,
runtime ABI, and machine profile. Persist coverage and compile manifests;
regenerate native code from them. Before activation, compare exact live bytes
and every identity field. Promote a completed shard only at the next defined
dispatch boundary.

The compiler worker is a process boundary with bounded resources, read-only
guest-derived input, temporary output validation, atomic cache publication,
and W^X runtime mapping.
