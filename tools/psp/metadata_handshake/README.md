# PSP metadata handshake

This is the smallest first-round-trip payload for `HW-SETUP-001`. It is a
user-mode PRX and creates exactly one fixed 96-byte binary record in the
currently served `host0:` directory. It performs no PSP storage I/O and does
not inspect serial, MAC, battery, paths, flash, idstorage, firmware bytes,
clocks, interrupts, or caches.

## API and privilege boundary

- `kuKernelGetModel` is imported from the CFW `KUBridge` user library with NID
  `0x24331850`. It is the user-mode bridge to the authoritative
  `sceKernelGetModel`; the payload is intentionally **not** a kernel PRX.
- `sceKernelDevkitVersion` comes from PSPSDK's `libpspuser.a`
  (`SysMemUserForUser`).
- `sceIoOpen`, `sceIoWrite`, and `sceIoClose` create the exclusive
  `host0:/psprecomp_metadata_v3.bin` result. `PSP_O_EXCL` makes an existing
  output a hard failure rather than replacing evidence.
- A bare `module_start` export writes the record and returns. A bare
  `module_stop` export is also present for later host-owned cleanup. The build
  invokes the PRX linker and tools directly with `-nostartfiles`, not PSPSDK's
  `crt0_prx`, so there is no newlib startup, main-thread creation, process exit,
  or self-stop/unload call in the payload.
- The PRX remains resident in volatile process memory after `module_start`
  returns. Relaunching PSPLink or rebooting clears it; no Memory Stick or flash
  content is created.

If `KUBridge` or its NID is absent, module import resolution must fail closed:
do not replace this with a kernel-mode build merely to make the handshake run.

## Build and identity

With a PSPSDK/pspdev environment on the host:

```sh
make clean all
```

The build produces `psprecomp_metadata_handshake.prx` and
`psprecomp_metadata_handshake.manifest.json`. The manifest's `prx_sha256` is
the identity to verify immediately before serving the file. The PRX reports a
compile-time `source_bundle_sha256`, covering the five source/build inputs.
That distinction is intentional: embedding a final PRX's own SHA-256 in the
same PRX is circular.

Every fresh build must prove the exact three-library/five-function import
allow-list, bare lifecycle exports, and absence of CRT lifecycle sections:

```sh
python inspect_metadata_handshake.py \
  --elf psprecomp_metadata_handshake.elf \
  --prx psprecomp_metadata_handshake.prx \
  --manifest psprecomp_metadata_handshake.manifest.json \
  --output static-inspection.json \
  main.c kubridge.S exports.exp Makefile generate_build_id.py
```

The inspector rejects an unexpected import, malformed descriptor, non-user
module identity, CRT lifecycle section, initialized writable data, missing
syslib export, ELF/PRX import drift, manifest mismatch, or missing embedded
source identity. Preserve its JSON output beside the build evidence and
independently review it before serving the PRX.

The binary record is little-endian and has this exact layout:

| Offset | Field |
|---:|---|
| 0 | 8-byte magic `PSPMETA3` |
| 8 | schema version `1` |
| 12 | payload version `3` |
| 16 | signed model result |
| 20 | devkit version |
| 24 | 64-byte lowercase source-bundle SHA-256 |
| 88 | record size `96` |
| 92 | end magic `0x33444E45` |

For the reported PSP-1000/6.60 environment, the acceptance expectations are
`model=0` and `devkit_version=0x06060010`. The devkit value identifies the
base firmware API version; it is not a request for firmware contents and does
not encode the ME release string.

## Preservation-first PSPLink runbook

Do not put this payload on the Memory Stick. Create a new host directory whose
resolved path is outside the PSP/media backup and staging trees, verify that
it is empty, then copy only the hash-verified PRX into it. Verify that
`psprecomp_metadata_v3.bin` does not exist. Start `usbhostfs_pc` with that
directory as its host root. Keep the shell and USB logs outside the served
directory.

At the `host0:/>` PSPLink prompt, the execution command is:

```text
./psprecomp_metadata_handshake.prx
```

The equivalent noninteractive shell command, run while `usbhostfs_pc` serves
that one-file directory, is:

```sh
pspsh -n -e "./psprecomp_metadata_handshake.prx"
```

The command must return once with a PSPLink load/start UID. Do not run the
single-load PRX twice in one session. After preserving the result, use the
exact reported UID with `modstun`, then prove the module is absent from
`modlist` and `ver` still responds. Do not issue `reset`, `exit`, `poweroff`,
upload-to-`ms0:`, or any flash/config command. If import, output creation,
normalization, or cleanup fails, stop and retain all host evidence.

Normalize a capture outside the served directory with:

```sh
python normalize_metadata_handshake.py \
  served/psprecomp_metadata_v3.bin \
  --expect-model 0 --expect-devkit 0x06060010 \
  --expect-source-sha256 SOURCE_SHA_FROM_MANIFEST
```

`--output` is preservation-safe: it creates a new file and rejects an existing
path rather than replacing prior evidence. Omit it to write normalized JSON to
standard output.

No live-device execution is authorized by this directory merely existing.
The PRX and runbook require independent adversarial review and a successful
PSPSDK build/import-table inspection before the queue can become `READY`.
A successful round trip pins only the model family, firmware API version, and
payload transport. Exact motherboard identity and a defined trace-profile
digest remain separate `HW-SETUP-001` requirements.
