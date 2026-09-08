# KIRK personalization research for 6.61 wrapped module handoff

> Historical research/contract record: frontier and next-step statements below describe the investigation at that time. [PLAN.md](../PLAN.md) is the sole current execution plan; [BOOT_RECOVERY.md](BOOT_RECOVERY.md) records the latest canonical checkpoint. Preserve the technical evidence without treating it as a live work queue.

## Finding

The current encrypted producer uses the right source files for reboot's loader boundary: original extraction-only `~PSP` wrappers from the 6.61 PSAR, bound by `profiles/01g-661-predecrypt.json`. The next consumer is also real firmware work: reboot reaches a mandatory KIRK command 8 path that performs the inverse of the signcheck transform before normal PRX decryption.

The `pspIsSignChecked` nonzero-byte heuristic does not establish personalization. Root independently fully decrypted these exact extraction-only wrappers with pspdecrypt, whose local libkirk dispatcher lacks command 5 and command 8. That is strong evidence that the current selected wrappers are decrypt-ready original update wrappers, not already per-console-personalized buffers. Applying reboot's command 8 inverse directly to them would corrupt the header range that pspdecrypt can already decrypt.

The required precursor for the reboot-producer boundary is therefore an in-memory forward signcheck/personalization transform over the exact original wrapper bytes, using an explicit synthetic KIRK key-mesh identity. Reboot's real callback then issues KIRK command 8 and inverses that transform back to the exact original header bytes before continuing into normal PRX decryption. This keeps the raw file hashes immutable while making the pre-kernel handoff match the state expected by the reached reboot code.

## Current frontier

The canonical current producer report is `build-recovery/boot-encrypted-config-root/last_run_report.json`:

- recipe: `01g-661-reboot-sysmem-loadcore-producer-v1`
- scheduler steps: `4128` (the legacy report field is `retired_instructions`;
  `instruction_count_semantics` specifies that architectural exception entry also counts)
- stop reason: `cpu_fault`
- first failure: PC `0x88600b30`, word `0xbcf40000`
- live arguments at the KIRK helper: `a0=0x88612e80`, `a1=0x88612e80`, `a2=8`, `a3=0xd0` before the cache loop

The relevant raw firmware sequence in `../dumps/firmware661/out/PSARDUMPER/reboot_01g.bin` is:

| Address | Word | Meaning for this contract |
| --- | ---: | --- |
| `0x886015c4` | `0x24030005` | prepare unsigned KIRK header mode `5` |
| `0x886015d0` | `0x24030100` | prepare keyseed `0x100` |
| `0x886015e4` | `0xac870010` | store body size at header `+0x10` |
| `0x886015e8` | `0x24060008` | select KIRK command `8` |
| `0x88601600` | `0x0e1802c4` | call KIRK MMIO wrapper at `0x88600b10` |
| `0x88601604` | `0xac642e40` | delay-slot store of source buffer pointer |
| `0x88600b10` | `0x40038000` | read CP0 Config before cache sizing |
| `0x88600b30` | `0xbcf40000` | first `CACHE 0x14,0(a3)` in the D-cache loop |
| `0x88600b58` | `0xac260010` | store command to `0xbde00010` |
| `0x88600b60` | `0xac25002c` | store source to `0xbde0002c` |
| `0x88600b68` | `0xac240030` | store destination to `0xbde00030` |
| `0x88600b70` | `0xac22000c` | start KIRK via `0xbde0000c` |
| `0x88600b78` | `0x8c42001c` | poll KIRK status at `0xbde0001c` |

This is the smallest runtime boundary that should execute next: admit the reached cache instruction semantics, then implement the observed KIRK command 8 MMIO transaction. The input side must install personalized in-memory buffers first; returning a synthetic KIRK success would bypass firmware behavior.

## Original input state across the selected wrappers

The pinned pre-decrypt profile states the admission contract directly: verify each selected module by path, exact size and SHA-256; do not trust external parity booleans (`profiles/01g-661-predecrypt.json:1-10`). Its provenance binds the PSAR payload hash `0fdd5915d48a30a8b5d6f32bc343b5cc1c153c9fc8f03050cd641f9bac0189aa` and `pspdecrypt.exe` hash `1a061869bf8ca94c561f7b9b86dd24a9ee60dfb034c6e86d099c01f339893391` (`profiles/01g-661-predecrypt.json:2448-2466`). The selected module list starts with `/kd/sysmem.prx` hash `4eafd5dbc4c1e671074fb80eb00098d62b0b03f6e2b9b22e466bb88f3db0b8d4` and `/kd/loadcore.prx` hash `cc3793cba954bbf25ba4e1caa00f14daa4e048204ffcadb17c0be2fa99a5f581` (`profiles/01g-661-predecrypt.json:2469-2483`).

