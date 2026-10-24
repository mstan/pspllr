# Original Registry write/flush and file reload

The reached settings-persistence defect now has a runnable original-firmware
counterpart. Two fresh original Registry contexts execute 14 calls each, including
`/CONFIG/PHOTO` integer metadata/read, `slideshow_speed` Set, readback, category
flush, Registry flush, error reads and close. Each has 6,750 original API
instructions plus 106 module-start instructions. Two separate fresh processes
copy the resulting private files and read back zero instead of the original one.

This is reference evidence. The adopted native provider still loses the setting,
and there is no newly matched native writer contract or provider fix yet.
`beads-tud.30.15.4` remains in progress. The [structured receipt](reference-results/REGISTRY-WRITE-REFERENCE-20261024.json)
pins the two reference/reload pairs and retained rejection attempts.

## Actual reached operation

A bounded TCP-ring capture of the genuine native XMB edit records SetKeyValue,
FlushCategory and FlushRegistry, with an intervening category close, in that
order. The selected action window retains 2,198 dispatch events without a new
native/TCP capture gap. Dispatch exits remain diagnostic boundaries. A later
read-only RAM observation sees a reused key-name buffer; it is explicitly not
an entry payload witness. The reference uses its own authored, guarded caller
with an explicit `slideshow_speed` name and four-byte zero input.

Original Set and both flushes return zero in the accepted reference contexts.
Readback immediately after Set and after flush returns zero. Capacity-two reads
return `0x80082723` without changing the output; missing-key metadata/value return
`0x8008271d`, clearing metadata outputs and preserving the value buffer. Original
JALR continuations and saved registers, including GP/K1, are observed. Each call
retains its existing 328-byte caller window; this is not a full write-footprint,
callback, concurrency, interrupt-context or exact-time qualification.

Both writes change exactly five bytes in the 131,072-byte DREG: the integer byte
and four directory-checksum bytes. IREG and all other staged private Flash1 files
remain unchanged. The two resulting DREG files are identical. Fresh reloads use
new module/UID/thread contexts and only the hash-checked private files; no CPU
snapshot, RAM copy or measured-reset claim is involved. Owned source files stay
unchanged.

## Reference dependency correction

The first writer correctly exposed a missing dependency: the legacy local-file
backend writes the bytes but rejects file ioctl `0x5001`, so original category
flush/close return minus one. The pinned runtime already has a local VFS backend
supporting that ioctl and Flash1 devctl `0x5802`. The recipe now selects that
existing backend for its private Flash1 files. It does not replace Registry
exports or inject successful provider returns.

An initial mount at setup time was ineffective at the later file-call boundaries.
Those runs are retained and excluded from the accepted pairs. Mounting
at the first original Open boundary selects the intended backend. Each accepted
run verifies the actual provider module, configured VFS and file backend at the
reached I/O calls. An ambiguous source anchor and a Java checked-exception build
rejection are also retained. No original instruction/provenance, scheduler or
provider-eligibility guard was removed.

The reference still depends on the pinned HLE ThreadMan/Sysclib/I/O providers and
their disclosed scheduling bridge. The existing local VFS has its own timing
policy; exact guest elapsed time and physical flash/power-loss durability are
unqualified. This is bounded original-PRX execution with instruction witnesses,
not strict cold boot or PSP hardware qualification.

The changed-helper control rejects before any tested export/provider runs.
Unverified-backend, altered-file and live-parent continuation controls reject
before creating a new reference output. These validate provenance/input guards;
they are not injected faulty native HLE implementations.

## Reproduction

Use fresh output directories; repeated pairs belong under the same private parent:

```powershell
python -X utf8 -B tools/pspref/registry/run_write_reference.py --output <fresh-write> --seconds 45
python -X utf8 -B tools/pspref/registry/run_write_reference.py --output <fresh-reload> --seconds 45 --read-only --flash1-from-reference <fresh-write>/receipt.json
python -X utf8 -B tools/pspref/registry/run_write_reference.py --output <fresh-negative> --seconds 45 --inject-helper-word-mismatch
```

Repeat the first two commands for an independent pair. Sources, backend files,
class outputs, original instruction/memory witnesses and private files are
retained with each run. The new reference scripts inherit GPL-3.0-or-later from
the existing Registry fixture; their pinned dependencies and notices remain
available. No firmware, keys, binaries or owned profiles enter the repository.
