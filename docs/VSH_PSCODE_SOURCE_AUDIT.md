# Reached VSH PSCode dependency

The next native XMB stop, `sceVshBridge::61001D64`, needs an eight-byte identity
code derived from IDStorage certificate data. It remains unsupported. The
catalogued reference inputs do not include device leaf contents, and the pinned
reference substitutes both the output and important verification behavior.
Copying its constant would not establish an interchangeable LLE/HLE contract.

Root independently checked the owned PRX export/import tables, load segments and
39 instruction sites. Bridge export `0xF0` calls Chkreg `59F8491D` after its
level/pointer checks. Chkreg export `0x438` waits on its module semaphore, lazily
loads `0xB8` certificate bytes at leaf offset `0x38`, and verifies them through
`semaphore::4C537C72`, command `0x12`. It tries leaf `0x120` only if the first
lookup of `0x100` fails. On success it rearranges certificate bytes into the
caller's eight-byte output and signals the semaphore. The certificate buffer
and semaphore word are in BSS; module initialization/lifetime matters.

The pinned HLE bridge is an unimplemented success stub. Its Chkreg returns a
constant Europe code; IDStorage synthesizes leaf `0x100`. Its semaphore wrapper
does call crypto, but discards that result and returns success. Those paths do
not qualify the original provider's output, verification errors or lifecycle.
The [structured audit](reference-results/VSH-PSCODE-SOURCE-AUDIT-20261023.json)
pins the inputs, source files, independent checks and existing caller report.
This is source inspection, not instruction execution or a newly matched API.

The last selected genuine VSH run remains at 8,871 fetches, PC `0x08843a18`,
with zero frames. A positive comparison needs qualifying certificate/provider
inputs and the original semaphore/verification boundary. Reuse the existing
scheduled instruction reference when those inputs are available. This audit
searched only the existing input manifest; it does not assert that usable
records are absent elsewhere. Work continues without PSP hardware, and full
game playtests remain suspended.
