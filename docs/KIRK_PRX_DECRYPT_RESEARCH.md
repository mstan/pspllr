# KIRK PRX decrypt research for 6.61 SysMem after CMD8

> Historical research/contract record: frontier and next-step statements below describe the investigation at that time. [PLAN.md](../PLAN.md) is the sole current execution plan; [BOOT_RECOVERY.md](BOOT_RECOVERY.md) records the latest canonical checkpoint. Preserve the technical evidence without treating it as a live work queue.

## Scope

This note traces the actual 6.61 `reboot_01g.bin` path after the mandatory wrapper-personalization inverse returns successfully for the original SysMem wrapper. It covers the continuation through the tag validator at `0x88601858` and the normal PRX decrypt callback at `0x88600d3c`. It does not propose a success stub, a JPCSP zero-key shortcut, a host-installed decrypted ELF, or boot recipe changes.

## Evidence inputs

| Input | Size | SHA-256 |
| --- | ---: | --- |
| `../dumps/firmware661/out/PSARDUMPER/reboot_01g.bin` | `77320` | `89a0a8e97fd32c3087e1f183857a7b2180ed67004be22ad4b441530e9f8238f4` |
| `../dumps/firmware661/root_wrapped_input_verification/F0/kd/sysmem.prx` | `42592` | `4eafd5dbc4c1e671074fb80eb00098d62b0b03f6e2b9b22e466bb88f3db0b8d4` |
| `../refs/uofw/src/kirk/kirk-rom.c` | `87237` | `691a80892bdb3c2d1f7a6a68b786384d1289ee1717601825619aa58cfbe628b3` |
| `../refs/pspdecrypt/PrxDecrypter.cpp` | `53998` | `a297d995c3509dcf985f675a489a351ac9f8b177c6093f40e9bc22038ce5fbb8` |
| `../refs/pspdecrypt/pspdecrypt_lib.cpp` | `10921` | `be8407e385f983a2260b7c190cd25a29f03c0c813d41f6c399cc21fe1066dfbd` |
| `../refs/pspdecrypt/PsarDecrypter.cpp` | `21234` | `02035e10f32529d27c77b35e315dada5881e3a6f32d72e8a5a3fa748a4dcf7f3` |
| `../refs/pspdecrypt/libkirk/kirk_engine.c` | `34657` | `e7950fa875a07e982fb97f3ef587a1a767d5ec847908760efa24d269815d4977` |
| `../refs/pspdecrypt/libkirk/kirk_engine.h` | `7265` | `356d3c303add40ba2dbc0d32e49efd9db1778d0920f50d6c5fd2769789095d13` |

Current native precursor evidence is under `build-recovery/boot-personalized-config-root/`:

| Artifact | SHA-256 | Key fields |
| --- | --- | --- |
| `last_run_report.json` | `341c18dc04021f975cf114edd235676a1df8c3ef04763be617ce74b4f32fa1b5` | recipe `01g-661-personalization-precursor-diagnostic; cache and KIRK device not yet qualified`, `retired_instructions=4128`, first failure PC `0x88600b30`, word `0xbcf40000` |
| `run-identity.json` | `491ba2be0b22718b2a653c20f4dab83592d2f0bd2aa14bb1aed63f3dd6073a98` | manifest SHA `8426f2189a0f9c4d5f918f16635e85a82c2fd4c9fb50a6b7566543a405239de2`, repeat reports identical |
| `native-personalization-parity.json` | `e128b7989c7c721347475e336a8470df720396b41c2dc79d86ba527aec979968` | 61 selected wrappers, all forward transforms matched OpenSSL, all inverse transforms restored original bytes |

The current CPU frontier is still the KIRK helper cache loop at `0x88600b30`. This research is a static continuation trace from raw firmware bytes, using uOFW and pspdecrypt as algorithm references.

## SysMem wrapper state at entry to the normal decrypt path

