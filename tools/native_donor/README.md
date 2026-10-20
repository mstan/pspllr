# Private donor candidate runner

`run_candidate.py` creates a disposable overlay from the clean pinned donor checkout, applies guarded stop-on-unsupported patches, and builds the native GoW candidate outside the repository. It never edits `refs/psp-web-recomp-20261020` and never downloads source or game data.

Upstream source-fragment copyright and permission notices are retained in
[docs/licenses](../../docs/licenses/README.md).

The candidate keeps the donor's MIT Runtime/GuestMemory, GE, I/O, audio, and registered HLE services. It does not connect PSPRecomp `NativeServices`, root `MachineMemory`, or the root scheduler; the donor allocator and thread-stack ownership remain authoritative for this candidate.

The overlay patches are deliberately narrow:

- unknown imports throw and stop instead of returning zero;
- the reached forced-YES message-dialog handler throws and stops;
- MPEG AU/decode handlers throw before packet drain or zero output;
- PGD detection remains visible, but any PGD/KIRK key-vault decrypt throws; the key-bearing donor translation unit is not compiled.

No `PSPWEB_SKIP_MOVIES` or save-choice bypass is enabled. The default native run emits no WAV output and is muted for unattended work. The manifest hashes every overlay source file, the exact compile-commands source list, and the Ninja dependency receipt; it records the excluded key-bearing translation unit and the rejecting replacement. Build and run refuse edited overlays or binaries. Run labels are immutable, so a second capture cannot overwrite an earlier receipt.

Example from PowerShell:

```powershell
$Py = 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe'
& $Py .\tools\native_donor\run_candidate.py prepare
& $Py .\tools\native_donor\run_candidate.py build --jobs 8
& $Py .\tools\native_donor\run_candidate.py run `
  --elf 'F:\Projects\psprecomp\research\donor-gow-20261020\root\EBOOT.BIN' `
  --disc 'F:\Projects\psprecomp\research\donor-gow-20261020\disc' `
  --ms 'F:\Projects\psprecomp\research\donor-gow-20261020\ms0' `
  --frames 1200 --label title-menu
```

`--press` is repeatable; when omitted, the runner supplies `1:8:2`. The
runner accepts only the frozen GoW EBOOT SHA-256
`7498BED2471B920040108077A0141C7DD3126C0D1C98C3B529E3D274EA89D9A2` and
records the EBOOT hash and every input event in the run receipt.

The runner verifies the nested donor framework checkout at `PSPRecomp` against clean HEAD `6304660d9986719ed97b3b631d8e159e0716f6f2` by default. `--framework-root` is only for an equivalent separately supplied checkout; a missing or mismatched pin aborts the candidate preparation rather than producing a qualified identity.

The overlay, build, run logs, screenshots, generated corpus and game data are private research artifacts under `research/donor-gow-20261020/native-donor-candidate/`, not repository contents.

Each run injects the trace variables inside WSL with `/usr/bin/env` and
explicitly unsets movie/save bypass variables, so the receipt records the
actual Linux argv rather than relying on Windows-to-WSL environment forwarding.
