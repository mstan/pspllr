# KIRK command 17 research for the 6.61 SysMem path

> Historical research/contract record: frontier and next-step statements below describe the investigation at that time. [PLAN.md](../PLAN.md) is the sole current execution plan; [BOOT_RECOVERY.md](BOOT_RECOVERY.md) records the latest canonical checkpoint. Preserve the technical evidence without treating it as a live work queue.

## Scope

This note covers the KIRK command 17 ECDSA verification reached by the 6.61 `reboot_01g.bin` SysMem decrypt path. It identifies the command input shape, public curve source, result/status behavior, validation requirements for a clean implementation, and the smallest implementation option that avoids copying GPL code.

It does not add runtime code, boot wiring, test code, or PSP-side probes. Firmware public-key bytes, signatures, and curve constants are not embedded here; offsets and hashes identify those inputs.

## Evidence inputs

| Input | Size | SHA-256 |
| --- | ---: | --- |
| `../dumps/firmware661/out/PSARDUMPER/reboot_01g.bin` | `77320` | `89a0a8e97fd32c3087e1f183857a7b2180ed67004be22ad4b441530e9f8238f4` |
| `../dumps/firmware661/root_wrapped_input_verification/F0/kd/sysmem.prx` | `42592` | `4eafd5dbc4c1e671074fb80eb00098d62b0b03f6e2b9b22e466bb88f3db0b8d4` |
| `../refs/uofw/src/kirk/kirk-rom.c` | `87237` | `691a80892bdb3c2d1f7a6a68b786384d1289ee1717601825619aa58cfbe628b3` |
| `../refs/pspdecrypt/libkirk/kirk_engine.c` | `34657` | `e7950fa875a07e982fb97f3ef587a1a767d5ec847908760efa24d269815d4977` |
| `../refs/pspdecrypt/libkirk/kirk_engine.h` | `7265` | `356d3c303add40ba2dbc0d32e49efd9db1778d0920f50d6c5fd2769789095d13` |
| `../refs/pspdecrypt/libkirk/ec.c` | local GPL reference | not used as implementation source |
| `../refs/pspdecrypt/libkirk/bn.c` | local GPL reference | not used as implementation source |

Generated evidence is under `build-recovery/kirk-cmd17-research/`:

| Artifact | SHA-256 |
| --- | --- |
| `verify_cmd17_sysmem.py` | `fe91775e673002fefc4f40be6b65bda155e4cf690b86e332cf05a9d1e4a34c30` |
| `cmd17_sysmem_verification.json` | `2d48bf433bc4a04dfd6cf0140120cde5f9911990ba1b5b79e701a2e3c47ea218` |

The verifier is a clean Python big-integer ECDSA oracle written for this research. It does not import or copy libkirk big-number code.

## Raw SysMem command 17 construction

The normal decrypt callback prepares command 17 immediately after command 11 hashes the normalized wrapper. The raw path copies the public key, the command 11 digest, and the saved wrapper signature into the buffer at global `0x88612b84`, initially `0xbfc00340`, then invokes the shared KIRK MMIO helper with command `0x11`.

| Address | Word | Disassembly | Meaning |
| --- | ---: | --- | --- |
| `0x88600f40` | `0x2642fffc` | `addiu v0,s2,-4` | prepare `input_size - 4` |
| `0x88600f44` | `0xae020000` | `sw v0,0(s0)` | store hash length at wrapper word 0 |
| `0x88600f54` | `0x2406000b` | `addiu a2,zero,0xb` | KIRK command 11 |
| `0x88600f58` | `0x0e1802c4` | `jal 0x88600b10` | shared KIRK MMIO helper |
| `0x88600f6c..0x88600f8c` | loop | copy 20-byte command 11 digest from wrapper start to stack `sp+0x30` | message digest for command 17 |
| `0x88600f90..0x88600fb0` | loop | restore the first 32 bytes of wrapper from firmware scratch | reconstruct command 17 buffer prelude |
| `0x88600fb8` | `0x8ec62b84` | `lw a2,0x2b84(s6)` | load command 17 buffer pointer |
| `0x88600fc0` | `0x24472078` | `addiu a3,v0,0x2078` after `lui v0,0x8861` | public key VA is `0x88612078` |
| `0x88600fc8..0x88600fe0` | loop | copy 40-byte public key from `0x88612078` | command 17 input offsets `0x00..0x27` |
| `0x88600fe4..0x88601004` | loop | copy 20-byte digest from `sp+0x30` | command 17 input offsets `0x28..0x3b` |
| `0x88601008..0x8860102c` | loop | copy 40-byte signature saved earlier from wrapper `0x104..0x12b` | command 17 input offsets `0x3c..0x63` |
| `0x88601030` | `0x8ec42b84` | `lw a0,0x2b84(s6)` | command source/destination pointer |
| `0x88601034` | `0x24060011` | `addiu a2,zero,0x11` | KIRK command 17 |
| `0x88601038` | `0x0e1802c4` | `jal 0x88600b10` | shared KIRK MMIO helper |
| `0x8860103c` | `0x00802821` | `move a1,a0` | in-place source/destination argument |