A direct scan of the 61 selected files under `../dumps/firmware661/out_extract_only_from_DATA_PSAR_0x200/F0` gives this state:

| Property | Result |
| --- | --- |
| selected files | 61 |
| magic | all 61 are `~PSP` |
| `pspIsSignChecked` heuristic | all 61 true because at least one byte in `0xd4..0x12b` is nonzero |
| PRX header word `0x60` | all 61 are `0x00000000` |
| PRX tag distribution at `0xd0` | 55 `0x4c9494f0`, 5 `0x457b90f0`, 1 `0x380290f0` |

The heuristic result must not be used as an admission proof. pspdecrypt's type-2 path explicitly observes that PSAR PRXes often have nonzero bytes in this range and still proceeds because that area is not used for its decryption path (`../refs/pspdecrypt/PrxDecrypter.cpp:875-941`). The tag set is compatible with the 6.60/6.61 PRX decrypt paths: `0x4c9494f0`, `0x457b90f0`, and `0x380290f0` are present in `g_tagInfo2` (`../refs/pspdecrypt/PrxDecrypter.cpp:376-399`). Root's independent full-decrypt parity with pspdecrypt is the practical evidence that these wrapper bytes are decrypt-ready before any CMD8 inverse.

## PSAR flag and predecessor evidence

`pspPSARGetNextFile` exposes a `signcheck` flag from PSAR metadata byte `0x10f` (`../refs/pspdecrypt/PsarDecrypter.cpp:331-354`). In the local pspdecrypt source, that flag is assigned at the call site (`../refs/pspdecrypt/PsarDecrypter.cpp:500-513`) but no later local use was found. JPCSP's PSAR reader also parses the same flag (`../refs/jpcsp/src/jpcsp/format/PSAR.java:355-371`), but the local search did not find a consumer that applies `pspSignCheck` to extracted PSAR entries before a reboot handoff.

The actual official updater predecessor that prepares reboot's module buffers is not present as a directly identified source implementation in the local refs. The strongest available inference is from the reached reboot consumer: with callback global `0x88612b8c=0x88601620` and wrapper header byte `0x7c=2`, reboot calls the command 8 inverse path before normal loading. Therefore the synthetic producer must provide the predecessor's expected personalized buffer state in memory, while preserving the original wrapper file identity in the manifest and evidence record.

## Signcheck transform and direct-CMD8 hazard

The signcheck transform in `pspdecrypt_lib.cpp` defines the byte movement and KIRK command contract:

- `pspSignCheck` builds a `0xd0` body from original header ranges `0x110..0x14f` and `0x80..0x10f`, XORs it with `check_keys0`, runs KIRK command 5 with header words `[4,0,0,0x100,0xd0]`, XORs with `check_keys1`, then writes `0xd0` bytes back to wrapper offset `0x80` (`../refs/pspdecrypt/pspdecrypt_lib.cpp:34-75`).
- `pspIsSignChecked` is only a heuristic over bytes `0xd4..0x12b`; it does not prove the cryptographic state by itself (`../refs/pspdecrypt/pspdecrypt_lib.cpp:78-91`).
- `pspUnsignCheck` copies wrapper bytes `0x80..0x14f`, XORs with `check_keys1`, runs KIRK command 8 with header words `[5,0,0,0x100,0xd0]`, XORs with `check_keys0`, then writes `0x90` bytes to wrapper offset `0x80` and `0x40` bytes to wrapper offset `0x110` (`../refs/pspdecrypt/pspdecrypt_lib.cpp:96-136`).

The raw reboot callback at `0x88601620` follows the unsign shape. It copies `0xd0` bytes from module header offset `0x80` to the staging buffer, XORs with the constant at `0x88612068`, calls the command 8 helper, XORs with the constant at `0x88612058`, then copies the normalized `0x90 + 0x40` output ranges back into the wrapper header. The constants at those two firmware addresses match the pspdecrypt arrays by SHA-256 identity:

| Reboot address | Length | Identity |
| --- | ---: | --- |
| `0x88612058` | `0x10` | SHA-256 `0606d415e530d388a25ba4ea87ec10d068eae4084648e62e60c47fb896ab414a` |
| `0x88612068` | `0x10` | SHA-256 `6a151cd59750907f254d468d89e18d9570b25e70aeabc8efe9e4490a66d00ad8` |

The caller path is mandatory for this wrapper state. Root traced `0x88606130 -> 0x886061b0 -> 0x886061e8`, where global `0x88612b8c` points to callback `0x88601620`, and the selected wrapper header byte at `0x7c` is `2`. The raw caller window around `0x88606174..0x88606188` branches to the callback path when that byte is `0` or `2`, so the command 8 route is not a descriptor flag that can be turned off while preserving this consumer.

A scratch experiment under `build-recovery/boot-encrypted-config-root/kirk_personalization_experiment.py` validates the required transform shape without mutating production inputs. It uses a named synthetic key-mesh experiment identity, derives the seed-1 effective AES key according to the uOFW shape, applies `pspSignCheck` forward in memory to every selected wrapper, and then applies the command-8 inverse. The report is `build-recovery/boot-encrypted-config-root/kirk_personalization_experiment.json`:

| Result | Value |
| --- | --- |
| selected modules | 61 |
| input profile SHA-256 | `dbfcb8aa350f8e972ecb43e9ecc5b33b9aaef7eaef93926cd11cb1efcbf3fa2b` |
| forward+inverse restored all raw wrappers | true |
| direct inverse on current raw wrappers changed bytes | 61/61 |
| record digest | `eeb6752fbe3bebf23e80082c75f0eb9e28952a1afca553a6a0ae8a405dc67001` |

The current inventory metadata additionally records `~SCE` as rejected, producing
profile SHA-256 `dbfcb8aa350f8e972ecb43e9ecc5b33b9aaef7eaef93926cd11cb1efcbf3fa2b`.
All 404 file identities and 61 selections are unchanged from the experiment.

This establishes the immediate engineering rule: the producer must not feed current raw wrappers into reboot's CMD8 inverse path unchanged. It must install in-memory personalized wrapper bytes derived from the raw wrapper plus the explicit KIRK identity, then let reboot undo that transform.

## KIRK command 8 authority

The local pspdecrypt libkirk headers name command 8 as `KIRK_CMD_DECRYPT_IV_FUSE` and command 5 as `KIRK_CMD_ENCRYPT_IV_FUSE` (`../refs/pspdecrypt/libkirk/kirk_engine.h:136-153`), but the local `sceUtilsBufferCopyWithRange` dispatcher has no cases for command 5 or 8 (`../refs/pspdecrypt/libkirk/kirk_engine.c:732-748`). That source is useful for the host PRX decrypt paths, but not for implementing the reached per-console operation. The amctrl and chnnlsv references still corroborate the command 5/8 header fields: mode 4/5, keyseed `0x100`, and body size passed through `sceUtilsBufferCopyWithRange` (`../refs/pspdecrypt/libkirk/amctrl.c:70-103`, `../refs/uofw/src/kd/chnnlsv/chnnlsv.c:721-756`).

The strongest local source for command 8 behavior is uOFW's KIRK ROM model. It maps the CPU-visible KIRK registers to the `0xbde000xx` interface (`../refs/uofw/src/kirk/kirk-rom.c:138-148`) and dispatches command 8 to `kirk_cmd8_decrypt_perconsole` (`../refs/uofw/src/kirk/kirk-rom.c:220-263`). The command 8 handler accepts unsigned header mode `5`, keyseed `0x100`, reads the body size, sets `PERCONSOLE_KEYSEED = 1`, derives the per-console AES key, decrypts from input offset `0x14`, and then marks phase complete (`../refs/uofw/src/kirk/kirk-rom.c:1277-1297`). The AES-CBC body routine uses a null IV and writes the decrypted result back through DMA (`../refs/uofw/src/kirk/kirk-rom.c:360-383`). The per-console key derivation starts from key mesh 2, chooses key mesh 1 for odd seeds, repeats AES encryption based on the seed, and installs the result as the active AES key (`../refs/uofw/src/kirk/kirk-rom.c:2657-2678`).

JPCSP is not sufficient authority for this step. Its command 8 path accepts keyseed `0x100` but uses a zero AES key (`../refs/jpcsp/src/libkirk/KirkEngine.java:947-978`), and its higher-level KIRK initialization defaults to a dummy fuse ID unless configured (`../refs/jpcsp/src/jpcsp/crypto/KIRK.java:288-297`). That can be useful as an emulator comparison, but it must not define the clean-room firmware contract.

