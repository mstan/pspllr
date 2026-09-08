# KIRK boot seed dependency research

> Historical research/contract record: frontier and next-step statements below describe the investigation at that time. [PLAN.md](../PLAN.md) is the sole current execution plan; [BOOT_RECOVERY.md](BOOT_RECOVERY.md) records the latest canonical checkpoint. Preserve the technical evidence without treating it as a live work queue.

## Scope

This note traces the post-CMD8 seed dependency reached by the 6.61 `reboot_01g.bin` SysMem path. It answers only the bounded question: what produces or must populate the 16 bytes read from `0xbfc00200`, how those bytes feed the later PRX decrypt path, and whether deriving a synthetic handoff seed from the public 6.60/6.61 PRX key table is defensible.

The implementation section below records the explicit handoff input and bounded runtime support added after this research. It does not establish a hardware reset value.

## Evidence inputs

| Input | Size | SHA-256 |
| --- | ---: | --- |
| `../dumps/firmware661/out/PSARDUMPER/reboot_01g.bin` | `77320` | `89a0a8e97fd32c3087e1f183857a7b2180ed67004be22ad4b441530e9f8238f4` |
| `../refs/uofw/src/reboot/kirk.c` | `15604` | `e5cf0bd723bed954650cdf29b27c2971272157ccf47c25b4345c0e4d2828c94a` |
| `../refs/uofw/src/reboot/elf.c` | `39796` | `49e03c669f8082ee84bfccce5f67189ea35d21efca72a551fe4e32179158eb15` |
| `../refs/uofw/src/kd/loadcore/loadelf.c` | `76738` | `6339d4634eeb90a0933bab77688bfce1e4b3253fe4ab2361ca69b3a1ce097c90` |
| `../refs/uofw/src/kd/loadcore/loadcore.c` | `106243` | `7e04263603047db756491ddae8dc9f8b8ecb66310b458d394536c76d8c43f919` |
| `../refs/uofw/src/kd/memlmd/memlmd_02.c` | `33769` | `47710c9c4564c1e3959ab5612d24a29b65101df9267f6c115603c558f6a90521` |
| `../refs/uofw/include/memlmd.h` | `2585` | `509b7e92c94ac0ea922f00c33433324ae249aaadfd37b0011e763e86a83f6c89` |
| `../refs/uofw/src/preipl/loader.S` | `4175` | `ea92402fba891bba6b355cd53820b41b11322db0f4a3689b61f9efab11817879` |
| `../refs/pspdecrypt/PrxDecrypter.cpp` | `53998` | `a297d995c3509dcf985f675a489a351ac9f8b177c6093f40e9bc22038ce5fbb8` |
| `../refs/jpcsp/src/jpcsp/memory/mmio/MMIO.java` | `18805` | `fe9f30bdda27795e08b71eceff11a8e472342b12b1ddbe2b66071cd2ea9c709e` |
| `../refs/jpcsp/src/jpcsp/HLE/modules/memlmd.java` | `6182` | `7ffa53bc37e7aec966b6442a06979982d00d0618fbfff985a34037fe88cb5bbf` |

The raw firmware evidence below is the controlling source for the reached reboot path. uOFW is used as source-level corroboration where it matches the raw behavior or names the firmware API. pspdecrypt and JPCSP are compatibility/oracle references, not hardware records.

## Raw firmware proof

The reached post-CMD8 path builds the PRX tag from bytes `0xd0..0xd3`, calls the predicate at `0x88601858`, and when the predicate succeeds calls callback global `0x88612b90` with `(a0=0, a1=0xbfc00200)`.

| Address | Word | Disassembly | Seed implication |
| --- | ---: | --- | --- |
| `0x88606224` | `0x0e180616` | `jal 0x88601858` | first tag predicate call |
| `0x8860625c` | `0x0e180616` | `jal 0x88601858` | second tag predicate call controls seed callback |
| `0x8860626c` | `0x3c128861` | `lui s2,0x8861` | prepare callback-global base |
| `0x88606270` | `0x8e522b90` | `lw s2,0x2b90(s2)` | load callback global `0x88612b90` |
| `0x88606274` | `0x3c19bfc0` | `lui t9,0xbfc0` | prepare source address high bits |
| `0x88606278` | `0x00002021` | `move a0,zero` | first callback argument is zero |
| `0x8860627c` | `0x0240f809` | `jalr s2` | call registered seed callback |
| `0x88606280` | `0x37250200` | `ori a1,t9,0x200` | delay-slot source argument is `0xbfc00200` |
| `0x88606284` | `0x1440ffc2` | `bnez v0,0x88606190` | nonzero callback result rejects the module |