The original SysMem input is a `~PSP` wrapper with header byte `0x7c = 2`. Its PRX tag bytes at `0xd0..0xd3` are `f0 94 94 4c`, which reboot assembles as integer `0xf094944c`; the little-endian tag convention used by pspdecrypt names the same tag as `0x4c9494f0`. The decrypt-size field bytes at `0xb0..0xb3` are `02 a5 00 00`, giving `0xa502` bytes under the little-endian convention used by the host PRX tooling.

The post-CMD8 callback is expected to restore the exact original wrapper header ranges before the normal decrypt callback runs. For SysMem, the first strict zero check in reboot passes on the original bytes: the range `0xd4..0x103` is all zero. The broader range `0xd4..0x12b` is not all zero because `0x104..0x12b` holds the signature bytes later consumed by reboot's CMD17 check.

Relevant SysMem header range hashes, without embedding the firmware bytes:

| Range | Size | Non-zero bytes | SHA-256 |
| --- | ---: | ---: | --- |
| `0x80..0x14f` | `0xd0` | `147` | `d6c30673c5fe3d0ff99695a82be717953a37bb95ee42d0b02d01d88345279386` |
| `0xd0..0xd3` | `4` | `4` | `d1c00b568c648af4ace58d10f51c1a35a7ec6a340ffdead3914c3d6b2d8ffbc1` |
| `0xd4..0x12b` | `0x58` | `40` | `cc61b283b06b961f0a4dcc260d155fefc36e265da6b76a11fe3ad342ba771942` |
| `0x104..0x12b` | `0x28` | `40` | `65324aeb76992fa6d14bacf6ef7c99b64213ab4b8109a759d62a89327297e316` |
| `0x12c..0x13f` | `0x14` | `20` | `25c1d219c7c9b829de502e0b03b3d7262dfe985158395b27a7be65295dfce1ad` |
| `0x140..0x14f` | `0x10` | `16` | `7a9533d44d787b3d7fa2e100a660cd14c1cacd502530a4d84996c55608864b1e` |

## Firmware continuation after successful CMD8

The reached callback at `0x88601620` performs the inverse of the forward personalization transform. Its KIRK helper at `0x886015c4` creates an unsigned KIRK header with mode `5`, keyseed `0x100`, body size `0xd0`, and command `8`, then calls the shared MMIO wrapper at `0x88600b10`. uOFW's KIRK ROM model maps command 8 to per-console AES-CBC decrypt with `PERCONSOLE_KEYSEED = 1`, null IV, body input at header offset `0x14`, and phase completion afterward (`../refs/uofw/src/kirk/kirk-rom.c:1277-1297`, `../refs/uofw/src/kirk/kirk-rom.c:1813-1823`, `../refs/uofw/src/kirk/kirk-rom.c:2657-2678`).

On return to the loader callback path:

| Address | Raw behavior | Contract implication |
| --- | --- | --- |
| `0x886061f4` | branches to error if CMD8 callback returned non-zero | no host success stub; KIRK result must drive this branch |
| `0x886061fc..0x88606228` | builds tag from wrapper bytes `0xd0..0xd3` and calls `0x88601858` | SysMem tag is re-read after CMD8 normalization |
| `0x88606230` | rejects if validator returns zero | unsupported tags fail with `0x80020148` |
| `0x88606238..0x88606260` | rebuilds the same tag and calls `0x88601858` again | second classification controls the pre-decrypt hook |
| `0x88606264..0x88606284` | if the second validator is non-zero, calls global `0x88612b90`, initialized to `0x8860178c`, with `(0, 0xbfc00200)` | derives a 16-byte value from the boot ROM seed path before normal decrypt |
| `0x8860628c..0x886062a0` | loads callback global `0x88612b88`, initialized to `0x88600d3c`, and calls it as `(wrapper, size, out_size_ptr)` | normal PRX decrypt is firmware-owned continuation |

The tag validator at `0x88601858` loads threshold `0xf093ffff`. Root independently disassembled word `0x7c047804` at `0x8860185c` as `ins a0,zero,0,16`: it clears the low 16 bits of the caller-built tag. The return is unsigned `threshold < transformed_tag`. SysMem therefore compares `0xf093ffff < 0xf0940000`, which is true. This is a static prediction of the continuation, not an executed boot checkpoint; the CPU must execute the original instruction.

