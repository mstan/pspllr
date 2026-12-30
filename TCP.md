# TCP debug protocol

The TCP server is PSPrecomp's canonical runtime inspection surface. Runtime
implementation arrives with the observability milestone; this document fixes
the protocol and required command families before handlers are added.

## Endpoints and transport

| Process | Default endpoint | Purpose |
|---|---:|---|
| native `psp-runtime` | `127.0.0.1:4390` | Recompiled/interpreted PSP machine |
| oracle frontend `pspref` | `127.0.0.1:4391` | Independent emulator process |

`debug.ini` may override ports. Servers use a dedicated I/O thread and a
bounded serve budget so a slow observer cannot stall guest time.

Transport is newline-delimited UTF-8 JSON. Each request is one object and each
request receives exactly one response object. Large results use bounded ranges
or file-dump commands rather than streaming multiple response lines.

```json
{"id":7,"cmd":"read_memory","address":134217728,"length":64,"view":"main_cached"}
{"id":7,"ok":true,"data":{"hex":"...","visibility_epoch":19}}
{"id":8,"ok":false,"error":{"code":"invalid_range","message":"length exceeds command limit"}}
```

`id` is required and echoed unchanged. Unknown commands and invalid parameters
return structured errors. Numeric responses use JSON integers when exact and
fixed-width hexadecimal strings where bit shape is the subject of inspection.

## Review sessions

A developer build of the player host (`PSPLLR`) carries this server together with the QA panel's
protocol (recomp-qa-panel, PROTOCOL.md v1) on one socket. A player package contains neither.

The server listens only when `RECOMP_REVIEW_ENDPOINT_FILE` is set. The system then chooses the port,
and that file announces it: `{"protocol":1,"pid":N,"port":N,"session":"...","engine":"pspllr"}`.
Without a review session this host listens nowhere; port 4390 stays the default of `psp-runtime`.
Sockets are non-blocking and served between two slices of guest time, a few KiB per turn, on the
emulation thread: a slow client cannot stall the guest, and a command never sees a half-done frame.

The panel's commands (`hello status prepare pause resume capture quit`) take their parameters in
`args` and answer as PROTOCOL.md says: fields beside `ok`, `error` as text. All others have the form
of this document. `quit` belongs to both. An unknown command with `args` is answered the panel's way.

`prepare` accepts these `args.args`, and refuses any other key:

| `args.args` | Meaning |
|---|---|
| `{}` | fresh start; only before the title's first instruction, afterwards the panel has to relaunch |
| `{"state": "<absolute path>"}` | load a state written by `save_state` |
| `{"state": "...", "scene": "<name>"}` | the same, and the state must hold that scene |

Before the title is touched, the state's identity file must name this build, this input, this
selection (mod plans, widescreen, title switches) and the state's SHA-256. A loaded scene runs without
input until the display shows a picture that was drawn entirely after the load, then stops: `ready`,
`restored`. Until then the scene is `pending`, because the first pictures after a load can be old
contents of video memory. A load that fails is `failed` and stays paused. So is a scene that shows no
such picture within 60 vertical blanks; `state_status` then says "no fresh picture within 60 vblanks",
and `resume` still works.

| Command | Parameters | Result |
|---|---|---|
| `ping` | | server and version |
| `capabilities` | | protocols and commands of this build |
| `runtime_identity` | | build, profile, upstream, target, input, selection, cpu_policy |
| `screenshot` | `path` (absolute, `.png`) | the presented window: path, width, height, format, frame, cycle |
| `save_state` | `path` (absolute, not there yet), `scene`; optional `at_frame` | queued; same data as `state_status` |
| `state_status` | | the last state operation: operation, state (`scheduled pending done failed`), path, scene, frame, cycle, sha256, message |
| `frame_ring` | none, or `sequence_start` with optional `sequence_end`, `limit` (1 to 1024) | one row per slice of guest time: sequence, cycle, vertical blank, pictures shown, digest of the CPU registers |

`save_state` writes the state and `<path>.json`, `pspllr.prepared-state.v1`: build, input, selection,
scene, frame, cycle, bytes, sha256. `at_frame` is the vertical blank to wait for. States belong to one
build; after a rebuild they are made again. `frame` counts from the start of the process and is not in a
state, so compare two runs by cycle. The ring records from the first instruction, keeps 16,384
rows and reports `first`, `next`, `dropped`, `before_retention` and `truncated`.