The low immediate `0x2078` is not the full address. The preceding `lui v0,0x8861` makes the raw firmware public key address `0x88612078`, file offset `0x12078`. Reading `0x88602078` instead lands in code and fails the curve sanity check.

## Command 17 format and endian

uOFW's KIRK ROM source dispatches CPU command `17` to `kirk_cmd17_sigvry` (`../refs/uofw/src/kirk/kirk-rom.c:257-262`). That routine:

1. checks that the CPU interface is enabled;
2. sets the KIRK public curve;
3. reads 20 bytes of public-key X from `HW_CPU_SRC + 0x00`;
4. reads 20 bytes of public-key Y from `HW_CPU_SRC + 0x14`;
5. reads 20 bytes of message hash from `HW_CPU_SRC + 0x28`;
6. reads signature R and S as two 20-byte fields from `HW_CPU_SRC + 0x3c` and `HW_CPU_SRC + 0x50`;
7. runs ECC verify;
8. sets result `0` on success or `5` on verification failure;
9. sets phase `1` when complete.

This matches libkirk's public `KIRK_CMD17_BUFFER` layout in `../refs/pspdecrypt/libkirk/kirk_engine.h:129-134` and its command 17 wrapper in `../refs/pspdecrypt/libkirk/kirk_engine.c:650-660`: public key `0x28`, message hash `0x14`, signature `0x28`, total `0x64`.

The fields are big-endian 160-bit integers. uOFW states the KIRK ROM works in big-endian mode (`../refs/uofw/src/kirk/kirk-rom.c:3-6`), and libkirk stores the matching public curve as byte arrays consumed by its big-number routines. The generated verifier confirms the original SysMem input validates with big-endian components and fails when each 20-byte component is byte-reversed.

## Public curve source

The primary curve source for command 17 should be uOFW's KIRK ROM reconstruction, specifically `ecc_set_public_curve` in `../refs/uofw/src/kirk/kirk-rom.c:1551-1603`. That source is derived from the dumped KIRK ROM and names command 17 as one of the public-curve commands. libkirk's public curve block at `../refs/pspdecrypt/libkirk/kirk_engine.c:173-183` matches the same family and is useful corroboration, but it is GPL reference code and should not be copied.

Use the uOFW KIRK ROM assignments as the semantic source. The comment above `ecc_set_public_curve` has labels that can be read ambiguously against the register names; the assignments and libkirk agreement are the safer interpretation:

| KIRK ROM assignment | Implementation role |
| --- | --- |
| `HW_ECC_P` words | field prime |
| `HW_ECC_A` words | curve coefficient `a = -3 mod p` |
| `HW_ECC_B` words | curve coefficient `b` |
| `HW_ECC_N` words | scalar order |
| `HW_ECC_Gx/Gy` words | generator point |

The generated verifier records a SHA-256 digest of the concatenated public curve parameters instead of embedding them in this committed note: `91b7c05b39032e8592d9fc0ff4bc2fc2dbba1ceeec22961ea0465f240c599d63`.

## Result and validation requirements

Visible KIRK ROM status behavior is narrow:

| Condition | Result/phase from source |
| --- | --- |
| CPU interface not enabled | result `1` (`KIRK_NOT_ENABLED`), phase `3`, fatal loop via `crash()` |
| ECDSA verification succeeds | result `0` (`KIRK_OPERATION_SUCCESS`), phase `1` |
| ECDSA verification fails | result `5` (`KIRK_ECDSA_DATA_INVALID`), phase `1` |

