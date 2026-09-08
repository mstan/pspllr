# KIRK boot dependency

> Historical research/contract record: frontier and next-step statements below describe the investigation at that time. [PLAN.md](../PLAN.md) is the sole current execution plan; [BOOT_RECOVERY.md](BOOT_RECOVERY.md) records the latest canonical checkpoint. Preserve the technical evidence without treating it as a live work queue.

The wrapped-input producer reaches the real reboot helper at `0x88600b10`.
With explicit Main Config `0x480`, execution stops at the first `CACHE 0x14`
at `0x88600b30`, after 4,128 scheduler steps. Raw firmware shows two index
operations per 64-byte step, over half the Config-derived D-cache capacity.
After that loop it writes KIRK command, source, destination, and start registers
at `0xbde00010`, `0xbde0002c`, `0xbde00030`, and `0xbde0000c`, then polls
`0xbde0001c`. The opt-in personalized recipe connects the scheduled
[command-8 device](KIRK_DEVICE.md); firmware has not reached its MMIO yet.

The reached command is **8**, with source and destination `0x88612e80`.
The callback at `0x88601620` copies and XORs the module header before that
request, then rearranges the decrypted result. This matches the unpersonalization
operation documented by the surrounding workspace's
`refs/uofw/src/reboot/kirk.c` and `refs/pspdecrypt/pspdecrypt_lib.cpp`.
The producer always calls this callback for the selected module header form.
Consequently, a `~PSP` magic check alone does not prove that an update-package
module is ready for the flash-module consumer.

The [contemporary KIRK research](https://uofw.github.io/upspd/docs/SilverSpring_Blog/my.malloc.us/silverspring/2008/08/index.html)
identifies commands 5/8 as using a device-specific derived key. The uOFW KIRK
ROM decompilation, `refs/uofw/src/kirk/kirk-rom.c`, corroborates command 8's
header requirements and key-seed 1 selection, followed by CBC decryption.
Its `aes_set_perconsole_key` derives the key from internal key-mesh state.
The [personalization analysis](KIRK_PERSONALIZATION_RESEARCH.md) identifies the
matching precursor: forward-personalize original update wrappers in memory
using an explicit synthetic mesh identity, then let firmware command 8 restore
their original headers. A nonzero-byte signcheck heuristic does not qualify
update wrappers as already personalized. The native boot manifest now supports
that precursor and the scheduled KIRK command-8 device.
No console-unique key, dummy successful decrypt, or post-kernel snapshot has
been introduced.

The local pspdecrypt libkirk dispatcher does not implement commands 5/8.
The JPCSP reference substitutes an all-zero AES key for command 8; that is an
emulator implementation choice and supplies no hardware qualification. Neither
reference may silently define the shipping machine's personalization state.

## Primitive implementation

`runtime/src/crypto/aes128.cpp` implements portable AES-128 and CBC without
padding from [FIPS 197](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.197-upd1.pdf)
and [SP 800-38A](https://nvlpubs.nist.gov/nistpubs/Legacy/SP/nistspecialpublication800-38a.pdf).
It has no implicit key, IV, randomness, firmware data, or PSP service result.
The known-answer tests independently check encryption and decryption, four-block
CBC chaining, and rejection of partial blocks. This validates a primitive,
not KIRK device behavior or successful firmware decryption. The separate
`kirk_personalization` helper implements only the reached command 8 header
`[5, 0, 0, 0x100, 0xd0]`, with explicit mesh inputs, zero-IV CBC, and output
starting at offset zero. Root independently regenerated its complete known-answer
vector with OpenSSL. Unsupported input forms publish no output and are model
scope rejections, not invented hardware error results.

The SHA-1 primitive implements the algorithm from
[FIPS 180-4](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.180-4.pdf).
Its pure command-11 helper reads the guest little-endian size at source +0,
hashes the following bytes, and produces 20 output bytes. Zero size returns
the actual KIRK result 16 with no output write, following uOFW's
`kirk_cmd11_hash`; invalid host spans are separate model rejections. Root
independently matched 141 inputs against Python hashlib, including incremental
updates, repeated finalization, padding boundaries and in-place command-11
output. Registered known-answer tests also pass. The scheduled command-11
device is explicitly enabled by `kirk_sha1_runtime`; the public personalized
launcher supplies the same declared functional latency for commands 8 and 11.
The native guest CLI test chains both commands and checks success and zero-size
error behavior. Real firmware execution remains at the cache boundary.

## Next integration

The native precursor matches independent OpenSSL results for all 61 selected
wrappers. Continue the [statically traced PRX command sequence](KIRK_PRX_DECRYPT_RESEARCH.md)
over physical memory with
bounded input/header validation, private staging before destination writes,
guest-time completion, and explicit status/acknowledgment state. Dirty CPU
cache bytes must remain invisible to KIRK until real cache maintenance writes
them back. Kernel PRX loading and error handling remain firmware operations.