There is another raw call site with the same callback and arguments at `0x8860582c..0x88605854`. uOFW's reboot ELF source has the same source-level shape: `callback3(0, 0xBFC00200)` in `../refs/uofw/src/reboot/elf.c:586` and again at `../refs/uofw/src/reboot/elf.c:740`. Kernel loadcore has the same handoff through `g_setMaskFunc(0, HWPTR(0xBFC00200))` or direct `memlmd_F26A33C3(0, HWPTR(0xBFC00200))` in `../refs/uofw/src/kd/loadcore/loadelf.c:1183-1188` and `../refs/uofw/src/kd/loadcore/loadcore.c:2235-2240`, `../refs/uofw/src/kd/loadcore/loadcore.c:2290-2296`.

The predicate at `0x88601858` is:

| Address | Word | Disassembly | Meaning |
| --- | ---: | --- | --- |
| `0x88601858` | `0x3c02f093` | `lui v0,0xf093` | threshold high word |
| `0x8860185c` | `0x7c047804` | `ins a0,zero,0,16` | clear low 16 bits of the tag argument |
| `0x88601860` | `0x3442ffff` | `ori v0,v0,0xffff` | threshold `0xf093ffff` |
| `0x88601864` | `0x03e00008` | `jr ra` | return |
| `0x88601868` | `0x0044102b` | `sltu v0,v0,a0` | return `0xf093ffff < (tag & 0xffff0000)` |

For the current SysMem wrapper, raw bytes `f0 94 94 4c` are assembled by reboot as `0xf094944c`, then transformed to `0xf0940000`; the predicate returns true. The little-endian tag name used by pspdecrypt for the same bytes is `0x4c9494f0`.

The seed callback at `0x8860178c` is not a KIRK operation. It validates and transforms bytes:

| Address range | Raw behavior |
| --- | --- |
| `0x88601790` | if `a0 != 0`, return `-2` |
| `0x88601798..0x886017c0` | scan 16 bytes at `a1`; if all are zero, return `-2` |
| `0x886017c8..0x886017d4` | prepare firmware XOR table at `0x886120a0` and global base `0x88610000` |
| `0x886017dc` | load destination pointer from global `0x88612b7c` |
| `0x886017e4..0x88601800` | write `source[i] ^ table[i]` to `destination[i]` for `i=0..15` |
| `0x88601804..0x8860180c` | return `0` |

The raw firmware data for this transform is:

| Item | Value |
| --- | --- |
| `0x88612b7c` initial value | `0xbfc00220` |
| adjacent globals | `0x88612b80 = 0xbfc00280`, `0x88612b84 = 0xbfc00340` |
| XOR table SHA-256 | `27b6cc02a95818f8b372bc1b86b02cb9d86ce28ca7b000ea77ba6018582104cd` |

The resulting firmware equation for this 01g path is:

```text
bytes[0xbfc00220..0xbfc0022f] = bytes[0xbfc00200..0xbfc0020f] XOR reboot_01g[0x886120a0..0x886120af]
```

## Consumers of the destination pointer

An aligned instruction scan for immediate `0x2b7c` in the raw reboot image found four code uses relevant to `0x88612b7c`:

| Address | Word | Disassembly | Meaning |
| --- | ---: | --- | --- |
| `0x88600d98` | `0x8e712b7c` | `lw s1,0x2b7c(s3)` | normal decrypt callback loads the seed destination pointer |
| `0x88601594` | `0x8e652b7c` | `lw a1,0x2b7c(s3)` | failure path clears the 16-byte destination buffer |
| `0x886017dc` | `0x8d242b7c` | `lw a0,0x2b7c(t1)` | seed callback writes the XOR result |
| `0x88601820` | `0x8ca22b7c` | `lw v0,0x2b7c(a1)` | explicit clear helper zeros the destination buffer |

In the normal decrypt callback, the load at `0x88600d98` makes `s1` the source for the 16-byte seed copied into nine 16-byte blocks before command 7 expansion. uOFW's reboot source has the same structure: `hwAddr = 0xBFC00220`, `hwAddr2 = 0xBFC00280`, `hwAddr3 = 0xBFC00340` in `../refs/uofw/src/reboot/kirk.c:5-7`, then the normal decrypt path copies 16 bytes from `hwAddr` into each seed-expansion block and calls KIRK command 7 with code `67` (`0x43`) in `../refs/uofw/src/reboot/kirk.c:131-148`.

