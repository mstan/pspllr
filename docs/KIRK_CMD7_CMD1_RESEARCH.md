# KIRK CMD7/CMD1 research for the reached 6.61 SysMem decrypt path

## Scope

This note derives the bounded KIRK command 7 and command 1 contracts needed after the existing command 8 personalization path and the command 11/17 checks in the 01g/6.61 `reboot_01g.bin` SysMem path. It is research only. It does not add runtime code, boot wiring, firmware shortcuts, private key constants, or decrypted module snapshots.

Ground truth for the guest producer is the raw reboot image. uOFW's KIRK ROM transcription is the primary algorithm source for command validation and result behavior. pspdecrypt/libkirk is used only as a compatibility/key-profile reference; its GPL implementation must not be copied or linked.

## Evidence inputs

| Input | Size | SHA-256 |
| --- | ---: | --- |
| `../dumps/firmware661/out/PSARDUMPER/reboot_01g.bin` | `77320` | `89a0a8e97fd32c3087e1f183857a7b2180ed67004be22ad4b441530e9f8238f4` |
| `../dumps/firmware661/root_wrapped_input_verification/F0/kd/sysmem.prx` | `42592` | `4eafd5dbc4c1e671074fb80eb00098d62b0b03f6e2b9b22e466bb88f3db0b8d4` |
| `../refs/uofw/src/kirk/kirk-rom.c` | `87237` | `691a80892bdb3c2d1f7a6a68b786384d1289ee1717601825619aa58cfbe628b3` |
| `../refs/uofw/src/reboot/kirk.c` | `15604` | `e5cf0bd723bed954650cdf29b27c2971272157ccf47c25b4345c0e4d2828c94a` |
| `../refs/pspdecrypt/PrxDecrypter.cpp` | `53998` | `a297d995c3509dcf985f675a489a351ac9f8b177c6093f40e9bc22038ce5fbb8` |
| `../refs/pspdecrypt/libkirk/kirk_engine.c` | `34657` | `e7950fa875a07e982fb97f3ef587a1a767d5ec847908760efa24d269815d4977` |
| `../refs/pspdecrypt/libkirk/kirk_engine.h` | `7265` | `356d3c303add40ba2dbc0d32e49efd9db1778d0920f50d6c5fd2769789095d13` |

Generated read-only evidence is under `build-recovery/kirk-cmd7-cmd1-research/`:

| Artifact | SHA-256 | Purpose |
| --- | --- | --- |
| `evidence.json` | `c6e5093c4f5c3af713c43c29a693290a8b162ada29e043aaee769e4611030cf7` | file identities, SysMem wrapper field hashes, selected raw reboot decode windows |
| `key_profile.json` | `c311ce8bb807ada01d26f8d178327cdfecb30c2f6fec49143f07b1415a4f77b6` | public compatibility key-profile hashes only, no raw keys |

The SysMem wrapper identity relevant to this path is:

| Field | Value |
| --- | --- |
| wrapper magic | `~PSP` |
| wrapper type byte at `0x7c` | `2` |
| tag bytes at `0xd0..0xd3`, host little-endian u32 | `0x4c9494f0` |
| same tag bytes as a big-endian word | `0xf094944c` |
| decrypt size at `0xb0..0xb3`, host little-endian u32 | `0xa502` |
| `0xd4..0x103` nonzero count | `0` |
| `0x104..0x12b` nonzero count | `40` |

The useful wrapper range hashes are in `evidence.json`; the committed note intentionally does not embed the wrapper bytes.

## Reached raw reboot producer

The shared KIRK MMIO wrapper at `0x88600b10` performs the cache loop, writes command/source/destination/start registers, polls phase/status, acknowledges, and returns the KIRK result register on the normal completion path. The raw words prove the register protocol:

| PC | Word | Effect |
| --- | --- | --- |
| `0x88600b58` | `0xac260010` | stores `a2` to `0xbde00010` command |
| `0x88600b60` | `0xac25002c` | stores `a1 & 0x1fffffff` source to `0xbde0002c` |
| `0x88600b68` | `0xac240030` | stores `a0 & 0x1fffffff` destination to `0xbde00030` |
| `0x88600b70` | `0xac22000c` | stores `1` to `0xbde0000c` start |
| `0x88600b78` | `0x8c42001c` | polls `0xbde0001c` phase/status |
| `0x88600bb4` | `0x8c630014` | reads `0xbde00014` result |
| `0x88600bc4` | `0xac220028` | writes phase acknowledge register `0xbde00028` |

