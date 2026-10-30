# Maintained XMB reference: reboot input and KIRK17 admission

October29,2026; Q1/F01 `beads-tud.30.17.7`, reusing the existing
`beads-tud.25.11` investigation without changing its owner.
[PLAN](../PLAN.md#next-execution) remains the sole execution queue.
[Structured evidence](reference-results/PSPLLR-XMB-REFERENCE-KIRK17-20261029.json).

The maintained C++ interpreter-first reference now reproduces the old firmware
prefix with restored inputs. The bounded unused-null KIRK17 destination
admission advances original execution another11,378instructions. It stops at
a new cache-line classification boundary. **There is still no PSPLLR-owned
genuine XMB boot or usable-kernel qualification.** No family or native-HLE/LLE
agreement closes; MMX and optimization stay held.

## Input restoration and actual implementation

The canonical handoff references62 firmware images. Its77,320-byte reboot
image had disappeared from the recorded path; the other61 wrapped images
remain exact. The nearby extraction-only file named `reboot_01g.bin` is a
47,616-byte encrypted loadexec wrapper and fails the required identity.

`tools/boot/recover_reboot.py` uses the retained owned decrypted loadexec,
its unique bounded embedded reboot wrapper, the existing external pspdecrypt
tool, and its pinned KL3E source. The resulting77,320bytes match original
SHA256 `89a0a8e97fd32c3087e1f183857a7b2180ed67004be22ad4b441530e9f8238f4`.
Original inputs remain unchanged. Only one path changes in a fresh private
handoff; all62 expected image sizes/hashes and every other manifest byte remain
unchanged. Firmware, keys, decoded binaries and executables remain private.

The recovery adapter calls the GPL pspdecrypt/KL3E donor; it embeds no firmware
or decoder implementation. Source/executable identities and commands are
retained. This establishes exact input identity, with no independent hardware
or general decoder-correctness claim. The C source is compiled using an
explicit GCC-compatible compiler; the actual Windows/MinGW path is validated.
Other hosts are not qualified by this receipt.

The runtime admission reuses the preserved, previously unvalidated
`69e9d477ff850b483144b8166b8cc7946509b6ed` checkpoint. The three runtime source
files retain that implementation unchanged. A declared hardware/model profile
allows zero only for command17's unused destination while the interface is
idle and unarmed. Other commands still execute the original DMA range checks;
physical address zero is not mapped. Real signature verification, results,
source snapshot, scheduling, IRQ and completion processing remain in place.

The [eight hardware API rows](hardware-results/HW-KIRK-CMD17-DESTINATION-20260922.md)
cover valid/mismatched synthetic signatures with null/owned destinations on
PSP-1000/6.60ME, with unchanged buffers. Firmware source connects the API's null
output to the unused destination-register write. Raw-register acceptance,
guest6.61 correspondence, timing/reset/clock/IRQ details retain their declared
inference or unmeasured status. No new hardware probe ran.

This hardware profile is input/model admission in an LLE executable. It does
not add a player-facing HLE/LLE switch. The broader build-selected native and
reference family obligations remain those in the bounded qualification map.

## Functional checks and remaining boundary

Fresh Release MinGW builds succeed. The baseline runtime is
`b669a7c7bf58673e1b170957a077366b91b87174ae890ece91f3708dc94052a2`;
the candidate is
`5840c755b80e5545c6309e504c0d690dca73275f7733f8c85f97279d60ea6092`.
Builds and tests are serial, capacity-reserved CPU-only work with explicit
private outputs; no application window, audio device or game is opened.

| Check | Actual result |
|---|---|
| Recovery helper | Exact original output; four controls reject a misnamed wrapper, corrupted loadexec, changed codec source and existing output directory while preserving inputs/sentinel |
| KIRK device suite | Registered executable passes, including command-specific admission, source/output preservation and rejection of other-command DMA through the retained zero address |
| Runtime CLI suite |59methods:58pass, one skipped legacy raw reboot-producer fixture because its locked input tree is unavailable |
| Isolated launcher contract | Real Python argument admission/profile emission: one positive, six rejections and preserved prior output; only producer input preparation explicitly stubbed. PowerShell forwarding/guards checked statically; no full raw-producer regeneration |
| Candidate profile-off | Actual restored canonical report is byte-identical to the fresh baseline: SHA256 `8fd3da5ee2370c5b683dd4f4aaf8da783ff7d21b02dccd0f0de0d81437d03616` |
| Candidate profile-on | Two actual fresh canonical runs are byte-identical: SHA256 `b6eab2c32342b6901f460b7af6d2d3b2dd547792b1b579d554064db9e8893b01` |

The restored baseline reaches20,663,807instructions/21,226,177cycles and the old
KIRK rejection. Compared with its historical `cea89cc1...` report,131 explicit
input-path, manifest-identity and filename-provenance fields differ; all other
structured observations match. Raw historical/current reports are different.
The initial runner assumed the wrong exit code before retaining the child
status and failed; no observed initial exit code is fabricated. Corrected
postprocessing verifies the declared metadata changes without repeating that
baseline merely to obtain matching presentation metadata.

Two defects in the inherited regression fixtures were repaired. A fresh device
fixture first performed a rejected CPU access, changing the runtime-access
bookkeeping flag before a full-memory comparison. A legal idle status read now
establishes that precondition; every rejection/state assertion remains. The
new CLI program encoded its zero store using t1/source rather than t0/KIRK,
so it modified RAM. Correcting that word makes its actual off/on guard check
the intended MMIO. Failed source/logs/exit records are retained. These test
repairs leave the runtime executable SHA unchanged.

With the profile selected, the original firmware now reaches
20,675,185instructions/21,239,341cycles. It rejects `CACHE1B` at PC `0x88000960`,
operand `0xbfc00b40`: the containing line ends at physical `0x1fc00b7f`, outside
the admitted scratch extent. The last completed KIRK transaction is command7,
result0. This is the next observed blocker, not the earlier predicted
SystemTime frontier. No memory range or cache admission is relaxed by this PR.

These are correctness/reference-prefix observations, not a speedup or a native
CPU-coverage measurement. The original strict inputs, old stop, failed checks,
source checkpoint and next rejection remain retained. Nine parked WIP files,
the held candidate52's four tool files/all35 cache sources, donor XMB/GoW builds,
native saves/settings and unopened preview remain preserved.

Initial independent validation passes173 checks, the device/CLI suites,
recovery controls and three additional guest probes: arbitrary invalid nonzero
destination, address-zero alias destination and direct address-zero access after
admitted unused-null destination. All three reject without KIRK completion.
Root reproduces all checks and the exact131-field historical-delta/cache-stop
readback. Both original review-harness failures are retained and reproduced:
UTF8-BOM checkpoint parsing and Windows path-spelling assumptions. Neither is
a runtime defect. The separate launcher check executes the inherited test block
with an explicit preparation stub; its first AST selector failed before any
launcher call and is also retained/reproduced. Initial reviewer and root receipts
are pinned in the structured evidence. Final review of these evidence updates
and exact remote PR verification remain required before advancing this item.

## Reproduction

Recover into a fresh private directory using the supplied owned loadexec and
the pinned external reference checkout:

```text
python -X utf8 -B tools/boot/recover_reboot.py --loadexec <owned-decrypted-loadexec_01g.prx> --decryptor <pspdecrypt.exe> --kle-source <pspdecrypt/kl4e.c> --compiler <gcc.exe> --output <fresh-private-output>
```

Use the retained62-image handoff with only that exact reboot path rebound.
Append the following record only for the profiled candidate; preserve the
existing explicit runtime/async/INTC/personalization prerequisites:

```text
kirk_cmd17_null_destination_profile "psp-1000-hw-kirk-cmd17-null-destination-20260922"
```

Run the built reference with `--handoff <handoff> --output-dir <fresh-output>
--budget 30000000`. Expected current termination is structured rejection/exit2,
with the boundaries above. Reuse the private `xmb-reference-01` jobs/receipts for
exact configurations and capacity reservations. Retain one profile-off and two
profile-on raw reports. The standalone raw-producer generator's missing legacy
input tree remains an explicit limitation; no broader regeneration pass is claimed.