## Handoff interpretation

`docs/BOOT_HANDOFF.md` permits a synthetic handoff to include KIRK state as part of documented pre-kernel machine state, provided every synthesized field lists source bytes, rules, firmware/model version, and provenance (`docs/BOOT_HANDOFF.md:8-16`). It also requires later equivalence with an optional full pre-IPL/IPL path at a named checkpoint when those inputs are available (`docs/BOOT_HANDOFF.md:18-24`). `docs/MMIO.md` similarly says concrete device behavior must reject unknown registers and widths before mutation, and that first concrete devices need explicit evidence and open hardware questions before firmware-recipe enablement (`docs/MMIO.md:10-31`).

Under that contract, an explicit synthetic KIRK key-mesh identity is admissible as a pre-kernel machine-profile seed. It is not host-created kernel state because it represents device state consumed by reboot before kernel initialization. It becomes unfaithful if implemented as a success stub, JPCSP zero key, post-decryption RAM snapshot, synthetic `~PSP` header, direct CMD8 over current raw wrappers, or pre-normalized module buffer with no KIRK identity and no firmware MMIO transaction.

No private hardware key dump is required to define a named synthetic machine identity. The identity must be explicit, deterministic, checkpointed, and reported. It should not claim to be a measured PSP reset identity unless a hardware/full-IPL oracle later provides matching key-mesh state or matching command outputs.

## Smallest implementation boundary

The next implementation should keep the current reboot-producer boundary and execute the firmware-observed path:

1. Keep raw selected wrapper files immutable and verified by path, size and SHA-256.
2. Add an explicit opt-in personalization profile that derives in-memory wrapper buffers by applying the forward signcheck transform to each selected raw wrapper using a named KIRK key-mesh identity.
3. Record, per module, the raw wrapper SHA-256, transformed in-memory SHA-256, source index/path, transform version, and KIRK identity digest. Do not write transformed module copies to source or normal build output.
4. Admit the reached cache operation semantics needed for the `0x88600b30..0x88600b44` D-cache loop before MMIO start.
5. Implement a narrow KIRK MMIO device for the observed command 8 transaction only.
6. Require source, destination, command, header mode, keyseed and body size to match the observed contract: command `8`, header mode `5`, keyseed `0x100`, body size `0xd0`, total buffer `0xe4`.
7. Implement the uOFW command 8 algorithm with the same explicit KIRK identity seed used by the forward input transform.
8. Mutate only the guest DMA destination range requested by firmware.
9. Report each command 8 execution with guest source/destination addresses, input/output sizes and SHA-256 hashes, module path/source index/hash when the source maps to a selected wrapper, header words, KIRK identity digest, algorithm source version, and device status/phase values.
10. Reject any unknown command, unknown register, unsupported width, malformed header, zero body size, unsupported keyseed, non-RAM DMA range, overlapping invalid DMA range, or unimplemented timing/interrupt transition.
11. After the first command 8 succeeds, compare the mutated wrapper header ranges against the original raw wrapper bytes for that module. If the inverse does not restore the exact original header ranges, stop and record the proof failure.

A post-CMD8 boundary would be weaker. It would require proving normalized header bytes and preserving reboot continuation state while bypassing the exact firmware callback that is already reached. The MMIO boundary above keeps reboot in control of the loader sequence and confines synthetic state to the documented device profile.

## Source and licensing pointers for implementation planning

- `../refs/uofw/src/kirk/kirk-rom.c` is the local primary algorithm reference for command 8 and key-mesh derivation.
- `../refs/pspdecrypt/pspdecrypt_lib.cpp` is the local primary transform reference for signcheck/unsigncheck wrapper byte movement and XOR-constant identities.
- `../refs/pspdecrypt/libkirk/kirk_engine.h` gives command identifiers and public API shape, but `../refs/pspdecrypt/libkirk/kirk_engine.c` does not implement command 5 or 8.
- `../refs/pspdecrypt/LICENSE.TXT` is GPLv3. `../refs/pspdecrypt/libkirk/bn.c` and `../refs/pspdecrypt/libkirk/ec.c` state GPLv2 terms. `../refs/pspdecrypt/libkirk/AES.c` states the Rijndael implementation is public domain (`../refs/pspdecrypt/libkirk/AES.c:1-27`). Treat these as reference/licensing inputs; implementation should remain clean-room unless the project explicitly accepts the license consequences.
