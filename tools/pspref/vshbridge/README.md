# Native `sceVshBridge` registration fixture

The shared runner also supports `--family power-wakeup`: the reached C949966C
wrapper and original Power BA566CD0 store match through the same Kernel domain.
See [the bounded Power scope and reproduction commands](../../../docs/POWER_WAKEUP_RESULTS.md).
Its original counterpart executes the firmware instructions with the existing
scheduled thread, with a declared GetUserLevel dependency. Original permissions,
other Power providers and XMB remain unqualified. The default registration
family and its generated Java fixture remain unchanged.

`run_native.py` compares the three pinned original `sceVshBridge` registration
branches with a build-selected adapter installed into the existing native VSH
profile. The fixture enters through the native Kernel scheduler, creates and
starts a real child thread through `Runtime.invoke_import`, then invokes
`DB7C3D5A` through that same dispatcher. It checks the original return values,
the captured four-word registration table, caller arguments and preserved CPU
context. Expected table contents come directly from original entry/return
witnesses, without a second Python implementation of the table algorithm.

The qualified profile is limited to the observed level-8 caller. This does not
establish original ThreadMan permission inheritance: the paired original trace
fixture supplies level 8 explicitly, while the native Kernel naturally reports
level 8 for this created-thread attribute profile. Callback invocation,
notification, callback-type queries, other bridge exports, game execution and
graphics are outside this fixture.

From the repository root, use the exact frozen 20-object Kernel family and a
fresh output directory on `G:`:

```powershell
$out = 'G:\Temp\Codex\psprecomp\vshbridge-native-registration-<run>'
$env:TEMP = Join-Path $out 'tmp'
$env:TMP = $env:TEMP
$env:APPDATA = Join-Path $out 'appdata'
$env:LOCALAPPDATA = Join-Path $out 'localappdata'
$env:HOME = Join-Path $out 'home'
$env:USERPROFILE = $env:HOME
$env:XDG_CACHE_HOME = Join-Path $out 'xdg-cache'
$env:XDG_CONFIG_HOME = Join-Path $out 'xdg-config'
$env:XDG_DATA_HOME = Join-Path $out 'xdg-data'
$env:XDG_STATE_HOME = Join-Path $out 'xdg-state'
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' -X utf8 `
  tools\pspref\vshbridge\run_native.py `
  --family-build 'G:\Temp\Codex\psprecomp\rtc-native-family-20261023\family-root-01\receipt.json' `
  --reference '<fresh-original-reference>\reference.json' `
  --reference-receipt '<fresh-original-reference>\receipt.json' `
  --output $out
```

The runner builds a positive executable plus wrong-return and omitted-store
variants. It accepts the positive only when it matches the original trace and
requires each injected defect to be rejected. The build-selected adapter is
off by default in `build_and_run.py`; the separate native fixture explicitly
enables it. All generated evidence belongs in the fresh output directory.

The fixture supplies a nonzero module GP through `Kernel.boot`; the child
inherits it through normal CreateThread/StartThread handling. Absolute private
GP/stack/UID values need not equal the reference. Each implementation must
preserve its caller state and resume its own parent. This does not qualify
general ThreadMan creation semantics or callback delivery.

To run the bounded genuine VSH consumer, use the same family with the owned
capsule and flash1 inputs:

```powershell
python -B tools/native_vsh/build_and_run.py --family-build '<family>\receipt.json' `
  --capsule '<owned-capsule>' --flash1-root '<owned-flash1>' --budget 50000 `
  --bridge-registration-profile --output '<fresh-G-output>'
```

Omit `--bridge-registration-profile` for the control. Exit2 is an explicit stop,
not an XMB boot. The authored files are MIT; the linked donor Kernel remains
subject to its GPL notices and distribution obligations. No binary or owned
firmware is included here. See [results](../../../docs/VSH_BRIDGE_REGISTRATION_RESULTS.md)
for the qualified scope and current consumer frontier.
