# KIRK boot dependency

The wrapped-input producer reaches the real reboot helper at `0x88600b10`.
With explicit Main Config `0x480`, execution stops at the first `CACHE 0x14`
at `0x88600b30`, after 4,128 scheduler steps. Raw firmware shows two index
operations per 64-byte step, over half the Config-derived D-cache capacity.
After that loop it writes KIRK command, source, destination, and start registers
at `0xbde00010`, `0xbde0002c`, `0xbde00030`, and `0xbde0000c`, then polls
`0xbde0001c`. No KIRK device is connected yet.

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
That initial state and a matching input-personalization transform remain open.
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
not KIRK device behavior or successful firmware decryption.

## Next integration

Resolve the input-personalization contract within the explicit pre-kernel
handoff. Then implement the reached KIRK commands over physical memory with
bounded input/header validation, private staging before destination writes,
guest-time completion, and explicit status/acknowledgment state. Dirty CPU
cache bytes must remain invisible to KIRK until real cache maintenance writes
them back. Kernel PRX loading and error handling remain firmware operations.