The optional callback `0x8860178c` does not issue KIRK. It scans the 16 bytes at `0xbfc00200`; if they are not all zero, it XORs them with the 16-byte firmware value at `0x886120a0` into the scratch pointer held in global `0x88612b7c`. For the current recipe, this is another explicit external seed dependency: the boot-ROM source range must be real or explicitly seeded, and the derived 16-byte output should be reported by hash if used. The routine returns `-2` if called with a non-zero first argument or with all 16 input bytes zero.

## Normal PRX decrypt sequence at `0x88600d3c`

The normal decrypt callback validates pointer arguments, size `>= 0x160`, 64-byte alignment, and address admissibility, then compares wrapper tag bytes against the firmware constant at `0x886120b0`. For SysMem the tag matches, so the callback follows the type-2 path.

The subsequent KIRK command sequence is fixed by raw instructions:

| Step | Reboot call site | KIRK command | Buffer shape and purpose |
| ---: | --- | ---: | --- |
| 1 | `0x88600f54` | `11` | Store `input_size - 4` at wrapper offset `0`, zero wrapper `0x104..0x12b`, and compute SHA1 over wrapper bytes starting at `+4`. The 20-byte result is saved on the stack. |
| 2 | `0x88601034` | `17` | Verify an ECDSA signature using public key material copied from firmware address `0x88612078`, the SHA1 from step 1, and the original signature bytes saved from wrapper `0x104..0x12b`. |
| 3 | `0x88601068` | `7` | Expand the 16-byte tag seed from global `0x88612b7c` by constructing nine 16-byte blocks, setting each block's first byte to its block index, and decrypting `0x90` bytes with static keyseed `0x43`. |
| 4 | `0x886011f4` | `7` | Decrypt the type-2 `id + sha1 + kirkHeader-prefix` region, `0x60` bytes, with static keyseed `0x43`. This matches pspdecrypt's `PRXType2::decrypt` range. |
| 5 | `0x88601314` | `11` | Compute SHA1 over the constructed `0x150`-byte type-2 digest material after storing length `0x14c`; compare the result with the decrypted type-2 SHA1 field. |
| 6 | `0x886013b8` | `7` | Decrypt the 64-byte KIRK CMD1 header fragment after XOR with expanded-seed bytes `0x10..0x4f`; then XOR with expanded-seed bytes `0x50..0x8f`. This matches pspdecrypt's `decryptKirkHeader` shape. |
| 7 | `0x88601484` | `1` | Decrypt the final KIRK CMD1 private block from `wrapper + 0x40` to `wrapper`. The header mode byte is set at `wrapper + 0xa0`, which is source-header offset `0x60`. |

The static keyseed for all command 7 calls is `0x43`. uOFW's command 7 handler accepts unsigned mode `5`, flags `0`, reads the body size, then uses key slot `keyseed + 4`; for keyseed `0x43`, the mesh3 modification branches do not apply because it is in the `0x30..0x72` range (`../refs/uofw/src/kirk/kirk-rom.c:1233-1262`). pspdecrypt's tag table maps SysMem tag `0x4c9494f0` to code `0x43` and the `keys660_k1` seed (`../refs/pspdecrypt/PrxDecrypter.cpp:376-379`).

The type-2 staging sequence is structurally the same as pspdecrypt's `PRXType2` implementation:

- copy the tag from wrapper `0xd0..0xd3`;
- treat `0xd4..0x12b` as the type-2 zero/empty field for the digest material;
- copy the ID from `0x140..0x14f`;
- copy the SHA1 from `0x12c..0x13f`;
- assemble the 64-byte KIRK header from wrapper `0x80..0xaf` plus `0xc0..0xcf`;
- copy KIRK metadata from `0xb0..0xbf`;
- copy the 128-byte PRX header from wrapper `0..0x7f`.