Command 17 does not call `kirk_is_seeded`, so it does not require command 15 RNG initialization. Unlike libkirk's host API, the KIRK ROM command has no visible size argument; it reads the fixed `0x64` bytes from `HW_CPU_SRC`. A standalone helper API should still require exactly `0x64` input bytes. A device implementation should reject source range faults, non-RAM, or overflow before mutating device state, as host-model rejections rather than invented KIRK status values.

A clean software verifier should enforce these canonical ECDSA checks before the arithmetic operation:

| Check | Required model outcome |
| --- | --- |
| public key is encoded infinity, such as X=0 and Y=0 | unsupported model input until hardware validation behavior is qualified |
| public key coordinate is `>= p` | unsupported model input until hardware validation behavior is qualified |
| public key is not on the public curve | unsupported model input until hardware validation behavior is qualified |
| `r == 0` or `s == 0` | unsupported model input until hardware validation behavior is qualified |
| `r >= n` or `s >= n` | unsupported model input until hardware validation behavior is qualified |
| modular inverse of `s` unavailable | unsupported model input until hardware validation behavior is qualified |
| computed verification point is infinity | unsupported model input until hardware validation behavior is qualified |
| computed X coordinate modulo `n` equals R | success result `0` |

The ROM source exposes only the ECC result bit, not how hardware validates malformed points or zero/out-of-range scalars. Standard ECDSA rejection does not independently prove the hardware result for those encodings. Root therefore keeps them outside the admitted model input domain until evidence qualifies their behavior. For canonical on-curve public keys and nonzero scalars below the order, an ordinary verification mismatch maps to result 5 and a match maps to 0. No successful result may replace missing verification.

## Independent SysMem verification

`build-recovery/kirk-cmd17-research/verify_cmd17_sysmem.py` reconstructs the exact SysMem command 17 input without embedding firmware public-key bytes or signature bytes. It reads:

| Field | Source |
| --- | --- |
| public key | `reboot_01g.bin` VA `0x88612078`, file offset `0x12078`, size `0x28` |
| signature | original SysMem wrapper offset `0x104`, size `0x28` |
| digest input | original SysMem wrapper with word `0` set to `size - 4`, signature range `0x104..0x12b` zeroed, SHA1 over `wrapper + 4` for `size - 4` bytes |

The generated JSON records:

| Check | Result |
| --- | --- |
| generator is on the public curve | true |
| `n * G` is infinity | true |
| firmware public key is on the public curve | true |
| original SysMem command 17 input, big-endian | valid, reason `ok` |
| byte-reversed 20-byte components | invalid, reason `pubkey_not_on_curve` |
| mutated digest byte | invalid, reason `mismatch` |
| mutated signature byte | invalid, reason `mismatch` |
| mutated public key byte | invalid, reason `pubkey_not_on_curve` |
| zero R / zero S | invalid, reason `r_out_of_range` / `s_out_of_range` |
| R=N / S=N | invalid, reason `r_out_of_range` / `s_out_of_range` |

Important hashes from the artifact:

| Field | SHA-256 / digest |
| --- | --- |
| firmware public key | `7ce9c649259662757710fbfded50b740d3042fc7761ac75856e1ed143a5ee703` |
| saved SysMem signature | `65324aeb76992fa6d14bacf6ef7c99b64213ab4b8109a759d62a89327297e316` |
| normalized wrapper | `71abdaf9de62f7f06157ace11841e3a6160dec8bc52e2a4eb52de0fd65ae42a2` |
| message SHA1 | `ec0e21bd36c6be9776f623408d077c2aeac66e35` |
| complete command 17 input | `21293c18782468fe72fa2479eab67315653b0471da78da9eea5a4d7732d28838` |

This verifies the actual original SysMem normalized signature expected by the raw reboot sequence. It also fixes the public-key address boundary: the correct VA is `0x88612078`, not `0x88602078`.

## Clean implementation recommendation

Do not copy pspdecrypt/libkirk `ec.c` or `bn.c`; those files are GPLv2 reference code. Treat them as corroboration only.

