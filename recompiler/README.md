# Recompiler

This directory owns the C++17 Allegrex decoder, CPU-profile validation,
PRX/module parsing, relocation-neutral templates, control-flow discovery, and
the project's single C emitter. Its public command-line targets are
`psprecomp-fw` and `psprecomp-game`.

The decoder is shared with the runtime interpreter and canonical re-encoder.
Main Allegrex and Media Engine select distinct profiles. Authoritative or
high-confidence reachable code must decode without holes; unknown executed
instructions are fatal structured diagnostics.

Generated sources are written under `generated/`, sharded by module and size,
and never edited by hand. Changes here require regeneration plus the relevant
interpreter/compiled differential tests.
