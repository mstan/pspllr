# CACHE probe v3 capture

The PSP is connected through PSPLink 3.2.1. The earlier v2 attempt failed at
module allocation and left the module list unchanged. V3 preserves all seven
cache instruction sequences and the 100,592-byte record, moving only the
256 KiB data buffer into an owned user-partition allocation. Code, executable
test buffer and record remain in kernel memory.

Root reviewed the allocation lifecycle against SDK/uOFW sources, ran the actual
C helpers in an independent native harness, reproduced the positive and
rejection tests, inspected the linked ELF/PRX, and obtained identical artifacts
from two clean WSL builds. The additional GPT-5.5 high review found no remaining
blocker. See [root review](hardware-results/ALLEGREX-CACHE18-V3.root-review.json).

Exact package: `F:/Projects/psprecomp/psp-probe-host/allegrex-cache-20260906-03`.
Its `served` directory contains only `psprecomp_allegrex_cache.prx`, 9,930 bytes,
SHA-256 `a50b3dfc190ae61dd9b706d42b5453aa6b135feff91de405e4a0a471097b78a5`.
The linked image extent is 116,988 bytes, below the measured 302,080-byte
largest free kernel block. Requested user allocation is 266,239 bytes, including
alignment slack. The normalizer remains in the package's frozen source copy.

Use the [capture sequence](ALLEGREX_CACHE18_CAPTURE.md#capture-sequence) with
this v3 package and a fresh capture directory. Replace the host transport only
after identifying the owned process; start it hidden with this `served` root.
Preserve `ver`, `pwd`, `ls`, `modlist`, and `meminfo` before loading once.
Expected result is `psprecomp_allegrex_cache_v3.bin`, exactly 100,592 bytes.
Preserve it outside `served`, unload only the returned module UID, and compare
post-capture module and memory state. On failure, retain evidence and stop that
attempt. No reset or unrelated payload is part of this capture.

The imports use the installed SDK's legacy `SysMemForKernel` version `0x11`
and its allocation/free/head NIDs, as defined by the
[primary SDK stubs](https://raw.githubusercontent.com/pspdev/pspsdk/master/src/kernel/SysMemForKernel.S).
Those differ from native 6.60 firmware export NIDs; actual module loading must
verify SDK compatibility on this CFW profile. No imports are patched on device.

Raw observations require independent review before any emulator cache semantics
are accepted. A successful probe does not itself complete firmware boot or XMB.
