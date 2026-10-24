# Adopted Registry writes and persistent XMB settings

The actual adopted Registry provider now preserves Slideshow Speed through a
fresh XMB process. Two independent UI edit/reload pairs pass. The same provider
matches two original-firmware 14-call writers and their independent nine-call
file reloads. This closes the reached persistence defect, not the whole Registry
family, XMB inventory, performance or strict firmware-boot gates.

The [structured receipt](reference-results/REGISTRY-ADOPTED-WRITE-20261024.json)
pins the implementation, builds, comparisons, images and controls. The original
[write/reload counterpart](REGISTRY_WRITE_REFERENCE_RESULTS.md) retains its
instruction witnesses and disclosed bootstrap dependencies.

## Compared behavior

The authored SDK caller invokes the actual adopted imports and its existing
memory/object/UID/scheduler domain. Its small ELF uses the existing interpreter
fallback; this is not additional native CPU coverage. Debugger breakpoints observe
natural completion boundaries without writing guest RAM or registers.

Each writer compares 14 calls: Registry/category open, integer metadata/read,
Set, immediate readback, category/Registry flush, readback, capacity-two and
missing-key errors, category close and Registry close. Each fresh reload compares
nine read/error/lifetime calls using only files copied from its terminal native
writer. Both pairs match returns, semantic arguments, 328-byte caller windows,
saved ABI including GP/K1, one live opaque category-handle mapping and stable
caller identity. Guest time must remain monotone and ordered; exact elapsed
time is not qualified.

The original provider traces identify one successful 512-byte DREG write inside
FlushCategory. The comparator checks that witness before deriving per-call file
expectations. Native files match the original before flush and after every
subsequent call. Final DREG is byte-identical to the original result: five bytes
change, comprising the integer and four checksum bytes. IREG stays unchanged.

## Implementation and ownership

Existing owned integer values load into the adopted provider's existing
`g_overlay`; integer dirty bits live there too. Flush updates existing type-2
records and their folded SHA-1 checksum through the authoritative filesystem.
The parser checks index/table/block bounds, parent chains and checksums. Temporary
file images are implementation data, rather than a second Registry or kernel.
There is no settings sidecar or hard-coded successful saved value.

Missing-key metadata/value reads now return the observed `0x8008271d`, with the
observed output clearing/preservation. Capacity-two integer reads return
`0x80082723` without changing the output. The new delivery-overlay command includes
this correctness fix by default. `--legacy-volatile-registry` is a regression
control; retained older builds remain available. Strict targets are unchanged.
The [provenance notice](../tools/pspref/registry/NOTICE.md) records the GPL adapter,
adopted provider, authored caller and distribution requirements.

## Actual UI and rejection evidence

Both fresh edit routes visibly start at Normal, apply Fast, leave/reopen and
cancel the picker while retaining Fast. Both new processes copy only terminal
private persistent files and visibly display Fast. No RAM, save state, running
kernel or owner profile carries over. Automated runs use normal guest clocks,
software rendering, disabled instruction counters and muted headless execution.
The actual native-resolution PNGs are retained, with reviewed value-region OCR.

The unmodified adopted provider fails for lost persistence and the observed error
differences. A separately built caller with the wrong integer payload rejects
in memory and file observations. This is a caller fault, not a linked faulty-HLE
build. Return/memory/ABI report mutations and twelve adversarial report/reference
controls also reject. The host C++17 codec reproduces the actual original file
effect and rejects missing-key mutation and invalid checksums.

Current-build SDK-caller save/load completes and preserves its finished report.
The genuine XMB passes the core's allowed measure/write/verify serializer check.
VSH save/load itself remains deliberately refused by the existing mount-safety
guard; the first attempted save is retained as that refusal, not a passing load.
Older save-state compatibility is not required. Dirty-write snapshot recovery,
rewind and rollback are not established by these checks.

Unqualified scope includes other types/new keys/categories, malformed pointers,
invalid flush handles, permissions, concurrent callers, callback/wakeup ordering,
exact elapsed time, physical flash power-loss behavior and broader settings.
The original reference uses its disclosed HLE ThreadMan/Sysclib/I/O dependencies;
it is bounded original-PRX execution, not a strict cold boot or hardware capture.
The headless results do not establish desktop cadence, latency or audio quality.
The new desktop build compiles but has not been launched.

## Reproduction

Use fresh output paths and the retained reference pairs from the linked receipt:

```powershell
$py = 'C:/Users/Matthew/AppData/Local/Programs/Python/Python312/python.exe'
$work = 'G:/Temp/Codex/psprecomp/xmb-native-hle-20261024'
$old = 'G:/Temp/Codex/psprecomp/ppsspp-xmb-20261023'
& tools/pspref/registry/build_adopted_write.ps1 -Reference "$work/registry-write-original-08/reference.json" -Output <guest>
& $py -X utf8 -B tools/pspref/registry/run_adopted_write.py --build-receipt "$work/registry-headless-01/receipt.json" --guest-receipt <guest>/receipt.json --reference "$work/registry-write-original-08/reference.json" --reference-run "$work/registry-write-original-08/receipt.json" --websocket-wheel "$old/websocket_client-1.9.0-py3-none-any.whl" --output <write>
# Build the read-only caller against registry-write-reload-04/reference.json,
# then use the same runner with its reference/receipt and --from-comparison <write>/receipt.json.
# Repeat with original-07/reload-03 for the independent pair.
$common = @('--build-receipt', "$work/registry-headless-01/receipt.json", '--foundation-receipt', "$old/interpreter-route-01/receipt.json", '--websocket-wheel', "$old/websocket_client-1.9.0-py3-none-any.whl", '--session-seconds', '180')
& $py -X utf8 -B tools/pspref/xmb_debug_validate.py @common --menu-actions tools/pspref/xmb_menu_photo_edit_actions.json --output <edit>
& $py -X utf8 -B tools/pspref/xmb_debug_validate.py @common --profile-from-session <edit>/receipt.json --menu-actions tools/pspref/xmb_menu_photo_reload_actions.json --output <reload>
```

`build_adopted_write.ps1 -InjectPayloadMismatch` builds the deliberate caller
fault. `run_adopted_write.py --state-roundtrip` exercises current-build SDK
save/load; `xmb_debug_validate.py --verify-state-serializer` checks VSH serializer
consistency without enabling VSH save/load. The codec builder and comparison
control runner retain their exact commands and inputs. Private build/profile/raw
evidence stays outside version control with a scoped retention ledger.