The command 7 helper at `0x88600c1c` constructs a 0x14-byte unsigned KIRK header in guest RAM, then calls the wrapper with source and destination equal to the header address and command `7`:

| PC | Word | Effect |
| --- | --- | --- |
| `0x88600c24` | `0xac830000` | header word `+0x00 = 5` |
| `0x88600c30` | `0xac86000c` | header word `+0x0c = keyseed` |
| `0x88600c3c` | `0xac870010` | header word `+0x10 = body_size` |
| `0x88600c40` | `0xac800004` | header word `+0x04 = 0` |
| `0x88600c44` | `0xac800008` | header word `+0x08 = 0` |
| `0x88600c54` | `0x0e1802c4` | calls `0x88600b10` with command `7` in the delay slot setup path |

The normal decrypt callback at `0x88600d3c` reaches three command 7 calls and one command 1 call for the original SysMem type-2 wrapper:

| Step | PC | Command | Destination | Source | Size / keyseed | Purpose |
| ---: | --- | ---: | --- | --- | --- | --- |
| 1 | `0x88600f58` | `11` | wrapper | wrapper | `input_size - 4` SHA input | computes SHA1 over wrapper bytes after storing `input_size - 4` at wrapper `+0` |
| 2 | `0x88601038` | `17` | CMD17 verification buffer | same | `0x64` input form | verifies the wrapper signature copied from `0x104..0x12b` using public key at reboot `0x88612078` |
| 3 | `0x88601068` | `7` | `0xbfc00280` | `0xbfc00280` | body `0x90`, seed `0x43` | expands the 16-byte tag seed into nine 16-byte blocks |
| 4 | `0x886011f4` | `7` | `0xbfc00340` | `0xbfc00340` | body `0x60`, seed `0x43` | decrypts the type-2 `id + sha1 + KIRK-header-prefix` staging range |
| 5 | `0x88601314` | `11` | wrapper | wrapper | constructed `0x14c` SHA input | compares constructed type-2 digest material with the decrypted SHA1 field |
| 6 | `0x886013b8` | `7` | `0xbfc00340` | `0xbfc00340` | body `0x40`, seed `0x43` | decrypts the 64-byte command-1 header fragment after XOR with expanded-seed bytes |
| 7 | `0x88601484` | `1` | wrapper | wrapper `+0x40` | signed private block | decrypts the final KIRK command-1 body into the wrapper start |

The decompiled uOFW reboot source in `../refs/uofw/src/reboot/kirk.c` is useful for the high-level KIRK helper shape: `sub_0CC4(arg0, size, seed)` writes unsigned mode `5`, keyseed, and body size, then calls `sub_0BB8(arg0, arg0, 7)`; the normal callback issues command 7 sizes `0x90`, `0x60`, and `0x40`, then command 1 with destination `s0` and source `s0 + 0x40`. The raw 6.61 reboot bytes are the authority where they differ from that older decompilation.

The reached raw CMD1 flag setup is:

| PC | Word | Effect |
| --- | --- | --- |
| `0x88601418` | `0x26050080` | starts a zero-fill at wrapper `+0x80` |
| `0x88601428` | `0x28820030` | loop bound is `0x30` bytes |
| `0x88601430` | `0xa0600000` | writes zero through wrapper `+0x80..+0xaf` |
| `0x88601438` | `0xa20200a0` | sets only wrapper `+0xa0 = 1`, which is CMD1 mode at source `+0x60` |

Because CMD1 source is wrapper `+0x40`, the raw setup leaves source `+0x64` / wrapper `+0xa4` sign mode as zero and source `+0x68` / wrapper `+0xa8` wipe flag as zero. The older uOFW reboot decompilation text that sets wrapper `+0xa4` must not be used as the reached 6.61 contract.

## Endianness contract

