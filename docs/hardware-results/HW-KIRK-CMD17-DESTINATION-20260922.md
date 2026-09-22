# KIRK command 17: unused destination

`HW-KIRK-CMD17-NULLDST-001` is resolved for the measured firmware API calls.
One reviewed probe ran on the connected PSP-1000 / 6.60 ME through PSPLink
3.2.1. Two repetitions each compared null/size-zero and owned/size-100 output
arguments for a valid public synthetic signature and one digest mutation.

| Input and destination | Rows | API result | Source/output buffers |
|---|---:|---:|---|
| Valid, null / size 0 | 2 | 0 | All 256 bytes of each unchanged |
| Valid, owned / size 100 | 2 | 0 | All 256 bytes of each unchanged |
| Digest mismatch, null / size 0 | 2 | 5 | All 256 bytes of each unchanged |
| Digest mismatch, owned / size 100 | 2 | 5 | All 256 bytes of each unchanged |

The module UID was `0x04064A21`. Only that UID was stopped/unloaded, returning
status zero. Preflight and postflight PSPLink version, 49-module list and
memory information are byte-identical. The task's USBHostFS process was then
stopped and its served directory preserved. No reset or flash operation ran.

## Identity and review

- Raw: `31c4834a6557bddd1fe6dd666c894942287f0bf84e981334caeb579886ff4025`, 8,876 bytes.
- PRX: `359a6a066c926ebc235e274f1d9fed5f5bf95f488ea620427a40c5d6b60ab0aa`.
- ELF: `ab3b18171736d03b8ebb538f0b04226b81db71388f4f1f4d1a43c565c35559aa`.
- Frozen source bundle: `b9d531f21319c232e21cc3f153d5bc0cfe5a69e1dd880711e14512921a6772cf`.
- Public input: `71937e6ed55958424e1c2bfd907a08b92bc9dfea739280f7d462700306154d7f`.
- Digest mutation: `4b8e067bfcc3b6846269f15b1c3791d1d85505271d2657c88384887fb5d0f026`.

The evidence root is
`F:\Projects\psprecomp\psp-probe-host\step9-20260922-01`:
`cmd17-raw.bin`, `frozen-source/`, `served-preserved/`, the manifest,
pre/postflight records and independent preload/postcapture reviews are retained.
Only [normalized results](HW-KIRK-CMD17-DESTINATION-20260922.json) and
[root review](HW-KIRK-CMD17-DESTINATION-20260922.root-review.json) are committed.
The source package is `tools/psp/kirk_cmd17_destination_probe/`.

Root independently rebuilt and ran the inspector, parser mutation tests and
C lifecycle test. Review corrected two parser gaps before the final rebuild:
the complete owned output must remain unchanged, and the input buffer starts
64 bytes before its payload pointer. Tests reject overlap in that prefix and
spans beyond Main RAM. Independent affine ECDSA arithmetic validates the exact
input and rejects the exact mutation, using no firmware/dump/key files.

The linked instructions at `0x3a0..0x3b0` set `a0=a1=0`, `a2=source`,
`a3=100` before the shared semaphore import call at `0x2b4`; `t0=17` is set
at `0x294`. File reservation precedes all calls. The probe uses normal cache
maintenance on its owned buffers and no direct MMIO, clock or reset access.
Root separately decoded all eight raw rows and compared all before/after
buffers, identities, trailer and health records.

After capture, the host inspector mutation test replaced an empty exception
handler with an assertion of the specific expected rejection, to satisfy the
source-policy gate. No PSP C/assembly or capture parser changed. The captured
binary and its original source/test bundle remain frozen at the identities
above; later local builds are not claimed as the captured artifact.

## What the runtime may infer

The measurement is at the `sceUtilsBufferCopyWithRange` boundary. The claim
that a null output causes a destination-register write of zero uses firmware
source: `memlmd_02.c:1080-1091` masks the pointers and unconditionally writes
command, source and destination, with the API order established at lines 51
and 1199-1217. `memlmd.c:1190-1219` supplies exactly null/zero output and a
100-byte BFC input for command 17 on the reached path. The API returns the
KIRK result; the higher caller's `-306` mapping is separate.

KIRK ROM reconstruction `kirk-rom.c:2471-2506` reads only the fixed 100-byte
source, verifies the signature, and publishes result 0 or 5 without accessing
`HW_CPU_DST`. Source hashes are bound in the normalized record. A runtime
admission can therefore retain an unused zero destination specifically for
the admitted command-17 path. This does not map physical address zero or relax
any output-command DMA range check.

Raw register acceptance was not sampled independently. The capture uses owned
Main RAM, not BFC; no new BFC mapping, arbitrary destination, malformed ECC
input, reset, timing, bus-clock, IRQ or acknowledgement behavior is qualified.
The exact motherboard remains unknown, and the 6.60 ME / guest 6.61 boundary
remains explicit. Runtime integration and canonical replay are separate from
this hardware result; this capture alone changes no burndown gate.
