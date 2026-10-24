# Configured hardware-model getter

This is a bounded original-firmware versus actual adopted-provider contract.
It is not a full hardware-model, boot, memory-partition or peripheral test.
The original getter is resolved from the live original SysMem export table at
the qualified bootstrap's natural VSH initializer boundary. Its interpreted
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

`--model 1` requests the reference's Slim hardware setting; it does not make
the existing PSP-1000 IPL/firmware inputs compatible with Slim. The initial
Slim experiment did not reach SysMem and is retained as an unsuccessful
experiment. Do not promote it as a matching reference or a product default.
The product targets 1000/2000/3000/Go/Street; only the reached scope supported
by runnable comparisons may be claimed. PLAN.md owns ordering and the planned
coherent 64 MB Slim default. Existing owner profiles remain unchanged.
Bounded original initialization with legal model inputs can qualify the
reached boundary; full Slim cold boot is not a new prerequisite.