The PSP CPU stores header fields as little-endian words. uOFW documents KIRK as a big-endian engine. This is why the guest word value `5` at unsigned header offset `0x00` is seen by KIRK as `0x05000000`, and why guest word `0x43` at offset `0x0c` is seen as keyseed `0x43` by `HW_DMA_BUF[3] >> 24`. Body size is explicitly byte-swapped by `kirk_unsigned_header_read_body_size()` from offset `0x10`. Signed command 1 is the same shape: reboot sets byte `1` at source offset `0x60`, producing KIRK mode word `0x01000000`; uOFW byte-swaps signed body size/data offset reads from source offsets `0x70` and `0x74`.

An implementation must not reinterpret these headers as native C structs without explicit little-endian-to-KIRK conversion at the boundary.

## Command 7 exact bounded contract

Primary ROM source: `../refs/uofw/src/kirk/kirk-rom.c:1233-1269`, `:1655-1663`, `:1813-1823`, `:1965-1972`, `:2091-2097`.

For the reached SysMem path, support only:

| Field | Required value |
| --- | --- |
| command register | `7` |
| CPU interface | explicitly initialized/enabled by device profile |
| source/destination | post-IPL boot-data-window physical spans; CPU producer uses K1 aliases `0xbfc00280` and `0xbfc00340`, and the MMIO wrapper masks them to physical `0x1fc00280` and `0x1fc00340` |
| header size | at least `0x14` readable at source |
| unsigned header mode | guest word `5`, KIRK word `0x05000000` |
| keyseed/class word | guest word `0x00000043` at `+0x0c`; KIRK sees big-endian word `0x43000000`, extracts seed as `word >> 24`, and extracts command class as `word & 0x00030000` |
| command class | reached class mask `0`; guest little-endian bits 8/9 in the `+0x0c` word are clear |
| unused reached header words | guest words at `+0x04` and `+0x08` are zero in the raw reboot helper; nonzero values there should be unsupported model input for this bounded path, not claimed hardware `INVALID_MODE` |
| body sizes reached | `0x90`, `0x60`, `0x40` |
| body source | `source + 0x14` |
| output | destination offset `0`, exactly `body_size` bytes |
| cipher | AES-128-CBC decrypt, null IV |
| overlap | allowed only by snapshotting the entire source header/body at start |

ROM ordering and result mapping:

1. If KIRK is not enabled, uOFW's `kirk_check_enabled()` sets result `KIRK_NOT_ENABLED = 1` and calls `crash()`; normal phase/completion behavior is not qualified by this path. The current model should require explicit initialized KIRK state rather than emulate an uninitialized transaction.
2. Read unsigned header `0x00..0x0f`; require mode `0x05000000` and class mask `(big_endian_word_at_0x0c & 0x00030000) == 0`, else result `KIRK_INVALID_MODE = 2`, phase `1`. The ROM routine does not use the separate `+0x04` and `+0x08` words for this class check.
3. Read body size from `source + 0x10`, byte-swap to host integer; require nonzero, else result `KIRK_DATA_SIZE_ZERO = 16`, phase `1`.
4. Re-read unsigned header; require keyseed `< 0x80`, else result `KIRK_INVALID_DEC_SEED = 15`, phase `1`.
5. Select physical KIRK keyslot `keyseed + 4`. For reached seed `0x43`, physical keyslot id is `0x47`; the mesh3 mutation branches in uOFW do not apply because `0x43` is outside the affected `0x20..0x2f` and `0x6c..0x7b` windows. pspdecrypt's compatibility keyvault is indexed differently: `kirk_4_7_get_key(header->keyseed)` returns `keyvault[keyseed]` directly, so public compatibility seed `0x43` is row `67`, not row `71`.
6. AES-CBC-decrypt from `source + 0x14` to destination with null IV. uOFW's `aes_decrypt_cbc()` reads a full 16-byte final cipher block even when `body_size` is not block-aligned, then sets `HW_DMA_BUF_SIZE = SIZE` before the final DMA write. Therefore the source-read span is `align16(body_size)`, while the guest-visible output is exactly `body_size` bytes. The same primitive serves CMD1, whose reached SysMem body size is `0xa502`; its partial-final-block output is a reached case. The three reached CMD7 body sizes are block-aligned. Set result `KIRK_OPERATION_SUCCESS = 0`, phase `1`.