This proves use on the reached SysMem path. It does not prove that `0xbfc00220` is consumed only by type-2/k1 behavior across all firmware modules. The bounded finding is narrower: for the current SysMem wrapper, the predicate accepts the `0x4c9494f0` tag family, the callback must populate `0xbfc00220`, and the later decrypt path uses that value as the command-7 seed material for key code `0x43`.

## Source-level corroboration and gaps

uOFW names this public interface as `memlmd_F26A33C3`. Its header describes a caller-supplied seed buffer usually at `0xBFC00200` in `../refs/uofw/include/memlmd.h:49-59`. The 6.xx kernel memlmd source also describes the same purpose in `../refs/uofw/src/kd/memlmd/memlmd_02.c:756-766`, and names `key_fat_destination` at `0xBFC00220` in `../refs/uofw/src/kd/memlmd/memlmd_02.c:140-145`.

The kernel memlmd source is related but not byte-identical to the raw reboot callback: its 02g implementation writes both slim and fat destinations from a larger seed area (`../refs/uofw/src/kd/memlmd/memlmd_02.c:780-781`). The raw 01g reboot callback above reads only the first 16 bytes at its `a1` argument and writes the 16-byte result to the pointer in `0x88612b7c`. For the emulator boundary, the raw image must take precedence.

uOFW's pre-IPL loader says code starts at `0xBFC00000`, stored in ROM and mapped there on reset (`../refs/uofw/src/preipl/loader.S:3-6`), and also treats `0xBFC00200` as an exception-vector area (`../refs/uofw/src/preipl/loader.S:51-67`). That is enough to classify `0xbfc00200` as a pre-reboot hardware/boot-ROM-window dependency. It is not enough to identify a specific writer. The local uOFW, JPCSP, pspdecrypt, and raw firmware references inspected here do not provide a primary record that says whether the actual 16 bytes come from pre-IPL ROM contents, IPL-prepared overlay RAM, a writable boot-ROM alias, or another hardware side effect before reboot runs.

The raw callback also writes to `0xbfc00220`, so a strictly ROM-only model cannot satisfy the reached firmware path. The evidence supports an explicit pre-kernel handoff memory seed for this window; it does not support silently inventing a reset value for the BFC range.

## pspdecrypt and JPCSP behavior

pspdecrypt's public tag table maps the SysMem tag name `0x4c9494f0` to `keys660_k1` and key code `0x43` (`../refs/pspdecrypt/PrxDecrypter.cpp:376-379`). Its type-2 path expands that static 16-byte key with KIRK command 7, builds the type-2 header, verifies SHA1, decrypts the header fragment, and then issues KIRK command 1 (`../refs/pspdecrypt/PrxDecrypter.cpp:537-558`, `../refs/pspdecrypt/PrxDecrypter.cpp:640-668`, `../refs/pspdecrypt/PrxDecrypter.cpp:875-941`). Its type-5 path is separate and accepts an external `seed` argument (`../refs/pspdecrypt/PrxDecrypter.cpp:944-1007`). The dispatcher tries type 2 before type 5 (`../refs/pspdecrypt/PrxDecrypter.cpp:1077-1115`).

JPCSP's MMIO initialization makes an emulator choice for this missing upstream state. For generation 1, it seeds `0xbfd00200`, which its processor-reset remapping later exposes at `0xbfc00200`, so that the later XOR with reboot's hard-coded words matches `KeyVault.keys660_k1` (`../refs/jpcsp/src/jpcsp/memory/mmio/MMIO.java:191-208`). The same source also has an HLE `memlmd_F26A33C3` stub that returns success without modeling this data path (`../refs/jpcsp/src/jpcsp/HLE/modules/memlmd.java:109-113`). These are useful compatibility clues, but neither is primary hardware evidence for the origin of `0xbfc00200`.

For the current raw 01g XOR table and pspdecrypt's public `keys660_k1`, the algebraic preimage is:

| Item | Value |
| --- | --- |
| desired post-callback value at `0xbfc00220` | public `keys660_k1` for tag `0x4c9494f0` |
| desired post-callback SHA-256 | `44371603be4260a698d64cbc3e4e4cefd4d56b935fd1b54b4b06b01fc694b413` |
| synthetic input SHA-256 | `704ee1186444431c6e14c2db9f3ca06ff7789777bcb4b4c703a75ff413825ff5` |

This is just `keys660_k1 XOR reboot_01g[0x886120a0..0x886120af]`, byte for byte.

## Recommendation

A synthetic handoff precondition is defensible only if it is recorded as an explicit model input for the reached SysMem/k1 route:

```text
seed_source_addr = 0xbfc00200
seed_source_bytes = keys660_k1 XOR reboot_01g_xor_table_886120a0
expected_callback_output_addr = 0xbfc00220
expected_callback_output_hash = SHA256(keys660_k1)
source_evidence = algebraic compatibility with raw reboot callback + pspdecrypt tag table + JPCSP emulator initialization, not observed hardware reset state
```

This does not mask wrong state if the report keeps the distinction visible: the raw firmware consumes a nonzero 16-byte source at `0xbfc00200`; local sources do not identify the actual upstream writer; pspdecrypt and JPCSP show the value needed for public SysMem PRX decryption compatibility. It would mask wrong state if presented as an IPL/pre-IPL dump, as a reset default, or as evidence that all BFC/BFD boot-ROM-window contents are known.

The implementation boundary should therefore reject absent seed identity instead of installing a silent default. If the producer uses this algebraic handoff, the boot report should include the raw reboot hash, XOR-table hash, desired post-callback hash, synthetic input hash, and a label such as `synthetic-bfc00200-for-01g-sysmem-k1-from-public-tag-key`. Broader claims still require either hardware capture of the BFC/BFD window before the callback or primary IPL/pre-IPL evidence for the writer.

## Explicit data-window implementation and reproduction

`MachineMemory` now accepts an explicitly initialized post-IPL data window at physical `0x1fc00000`. Main/kernel K1 scalar reads and writes and physical device access share its private backing. Fetches, cached aliases, vector accesses, and LL/SC remain outside this qualified data-window model. The initial identity and current bytes participate in execution checkpoints. No window exists by default.

From the repository root, derive the bounded algebraic input using the native Python executable recorded by the build:

```powershell
& 'C:/Users/Matthew/AppData/Local/Programs/Python/Python312/python.exe' tools/boot/derive_postipl_seed.py --output-dir build-recovery/postipl-seed-input
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput personalized -ConfigSeed 0x480 -KirkLatencyCycles 7 -BootDataWindow build-recovery/postipl-seed-input/boot-data.bin -BootDataProfile synthetic-bfc00200-for-01g-sysmem-k1-from-public-tag-key -BootDataEvidence 'algebraic compatibility input; unknown upstream writer; other bytes explicitly zero; not hardware reset state' -OutputDirectory build-recovery/boot-postipl
```

The derivation verifies the complete reboot image and public data-table source identities before extracting data. It saves `boot-data.bin` and `seed-evidence.json`; no reference implementation code executes. The 16 source bytes are placed at offset `0x200`, and all other 0x400-window bytes are an explicit zero-valued synthetic input. This profile is scoped to the reached SysMem/k1 route; it does not qualify every module tag or identify the upstream hardware writer.

The native manifest record is:

```text
boot_data_window SIZE SHA256 "path" "profile identity" "evidence"
```

Root separately executed the original callback at `0x8860178c`: 193 firmware instructions returned zero, followed by five diagnostic guest instructions reading back all 16 output bytes. Their SHA-256 was `44371603be4260a698d64cbc3e4e4cefd4d56b935fd1b54b4b06b01fc694b413`. Repeated reports were byte-identical (`8859170001a9a289f0cec0740603ae8dff70ab9645111f02f2cc26e2a29f1857`); evidence is `build-recovery/postipl-seed-root/callback-verification.json`. The firmware image was unchanged; the separate readback harness only verified the result.

The public producer with this explicit input still stops after 4,128 steps at `CACHE 0x14`, PC `0x88600b30`, with no KIRK transaction or framebuffer. The isolated callback experiment does not count as canonical boot progress. KIRK now admits complete physical DMA spans in this explicitly configured window. Independent tests cover in-place SHA-1 output, signature input, CPU K1 visibility, and rejection of crossings/unconfigured windows/CPU aliases before effects. The admission query itself does not alter memory, cache, or dispatch state.
