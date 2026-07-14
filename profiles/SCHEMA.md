# Machine profile schema v1

The committed machine profile is a canonical, byte-stable identity record. It
contains no firmware or idstorage leaf bytes. The generated Flash0 manifest is
local evidence and belongs under `generated/`; only its domain-separated digest
and file count enter `01g-661.json`.

## Canonical JSON

Every manifest and profile is UTF-8 without a BOM, has object keys sorted by
Unicode code point, uses compact `,` and `:` separators, and ends in exactly one
LF. Duplicate members, unknown members, non-finite numbers, and noncanonical
serialization are rejected. Paths use `/`, preserve filesystem case, are NFC,
are strictly sorted, and cannot be absolute, drive-qualified, empty, dot, or
parent paths. Paths which collide after Unicode case folding are rejected.

SHA-256 inputs include the displayed ASCII domain and NUL byte followed by the
canonical JSON bytes, including their final LF:

| Identity | Domain |
|---|---|
| Flash0 manifest | `psprecomp.flash0-manifest.v1\0` |
| Synthetic idstorage presence | `psprecomp.synthetic-idstorage-presence.v1\0` |
| Machine profile | `psprecomp.machine-profile.v1\0` |

## Flash0 manifest

Schema `psprecomp.flash0-manifest.v1` has exactly `schema` and `files`. Each
file has exactly `path`, `size`, and `sha256`. Size is the byte count and the
digest covers the file bytes. Inventory is deliberately fixed to the workspace
path `../dumps/firmware661/out/F0`; the command cannot be redirected to another
tree. Symbolic links, reparse points, and non-regular files are rejected.

## Locked machine profile

Schema `psprecomp.machine-profile.v1` locks model `01g`, firmware `6.61`, and
RAM to 33,554,432 bytes. `flash0_manifest` contains its file count and digest.
`idstorage` declares kind `synthetic`, the recipe, 512-byte leaf size, case-stable
four-digit leaf IDs, and a digest of that presence record. The digest does not
claim that leaf contents exist; content synthesis and provenance are a later
boot-handoff artifact.

`01g-661.generated.hpp` is a generated projection of the complete identity for
the C++ runtime. It carries the schema, model, firmware, RAM extent, Flash0 file
count and digest, idstorage recipe and presence digest, and the canonical
machine-profile digest. Regeneration must produce a byte-for-byte match; this
prevents the runtime identity from silently drifting from the canonical JSON.

Rebuild and verify with:

```text
python tools/profile/profile_tool.py inventory
python tools/profile/profile_tool.py build --manifest generated/flash0-manifest.json --output profiles/01g-661.json
python tools/profile/profile_tool.py validate profiles/01g-661.json
python tools/profile/profile_tool.py verify --manifest generated/flash0-manifest.json --profile profiles/01g-661.json
python tools/profile/profile_tool.py emit-cpp --profile profiles/01g-661.json --output profiles/01g-661.generated.hpp
```