The MMIO model should treat non-`0x43` CMD7 seeds and non-reached sizes as unsupported model inputs unless a later reached path proves them. If root chooses to return uOFW hardware result codes for malformed command 7 headers, those codes are source-backed only for the ordering above; unsupported-scope rejection is a model boundary, not a claim about hardware for every caller.

## Command 1 exact bounded contract

Primary ROM source: `../refs/uofw/src/kirk/kirk-rom.c:644-696`, `:1636-1652`, `:1666-1698`, `:1698-1754`, `:1813-1836`, `:1840-1868`, `:1870-1895`, `:1993-2007`, `:2038-2044`, `:2091-2097`. pspdecrypt compatibility structs are in `../refs/pspdecrypt/libkirk/kirk_engine.h:61-75`.

For the reached SysMem path, support only the CMAC-form command 1 block constructed by reboot immediately before `0x88601484`:

| Field | Required value / source |
| --- | --- |
| command register | `1` |
| CPU interface | explicitly initialized/enabled by device profile |
| destination | wrapper base physical address |
| source | wrapper base physical address + `0x40` |
| source header size | `0x90` bytes minimum |
| mode at source `+0x60` | KIRK word `0x01000000`; reboot writes byte `1` at wrapper `+0xa0` |
| sign mode at source `+0x64` | raw 6.61 SysMem path leaves this word zero; CMAC form, ECDSA bit not set |
| wipe flag at source `+0x68` | raw 6.61 SysMem path leaves this word zero |
| body size/data offset | read from source `+0x70/+0x74`, byte-swapped |
| CMAC key unwrap | decrypt first `0x20` source bytes with keyslot `2` / KIRK1 AES key and null IV; second block becomes CMAC key |
| header CMAC input | source `+0x60..+0x8f`, length `0x30` |
| body CMAC input | source `+0x60`, length `align16(0x30 + data_offset + body_size)` |
| header CMAC expected | source `+0x20..+0x2f` |
| body CMAC expected | source `+0x30..+0x3f` |
| body decrypt key | decrypt first `0x10` source bytes with keyslot `2` / KIRK1 AES key and null IV |
| body decrypt input | source `+0x90 + data_offset` |
| output | destination offset `0`, exactly `body_size` bytes |
| cipher | AES-128-CBC decrypt, null IV |
| overlap | allowed only by snapshotting the full checked source span at start |

ROM ordering and result mapping:

1. If KIRK is not enabled, uOFW sets result `KIRK_NOT_ENABLED = 1` and calls `crash()`; normal phase/completion behavior is not qualified by this path. The current model should require explicit initialized KIRK state rather than emulate an uninitialized transaction.
2. Read signed command mode at source `+0x60`; require `0x01000000`, else result `KIRK_INVALID_MODE = 2`, phase `1`.
3. Read body size and data offset from source `+0x70/+0x74`, byte-swap both; require body size nonzero, else result `KIRK_DATA_SIZE_ZERO = 16`, phase `1`.
4. Select AES keyslot `2` and read sign mode from source `+0x64`.
5. If the ECDSA sign-mode bit is set, uOFW follows the command-1 ECDSA path. That path is not required by the reached SysMem type-2 contract and should be model-unsupported until a reached header proves it.
6. For CMAC form, decrypt the CMAC key from source `+0x00..+0x1f`, compute the header CMAC over source `+0x60` length `0x30`, re-check that the body size/data offset words read after the second header-CMAC block, before processing the final `+0x80` block, still match the earlier values, and compare against source `+0x20..+0x2f`. Mismatch sets result `KIRK_HEADER_SIG_INVALID = 3`, phase `1`.
7. Compute body CMAC over source `+0x60` length `align16(0x30 + data_offset + body_size)` and compare against source `+0x30..+0x3f`. Mismatch sets result `KIRK_DATA_SIG_INVALID = 4`; uOFW then conditionally zeroes the full source header/body if the wipe flag at source `+0x68` reads as engine big-endian mask `0x01000000`, which corresponds to guest little-endian byte bit 0 / guest word value `1` at `+0x68`. The reached raw SysMem path has wipe flag zero, so the wipe-on-failure side effect is not part of the minimal accepted path.
8. Decrypt the body AES key from source `+0x00..+0x0f` with keyslot `2`, AES-CBC-decrypt from `source + 0x90 + data_offset` to destination. As with CMD7, uOFW reads a rounded-up final 16-byte cipher block but writes exactly `body_size` bytes. Set result `0`, phase `1`.