There is no existing in-repo ECC or arbitrary-precision implementation. The current runtime crypto code is local SHA1/AES and CMake has no existing Boost or OpenSSL runtime dependency. On this machine, native OpenSSL 3.6.0 is available as a command-line tool and MSYS OpenSSL headers are present, but the repo does not currently link OpenSSL. Boost.Multiprecision headers were not found in the checked MSYS include paths.

The smallest clean runtime implementation is a dedicated command 17 verifier using fixed 160-bit arithmetic over five 32-bit limbs or another compact clean-room integer representation. That keeps the emulator deterministic and avoids adding a binary crypto dependency. The implementation surface is small: parse the fixed 0x64-byte buffer as big-endian fields, validate canonical ECDSA inputs, perform affine point add/double/multiply and modular inverse over the public curve, and return only result `0` or `5` for guest cryptographic data.

If root prefers a library, OpenSSL's EC APIs can represent explicit prime-field curves and OpenSSL 3 is Apache-2.0 licensed, but using it would add build, packaging, and determinism review work. It should not be the default for this narrow reached command.

## Boundary for future code

A bounded command 17 implementation can be admitted for the reached SysMem path with these limits:

- KIRK CPU interface must be explicitly initialized/enabled by device state, as with command 8.
- Source snapshot is the fixed 0x64-byte command 17 buffer from physical memory.
- No destination write is required for command 17 success or failure.
- Completion publishes phase `1` and result `0` or `5`.
- Canonical signature mismatches return result `5`. Noncanonical public keys and zero or out-of-range signature scalars remain unsupported model inputs until their hardware behavior is qualified; malformed host memory/range/device protocol is rejected before state mutation.
- The public curve parameter identity and firmware public-key hash should be included in boot reports.
- No claim is made about undocumented ECC hardware side effects or noncanonical-point quirks beyond the source-visible result mapping.

Root independently reconstructed explicit EC parameters from uOFW register assignments and verified the original SysMem signature with native OpenSSL. The public-key check and signature check passed; mutated message and signature checks failed. Evidence: `build-recovery/kirk-cmd17-root-openssl/verification.json`. This confirms the canonical input and correct public-key offset independently of the worker Python arithmetic; no guest firmware command 17 has executed.

## Independently validated pure verifier

The shipping `ec160` and `kirk-ecdsa` libraries implement fixed 160-bit public-curve verification without a runtime oracle dependency. The curve identity is calculated from the actual compiled parameters. Root reproduced both registered tests, compared 2,200 modular arithmetic cases against Python integers, verified the original SysMem signature, and verified six signatures generated independently by OpenSSL (including zero and maximum SHA-1 digest values). Altered messages and signatures were rejected. Evidence is in `build-recovery/kirk-cmd17-root-openssl/native-verification.json` and `openssl-generated-vectors.json`. These validate the pure mechanism; scheduled device integration and guest firmware execution remain separate gates.

## Scheduled device and native guest validation

The KIRK device now snapshots exactly 100 source bytes at command 17 start, schedules an explicitly configured positive latency, and publishes phase 1/result 0 or 5 at completion. Command 17 does not require a destination register and performs no output DMA. Noncanonical cryptographic inputs reject before scheduling. The pending/completed checkpoint includes the public-key and curve identities.

Native manifests enable it with `kirk_ecdsa_runtime LATENCY "timing evidence"`, alongside the explicitly initialized KIRK profile. The personalized public launcher supplies the same explicitly requested functional latency for commands 8, 11, and 17; this is not measured hardware timing. Reports include command 17 timing and transaction evidence.

Root reproduced the device tests and native guest request/poll/readback tests for valid, mismatched, and noncanonical signatures. An independent isolated guest request using the original SysMem command buffer delivered one event and returned zero; its report repeated byte-for-byte with SHA-256 `67647b6bf4d5f1843f98c1e42335f9a9e87d829af809d39c1fc53a3f3e05dcf1`. Evidence: `build-recovery/cmd17-original-sysmem-guest-root/verification.json`. All 68 active tests passed in the complete shared-build regression suite; the manual hardware matrix was disabled.

The canonical producer still stops before its first KIRK operation at `CACHE 0x14`, PC `0x88600b30`. These isolated device requests do not establish that firmware boot reached command 17.
