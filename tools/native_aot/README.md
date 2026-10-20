# Native AOT service-boundary smoke

This folder contains a bounded experiment for executing donor-generated
Allegrex C++ through the shared `runtime::NativeServices` boundary. It is an
experimental first-party generated-ABI compatibility bridge; it is not a
replacement for the donor runtime and it does not claim firmware boot,
device, graphics, or game coverage.

Its memory is a single coherent 32 MiB image with checked KU0/K0/K1 address
aliases. It does not model hardware privilege permissions, caches, MMIO or
multiple execution contexts. User entry enables the shared service privilege
checks; it does not qualify this small memory model as a production machine.

The reproducible input is the self-authored 32-bit little-endian ELF emitted by
`generate_smoke.py`. The smoke driver performs a deliberately small, checked
PT_LOAD initialization into one `NativeAotMemory` image, verifies the loaded
`SysMemUserForUser` marker at its guest address, then executes the actual
donor-generated translation units. The service path covers allocation, heap
head, store/load, free, and free-space queries. It checks the result
`0x12345678`, restored free space, and unchanged callee-saved registers.

The negative run must stop an unknown NID and reject an inaccessible MIPS
segment. Memory failures throw at the generated ABI boundary; they are never
converted to zero or discarded. Only documented service outputs cross the
shadow `AllegrexContext` boundary. The bridge does not reuse the donor
`Runtime` implementation and does not provide a general loader.

The donor checkout is pinned to
`6304660d9986719ed97b3b631d8e159e0716f6f2`, based on
`f6e7d415c7f447b934cc3865a31eb725f353d659`; its MIT `LICENSE` SHA-256 is
`fae5df829cf209894cb5bc7b284f759266cc959a9fc06734b5186c72bbc8d70d`.
`run_smoke.py` rejects a dirty donor checkout and requires a new empty output
directory. It uses CMake's Ninja generator, enables `compile_commands.json`,
and preserves Ninja's dependency manifest beside the machine-readable report.

From PowerShell, use a fresh build directory for each receipt:

```powershell
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' `
  tools/native_aot/run_smoke.py `
  --donor-source F:\Projects\psprecomp\refs\psp-web-recomp-20261020\PSPRecomp `
  --build-dir F:\Projects\psprecomp\wt-native-services-20261020\build-native-aot-<receipt> `
  --output F:\Projects\psprecomp\wt-native-services-20261020\build-native-aot-<receipt>\report.json
```

The report records the donor pins, generated-source hash, actual compiled
translation units, the Ninja dependency-manifest hash, smoke results, and
negative results. It is evidence for this narrow service-boundary slice only;
it is not a product performance or firmware-completeness claim.