pspdecrypt is useful here as an algorithm oracle, not a replacement for firmware execution. Its type-2 path expands the seed with KIRK7, decrypts the type-2 `id` range, computes SHA1 over the constructed fields, decrypts the KIRK CMD1 header with KIRK7, sets CMD1 mode, and invokes KIRK CMD1 (`../refs/pspdecrypt/PrxDecrypter.cpp:537-575`, `../refs/pspdecrypt/PrxDecrypter.cpp:640-668`, `../refs/pspdecrypt/PrxDecrypter.cpp:875-941`). Reboot additionally performs the earlier CMD11 + CMD17 signature check over the wrapper bytes; pspdecrypt's type-2 code documents the PSAR nonzero-range issue and skips the broader zero rejection (`../refs/pspdecrypt/PrxDecrypter.cpp:886-895`). Reboot only rejects nonzero bytes in `0xd4..0x103`; it saves and uses `0x104..0x12b` as the CMD17 signature.

## CMD1 requirements

The final command is KIRK CMD1 private decrypt, not another unsigned wrapper decrypt. The source starts at `wrapper + 0x40` after reboot has constructed a 0x90-byte signed KIRK header followed by module body bytes.

The relevant header form matches `KIRK_CMD1_HEADER` in pspdecrypt's libkirk reference (`../refs/pspdecrypt/libkirk/kirk_engine.h:61-75`):

| Header offset | Field |
| ---: | --- |
| `0x00..0x0f` | encrypted AES key |
| `0x10..0x1f` | encrypted CMAC key |
| `0x20..0x2f` | CMAC header hash |
| `0x30..0x3f` | CMAC data hash |
| `0x60..0x63` | mode, set to command-1 mode by reboot |
| `0x70..0x73` | data size, copied from wrapper metadata |
| `0x74..0x77` | data offset, copied from wrapper metadata |

uOFW's command 1 handler reads signed-header mode, requires command-1 mode, reads body size and data offset, gets AES key slot 2, then either validates ECDSA signatures or validates CMAC before decrypting the body (`../refs/uofw/src/kirk/kirk-rom.c:644-696`). For this SysMem type-2 route, the constructed header is the CMAC form used by pspdecrypt's `KIRK_CMD1_HEADER`; no separate reboot CMD10 call was observed. In libkirk's implementation, CMD1 delegates to CMD10 only internally when the header is not ECDSA, then AES-CBC-decrypts the body with the decrypted AES key (`../refs/pspdecrypt/libkirk/kirk_engine.c:267-315`, `../refs/pspdecrypt/libkirk/kirk_engine.c:373-413`).

Therefore minimal KIRK device work after CMD8 must include enough CMD1 support for:

1. decrypting the first 32 bytes of the signed header with the KIRK1 AES key;
2. deriving the CMAC key from that decrypted header;
3. AES-CMAC verification over `0x60..0x90` and over `0x60..(0x90 + data_offset + aligned(data_size))` using PSP/KIRK header endianness;
4. AES-CBC body decrypt from `source + 0x90 + data_offset` to destination with the decrypted AES key and null IV;
5. returning the same KIRK status/phase bits consumed by reboot's MMIO wrapper.

This also means KIRK key-slot material, not only the synthetic per-console mesh, becomes part of the explicit machine profile. The profile must distinguish:

- synthetic per-console mesh identity for CMD5/CMD8 personalization;
- static CMD7 keyslot identity for keyseed `0x43`;
- KIRK1/CMD1 keyslot identity for decrypting and CMAC-checking the signed private block;
- public-curve verification identity for CMD17.

No private console key dump is required for the synthetic per-console profile, but a deterministic implementation still needs named, reported key material identities for every KIRK source consumed by the firmware path.

## Decompression order

No decompressor is called inside `0x88600d3c`. That callback returns the decrypted byte count in `*a2` and zero-fills any remaining bytes up to `0x150` when the decrypted size is smaller than `0x150`.

Downstream loader code checks module payload magic after the PRX decrypt stage. The raw reboot image contains the `KL4E` marker at `0x88612104`; code around `0x886064b0..0x88606528` compares candidate payload bytes to that marker and then calls `0x88601e54`. A separate path at `0x88606c8c..0x88606ca8` reports failure text from `0x8861210c` if decompression fails. This establishes the order for the SysMem route as:

