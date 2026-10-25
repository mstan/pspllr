# Configured hardware-model getter

This is a bounded original-firmware versus actual adopted-provider contract.
It is not a full hardware-model, boot, memory-partition or peripheral test.
The original getter is resolved from the live original SysMem export table at
the VSH initializer or the first InterruptMan initializer after SysMem is ready. Its interpreted
instructions, RAM words and load value are recorded. Tested syscalls/emulator
opcodes and execution outside the admitted kernel RAM range reject.

The reference retains the existing qualified bootstrap dependencies described
in `docs/JPCSP_ORACLE.md`. It does not substitute the tested getter or write a
desired model value. Entry/return register setup is authored harness work.
The driver bases are read from pinned Git history, preserving parked SysMem WIP.
Private owned firmware/reference inputs and the pinned SDK remain prerequisites.

Use fresh output directories. In PowerShell, from the repository:

```powershell
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -X utf8 -B tools/pspref/model/run_reference.py --model 0 --output G:/Temp/Codex/psprecomp/model-original-new
& .\tools\pspref\model\build_adopted_model.ps1 -Output G:/Temp/Codex/psprecomp/model-sdk-new
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -X utf8 -B tools/pspref/model/run_adopted.py --model 0 --build-receipt <actual-headless-build-receipt> --guest-receipt G:/Temp/Codex/psprecomp/model-sdk-new/receipt.json --reference G:/Temp/Codex/psprecomp/model-original-new/reference.json --reference-run G:/Temp/Codex/psprecomp/model-original-new/receipt.json --websocket-wheel <pinned-websocket-wheel> --output G:/Temp/Codex/psprecomp/model-adopted-new
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -X utf8 -B tools/pspref/model/comparison_test.py -v
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -X utf8 -B tools/pspref/model/bootstrap_test.py -v
```

The kernel SDK caller invokes the real imported 6.60 SysMem NID twice. It checks
saved registers/GP/K1, caller identity, surrounding report guards and monotonic
guest time. The host only observes debugger completion and reads the authored
report; it does not seed guest RAM/registers. Return values match exactly;
volatile register contents, private storage addresses and instruction counts
need not match. Exact elapsed guest time and the original kernel's bootstrap
initialization are not qualified by this read-only getter slice. There is no
allocation, UID lifetime, completion callback or wait/wakeup in this operation.
The comparison tests corrupt reports; they are not linked faulty-HLE builds.

For the bounded Slim counterpart, use:

```powershell
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -X utf8 -B tools/pspref/model/run_reference.py --model 1 --entry-stage loadexec --boundary sysmem-ready --output G:/Temp/Codex/psprecomp/model-slim-original-new
```

Then pass `--model 1` and that reference/receipt to the adopted runner. It checks
the staged input identities, actual CMD8 consumer controls, model 1 / 64 MB boot
arguments, successful loader stages, original getter and saved caller ABI.
The original SysMem initialization writes the cached model; the harness only
supplies declared, source-backed boot parameters through the reference's existing
model-specific loader. `model_value_seeded=false` refers to the cached model,
not absence of authored boot arguments. The default IPL/1000 route is preserved.

The loader stages all model-suffixed owned inputs selected from the existing
manifest. `StageModelInputs.java` uses the actual reference CMD5 operation and
the pinned private CMD8 verifier, with roundtrip and one-byte mutation checks.
No keys are embedded here. This is the existing reference's zero-key compatibility
identity, not PSP hardware personalization. A 32-entry structured bootstrap report
replaces blind idle waits; a loader returning false ends the reference JVM
with code 4 before any tested call, and the runner reports failure.

`--partition-info` also records original kernel partition queries for IDs 0–12
with guarded output buffers and instruction witnesses. These extra observations
are not an adopted-memory comparison. Their initialization phase matters.
The original reference needs the pinned private verifier under
`cmd8-root-verification/JpcspCmd8ConsumerValidate.java`; receipts freeze its source
and the newly compiled observer classes. Raw firmware and verifier key material
remain private. Preserve failed experiments; the earlier 1000 IPL and missing-02g
profile attempts do not qualify Slim. The later complete Slim VSH prefix remains
unqualified even though the bounded SysMem counterpart passes.

The product targets 1000/2000/3000/Go/Street; only the reached scope supported
by runnable comparisons may be claimed. PLAN.md owns ordering and the planned
coherent 64 MB Slim default. Existing owner profiles remain unchanged.
Bounded original initialization with legal model inputs can qualify the
reached boundary; full Slim cold boot is not a new prerequisite.

The optional `--memory-cases` original/adopted mode exercises kernel partition-2
fixed-address edge allocations, owned-page payloads, free/reuse and stale/error
behavior. Build its SDK caller with `build_adopted_model.ps1 -MemoryCases` and
use `--entry-stage loadexec --boundary sysmem-ready --memory-cases` for the
original. `--memory-free-bytes <observed-sdk-free-size>` establishes the same
public free extent through original low-allocation/head/total/max calls, enabling
exact query-return comparison without private state seeds. [Scope and commands](../../../docs/XMB_MEMORY_EDGE_RESULTS.md)
describe the explicit NID/UID/name-pointer mapping and retained earlier delta-only discovery. This mode
does not establish complete memory-model support or change the default.
