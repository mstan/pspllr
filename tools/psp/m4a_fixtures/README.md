# M4a source-owned PSPDEV fixtures

These are two deliberately small, source-owned PRXs for the next loader and
display milestones:

- `lifecycle`: a bare user-PRX `module_start`/`module_stop` lifecycle seed.
- `framebuffer_blit`: a bare user-PRX that writes an ABGR8888 pattern by CPU
  stores to the intended physical VRAM address `0x04000000`, stride 512.  Its
  named `psprecomp_framebuffer_swap_boundary` occurs after the final store.

Neither fixture imports PSP APIs, configures display registers, waits for
vblank/hblank, performs a display-buffer swap, or proves a rendered frame.
The framebuffer values are a fixture-owned input contract only.  In
particular, the named boundary is not a claim about PSP display timing or
latching.

## Reproducible build

`toolchain.lock.json` pins the official `pspdev/pspdev` Linux/amd64 image by
manifest digest, its image-config digest, and the exact upstream `pspdev` and
`pspsdk` source revisions used to resolve that image.  It deliberately uses a
local image only: the script never silently pulls an image or installs a host
toolchain.

After an independent review explicitly acquires the recorded digest, run from
this directory on Windows:

```powershell
./reproduce.ps1
```

The script mounts only this source directory into the container, runs `make
clean all`, then runs the source-owned Python verifier on the host and puts
generated ELF, PRX, and manifest files under `out/`.  (The upstream PSPDEV
image intentionally does not provide Python.) `out/` is ignored; no PRX/ELF,
firmware, or other third-party binary belongs in source control.  A locally
provisioned PSPDEV environment can use `make clean all verify` when `python3`
is available.

## Artifact identity and verification

`out/fixtures.manifest.json` records for each PRX:

- raw PRX SHA-256;
- ELF SHA-256;
- ELF entry point and named post-store boundary (where applicable);
- canonical relocated-image SHA-256 and size;
- intended framebuffer address, stride, format, and boundary wording.

The canonical image is constructed from zero-filled ELF `PT_LOAD` segments at
the fixture-normalization address `0x08804000`.  The verifier applies only
local `R_MIPS_32`, `R_MIPS_26`, `R_MIPS_HI16`, and `R_MIPS_LO16` records; any
other relocation form fails closed. That address is a verifier normalization
choice, not a loader placement or a hardware claim. The verifier fails closed
on any import stub, unsupported relocation record, CRT lifecycle section,
module identity/entry/symbol drift, ELF-to-PRX allocated-section/export/
relocation mismatch, incomplete source bundle, artifact drift, or stale
manifest. It also freezes the generated framebuffer CPU-store loop (base
`0x04000000`, 480×272, stride 512×4) and proves the reachable named boundary
call follows that loop; this is still not a display swap or render assertion.

Run static verifier tests without PSPDEV:

```powershell
python .\verify_fixtures.py --self-test
python -m py_compile .\verify_fixtures.py
```

Once artifacts exist, a separate verification pass is:

```powershell
python .\verify_fixtures.py --fixture-dir . --artifact-dir out `
  --toolchain-lock toolchain.lock.json --manifest out\fixtures.manifest.json
```

## Provenance and fallback policy

Only these checked-in source files and official PSPDEV/PSPSDK sources are
accepted.  There is no prebuilt fallback artifact.  A proposed prebuilt must
remain outside this repository and carry independently reviewed license,
upstream URL/revision, raw digest, and verifier-equivalent inspection before
it can be used as a local experiment.  It cannot satisfy this fixture's
source-owned acceptance criterion by itself.