1. wrapper personalization inverse through CMD8;
2. tag validation and optional seed callback;
3. normal PRX decrypt through CMD11/CMD17/CMD7/CMD1;
4. loader-level payload inspection;
5. KL4E decompression if the decrypted payload is compressed.

The exact `0x88601e54` decompressor contract was not fully traced in this pass. It should be handled after KIRK command execution advances beyond PRX decrypt, because the live decrypted payload and size will define the real call arguments.

## Likely next unsupported operations

The current observed runtime stop is still the cache instruction at `0x88600b30` inside the shared KIRK MMIO wrapper. Every KIRK call listed above goes through the same wrapper, so cache semantics must be admitted before any of these commands can retire.

After the cache loop, the same helper writes command/source/destination/start registers at `0xbde00010`, `0xbde0002c`, `0xbde00030`, and `0xbde0000c`, polls `0xbde0001c`, may issue a second start write on the continuation path, writes acknowledgement/status registers, and executes the raw word `0x0000000f` before returning. If the CPU core does not already model that raw SPECIAL instruction as the intended synchronization instruction, it is the next likely CPU-only decoder/execution gap after cache. Otherwise, the next blockers are device-model work rather than generic CPU opcodes: KIRK result/phase bits, DMA-visible memory mutation, and exact failure-status behavior.

The tag validator and memory-address checks also use SPECIAL3 bitfield instructions. The post-CMD8 validator has not executed at the current cache frontier. Its decoded INS operation is already within the interpreter instruction family, but its actual continuation still requires a live run; do not replace the original predicate with a host branch.

## Minimal next implementation requirements

A faithful next step is a KIRK device slice driven by the already-observed MMIO wrapper, with explicit profile identities and no success stubs:

1. Implement or gate the cache operation semantics required by `0x88600b30..0x88600b44` without claiming broader cache coherency than the trace needs.
2. Implement KIRK command 8 for the reached unsigned header form: mode `5`, keyseed `0x100`, flags matching uOFW's command 8 check, body size `0xd0`, seed-1 per-console AES-CBC decrypt with null IV.
3. Preserve the current in-memory forward-personalized wrapper input model so CMD8 inverses it back to the exact raw wrapper header ranges. Report raw SHA-256 and transformed SHA-256 per module.
4. Implement KIRK command 11 SHA1 with the header/body convention observed by uOFW: first word is byte-swapped size, body starts at `source + 4`, result is 20 bytes at destination.
5. Implement KIRK command 17 ECDSA verify for the public-curve buffer form used here: 40-byte public point, 20-byte hash, 40-byte signature. This can initially reject with exact KIRK status until the public curve implementation is present; it must not return success without verifying the signature.
6. Implement KIRK command 7 static AES-CBC decrypt for keyseed `0x43`, including unsigned-header validation and the same keyslot identity/reporting convention as command 8.
7. Implement KIRK command 1 CMAC-form private decrypt with keyslot 2, CMAC verification, and AES-CBC body decrypt. ECDSA-form CMD1 can remain unsupported unless a live header reaches it.
8. Report every consumed key identity by digest/domain, not by embedding firmware constants or private material in the source tree.

## Unknowns and review risks

- The local raw trace identifies the SysMem command sequence, but no live run has passed the `0x88600b30` cache instruction yet. The KIRK command order after CMD8 is static until runtime reaches it.
- Root decoded the SPECIAL3 instruction at `0x8860185c` as INS; the predicted tag branch still awaits real firmware execution.
- The optional seed callback at `0x8860178c` depends on bytes at `0xbfc00200`; the current recipe must either derive that boot-ROM seed from a legitimate upstream image or report it as an explicit seed input.
- KIRK status and phase timing are only summarized from uOFW; the native MMIO model must match reboot's polling and acknowledgement sequence exactly.
- The KL4E decompressor call is downstream of successful PRX decrypt. This pass establishes order and marker location, not the decompressor argument contract.
- JPCSP's zero-key CMD8 path is intentionally excluded as evidence for PSP hardware fidelity.
