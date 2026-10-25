# Hardware-model adapter provenance

`xmb_model_identity.py` adapts `Core/HLE/sceKernelHeap.cpp` from the PPSSPP
Project at revision `31e94fcf68e55d4794e436236dfcde10c817c0fb`, covered by the
upstream GPL-2.0-or-later license. The October 24, 2026 change includes the
existing memory-domain declaration and returns its initialized model instead
of the constant Slim value. Upstream source and license remain in the pinned
checkout; changed sources and build identities are frozen in private receipts.
The generator uses GPL-3.0-or-later. The combined delivery overlay uses GPL
version 3, including the separately attributed Registry adapter.

The original-firmware reference generator and runner extend the GPL-3.0-or-later
SysMem observer at PSPRecomp commit `a45dff52958cf49446c01b6151d9cc9c79ac8386`.
The independent reference is Jpcsp revision
`cd20cf312b358b4260f26f6754f9c62926c70ba6`, also GPL-3.0-or-later. Its Java
model handler does not substitute the tested original getter. The authored
SDK caller, comparison tests, adopted runner and build scripts use MIT; SDK
headers/libraries retain their own recorded terms.

Applicable license texts, notices and complete corresponding source/build
materials must accompany distribution of the combined GPL component. These
tools supply source and private validation, not a firmware distribution.
Owned firmware, device data, binaries and keys remain private inputs. Strict
runtime targets do not acquire these reference dependencies.

The Slim extension selects the existing model-specific loader in the pinned
reference's `reboot.java`; it does not replace the original SysMem getter.
`StageModelInputs.java` is GPL-3.0-or-later developer tooling invoking existing
reference CMD5/CMD8 implementations and the pinned private verifier. It embeds
no key bytes. Their upstream notices remain applicable; compatibility staging
is not a hardware-key claim or a shipping runtime dependency.

The source-backed SysMemConfig/model/partition interpretation was checked against
[uOFW](https://github.com/uofw/uofw/tree/28306bb5bd4fcdcc0c1d469bf1f3bdb885dde3e9/src/kd/sysmem)
at `28306bb5bd4fcdcc0c1d469bf1f3bdb885dde3e9`. Its COPYING declares the uOFW
team's MIT terms and included PSPSDK BSD notices. Selected source and license
hashes are retained privately. These sources support interpretation; the
counterpart executes owned original firmware rather than compiled uOFW code.

The fixed-address edge generator `xmb_memory_edges.py` adapts the same pinned
PPSSPP Project's `Core/HLE/sceKernelMemory.cpp` under GPL-2.0-or-later; its
generator uses GPL-3.0-or-later. The bounded original memory fixture is GPL-3.0-
or-later. The independent SDK C/import caller and comparison are MIT. SDK import
macros retain PSPSDK BSD terms; the included macro source is pinned in the
private SDK build receipt. Selected uOFW `memory.c`/`partition.c` at the same
revision support interpretation under the recorded MIT/BSD terms. These are
not compiled into the reference or product.