`PSPLLR --review-controllers` prints the panel's list, `[{"id","name"}]`. Ids are `keyboard`,
`sdl:<GUID>|<device path>` and, without the bundled SDL2, `xinput:<0-3>`. `RECOMP_REVIEW_CONTROLLER`
names one for this process; unset keeps the player's choice, an unusable id ends the session with
exit code 2. Listing works on Windows only so far.

## Observation rules

- Rings record from boot; query commands never begin capture.
- Commands identify CPU, address view, sequence/cycle window, and truncation.
- Ring responses include monotonic sequence numbers, retained range, dropped
  count, and whether the requested window predates retention.
- Pause and step may exist for local convenience but are not valid for
  synchronizing CPUs or oracle comparisons.
- `screenshot` is required before asserting visible state.
- Mutation commands are explicitly named, report old/new values, and are never
  used to manufacture milestone state.

## Required command families

The following names are the stable contract. A command becomes available only
when its owning subsystem is implemented and tested; `capabilities` is the
authoritative runtime inventory.

### Identity and health

| Command | Result |
|---|---|
| `ping` | server version and liveness |
| `capabilities` | implemented commands and protocol versions |
| `machine_profile` | locked profile fields and digest |
| `runtime_identity` | build, emitter, ABI, and generated-code hashes |
| `scheduler_state` | global cycle, active CPU, next event deadline |
| `last_run_status` | tripwire, fatal, watchdog, and report status |

### CPU and memory

| Command | Required parameters | Result |
|---|---|---|
| `cpu_state` | `cpu` | complete main or ME architectural state |
| `read_memory` | `address`, `length`, `view`; `cpu` for instruction view | bytes plus visibility metadata |
| `write_memory` | `address`, `hex`, `view` | explicit diagnostic mutation record |
| `cache_state` | `cpu`, optional line/range | tags, bytes, valid/dirty and epochs |
| `last_writer` | `address`, `view` | writer PC/agent/cycle and visibility path |
| `memory_dirty_ranges` | sequence/cycle window | incremental comparison ranges |

Valid memory views include `physical`, `main_cached`, `main_uncached`,
`me_cached`, `me_uncached`, and `instruction_visible`. An
`instruction_visible` request must include `cpu` as `main` or `me`; the server
never infers which private I-cache is meant. `cpu` is rejected where it
contradicts an explicitly main- or ME-qualified view. Unsupported mappings fail
instead of silently changing views.

### Always-on rings

Each ring supports a status form and a bounded dump form with `sequence_start`,
`sequence_end`, and `limit`.

- `frame_ring`
- `syscall_ring`
- `module_event_ring`
- `mmio_ring`
- `irq_ring`
- `me_handoff_ring`
- `cache_visibility_ring`
- `dispatch_miss_ring`
- `writer_ring`
- `scheduler_event_ring`

Module records distinguish load, relocation, binding, start, stop, unload,
content identity, segment-base vector, and binding/text epochs. Cache records
distinguish D writeback, D invalidate, D writeback-invalidate, I invalidate,
eviction, agent, CPU, range, and resulting epochs.

### Execution and output

| Command | Result |
|---|---|
| `dispatch_miss_info` | unresolved PCs and classifier provenance |
| `tripwire_status` | all claims, failures, and first-failure sequence |
| `screenshot` | file path, dimensions, format, frame and cycle |
| `framebuffer_hash` | defined buffer identity and strong digest |
| `audio_hash` | defined sample window and strong digest |
| `postmortem_write` | atomically persist `last_run_report.json` |
| `quit` | orderly shutdown after report persistence |

### Reverse-debug tier

Commands beginning `rdb_` exist only in a build generated with
`PSPRECOMP_REVERSE_DEBUG` enabled. `rdb_status` reports compiled and active
tiers. These hooks are regen-gated and have zero execution cost when disabled.
They supplement always-on rings; they do not replace them.

## Adding a command

Define request/response schemas and limits here, implement the native handler,
mirror the comparable fields in `pspref` when that oracle owns them, and add
transport plus malformed-input tests. Validate the first response manually
against direct state. Never add a console or file-log side channel because the
protocol lacks a field.