The model must validate the entire readable source span before mutating destination: at minimum `0x90 + data_offset + align16(body_size)` bytes for CMAC verification and `0x90 + data_offset + body_size` for output. Destination must have `body_size` writable bytes. For the reached SysMem CMD1 call, these are Main RAM wrapper-buffer spans: the CPU passes destination `s0` and source `s0 + 0x40`, and the MMIO wrapper masks those KSEG0/KSEG1-style guest pointers to physical Main RAM. This is distinct from the CMD7 scratch calls, which target the explicit post-IPL boot-data window at physical `0x1fc00280`/`0x1fc00340`. Overlap with the source is reached and must be implemented by staging a source snapshot and atomically publishing destination on completion.

## Key and data profile requirements

Primary uOFW records keyslot identities and derivation steps, not a clean implementation-ready table of every raw key byte. Therefore the implementation should receive an explicit key profile and refuse to construct one implicitly.

Required key/data inputs for this bounded path:

| Purpose | Required identity | Source-backed reason |
| --- | --- | --- |
| CMD7 static AES key | keyseed `0x43`, physical KIRK keyslot id `0x47`, 16 bytes | uOFW command 7 uses physical keyslot `keyseed + 4`. pspdecrypt's compatibility accessor indexes `keyvault[keyseed]` directly, so public compatibility row `0x43` has SHA-256 `8bd59d241238f1ea4e3ac7d410672a839fd62dbe4bb424df55c8678289f4188a` under source SHA `e7950fa875a07e982fb97f3ef587a1a767d5ec847908760efa24d269815d4977`. This is compatibility evidence, not a measured hardware key dump. |
| CMD1 KIRK1 AES key | keyslot id `2`, 16 bytes | uOFW command 1 selects keyslot `2`; pspdecrypt's public `kirk1_key` has SHA-256 `cc8df6fadcd994f857a96c76e1e88d520f5ee5964a5d61b09946d21f6add0421` under the same source SHA. This is compatibility evidence, not a measured hardware key dump. |
| PRX tag seed | SysMem tag `0x4c9494f0`, code `0x43`, 16 bytes | pspdecrypt maps the SysMem tag to `keys660_k1` and code `0x43`; the raw seed should remain supplied by boot-data/profile tooling and recorded by hash, not embedded in runtime source |
| Wrapper source data | original or command-8-restored SysMem `~PSP` bytes | raw wrapper hash `4eafd5dbc4c1e671074fb80eb00098d62b0b03f6e2b9b22e466bb88f3db0b8d4`; header field hashes are in `evidence.json` |
| KIRK initialization state | explicit initialized CPU-interface profile | uOFW command handlers call `kirk_check_enabled()`; initialization state is not a reset default claim |

The pspdecrypt key hashes are compatibility evidence only. If a primary hardware/ROM key profile is added later, it should replace or qualify those fields by identity without changing the algorithm contract. Independent public-table verification of the corrected keyseed indexing produced these non-secret hashes: seed row `0x43` SHA-256 `8bd59d241238f1ea4e3ac7d410672a839fd62dbe4bb424df55c8678289f4188a`, KIRK1 SHA-256 `cc8df6fadcd994f857a96c76e1e88d520f5ee5964a5d61b09946d21f6add0421`, the 32-byte CMD7/KIRK1 bundle SHA-256 `89b6742683a978dab4674a1f14480e257aa542116eac1192cb431758538f6a05`, a nine-block synthetic input SHA-256 `76980802ea4592e917a6272d8eb02f6c32575b5161423141e57b1f5ce7a94a03`, and its seed-`0x43` AES-CBC output SHA-256 `adab0ffef6867aadbf5e2e04bf05be900d65e6d9f9475c1a30fab1267b3503d4`.

## Minimal pure helper API proposal

A clean implementation can live below the MMIO device and expose only deterministic pure transforms. Suggested shape:

```cpp
struct KirkKeyProfile final {
  std::array<std::uint8_t, 16> cmd7_keyseed_43_keyslot_47;
  std::array<std::uint8_t, 16> cmd1_keyslot_2_aes_key;
  std::string profile_identity;
  std::string evidence_identity;
  std::string cmd7_key_sha256;
  std::string cmd1_key_sha256;
};

enum class KirkBoundedStatus : std::uint32_t {
  OperationSuccess = 0,
  NotEnabled = 1,
  InvalidMode = 2,
  HeaderSigInvalid = 3,
  DataSigInvalid = 4,
  InvalidDecSeed = 15,
  DataSizeZero = 16,
};

struct KirkTransformResult final {
  KirkBoundedStatus status;
  std::vector<std::uint8_t> output;
  std::string evidence;
};

KirkTransformResult decrypt_cmd7_seed43_reached(
    const KirkKeyProfile& keys,
    std::span<const std::uint8_t> source_header_and_body,
    std::uint32_t reached_body_size);

KirkTransformResult decrypt_cmd1_cmac_reached(
    const KirkKeyProfile& keys,
    std::span<const std::uint8_t> signed_header_and_body_snapshot);
```

The helper should:

- parse guest little-endian header bytes exactly as uOFW's big-endian KIRK reads see them;
- validate profile identity and key hashes before use;
- return source-backed KIRK statuses only for the validated ordering above;
- reject unsupported model scope separately from KIRK hardware statuses for non-`0x43` seeds, non-reached CMD7 sizes, ECDSA-form CMD1, absent initialization identity, unreadable spans, malformed sizes that overflow host bounds, or unqualified wipe-on-CMAC-failure paths;
- never perform partial output writes; MMIO completion should publish output atomically after the pure helper succeeds or reports an explicit KIRK status;
- snapshot source bytes at command start before overlap can corrupt later reads.

## Hardware and model limits

These points remain unqualified by the current local evidence:

- exact cycle latency for CMD7 and CMD1;
- whether hardware reports the same phase/status bits for every malformed header/busy/ack edge outside the reached register protocol;
- all keyseed behavior outside reached seed `0x43`;
- command 1 ECDSA-form private block behavior in this boot path;
- CMAC-failure wipe side effects for nonzero wipe-flag headers; reached raw SysMem leaves source `+0x68` zero;
- DMA/cache visibility beyond the existing explicit cache/DMA model boundaries.

The next implementation should be bounded to the raw SysMem forms above and keep broader command 7/command 1 behavior fail-closed.

## Root verification and explicit key-profile tooling

Root independently reconstructed the raw 6.61 buffer operations at `0x8860106c..0x88601318` and `0x886013b0..0x88601488`. Native OpenSSL verified the constructed type-2 SHA-1 and both CMD1 CMAC tags. The reconstructed CMD1 input has body size 42,242, data offset 128, sign mode zero, and wipe flag zero. Its SHA-256 is `3f5b0d72fcad5f3a2368332f07f21c07f81614051b3ddeb9b14edb89ed3118e7`; decryption produces a `KL4E` payload with SHA-256 `978e40e10179c855fde109bb735e6a4fe30901b81715b4ab29a7c1cad0925c36`. Evidence: `build-recovery/sysmem-cmd1-root-openssl/verification.json`. This is independent reference construction, not canonical firmware execution.

`tools/boot/derive_kirk_key_profile.py --output-dir build-recovery/kirk-static-key-profile` extracts only the public data declarations from the pinned source. It saves a 32-byte input (CMD7 seed-43 key followed by CMD1 key-slot-2 key) and provenance JSON. Runtime code does not contain those key bytes or execute reference code. Tests pin the bundle hash and reject changed sources and output aliases. This compatibility profile is explicit and replaceable by independently captured data.

The pure local AES-CMAC helper follows [NIST SP 800-38B](https://csrc.nist.gov/pubs/sp/800/38/b/upd1/final). Root reproduced its NIST vectors and length-rejection tests, compared 96 cases against native OpenSSL across empty/partial/complete blocks, and verified both original SysMem tags. Evidence: `build-recovery/cmac-root-verification.json`. CMD7/CMD1 device integration remains separate.
