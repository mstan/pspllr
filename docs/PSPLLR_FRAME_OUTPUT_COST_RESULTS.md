# PSPLLR guest progress and frame output

PLAN A5 catalog5, `beads-tud.30.16.13`, campaign `beads-2wy8.1`.
**No material redundant presentation job is demonstrated on the existing MMX
D3D11 headless route.** Root proposes a precise unresolved deferral; catalog5
remains Open. No product candidate/default change, success PR or optimization
completion is claimed. Fresh validation and root reproduction of this
disposition are complete.

The adopted headless loop already omits D3D11 presents at frame boundaries and
performs its display output copy at shutdown. It still turns frames over for
texture/framebuffer aging, push buffers and state maintenance. The display path
already suppresses unchanged buffers, with explicit idle timing and periodic or
shader-required flips. Removing those boundaries can affect resource lifetime
and guest timing; repeated pixels alone do not establish legal elimination.

One private49 measurement starts from reviewed frozen native42 and uses only the
existing exact110s New Game route, muted and capacity reserved. Its fixed nine
counters add no framebuffer reads or guest/API/return/order/default changes.

| Operation | Calls | Inclusive host wall |
|---|---:|---:|
| Headless frame turnover |6,635|57.3064ms|
| D3D11 begin frame |6,636|10.2113ms|
| D3D11 end frame |6,636|0.4672ms|
| D3D11 present |0|0ms|
| Prepare display output |1|0.0186ms|
| Copy display output |1|0.0135ms|
| Draw RAM display to output |0|0ms|
| D3D11 begin host frame |6,636|41.4704ms|
| GPU end host frame |6,636|1.5924ms|

These scopes overlap and must not be added together. They include host waiting,
preemption and observer overhead, and measure neither exclusive CPU nor GPU
time. The extra begin/end calls cover initial/final frame handling. Boundary
counts are not fresh images, desktop presents, gameplay FPS or semantic progress.
There is no per-frame D3D11 presentation/copy job here to eliminate. The measured
turnover cost does not justify another local state/cache tuning experiment.

Retained native38 attribution independently contains35 GE `Flush` stacks, one
`BeginFrame`, one `BeginHostFrame`, and no `Present`/`CopyDisplay` stack. Those
activity-triggered samples select live GE submissions, textures and shader work;
they do not establish CPU percentages or redundant whole-frame identities.
The [earlier XMB content observations](XMB_CONTENT_COST_RESULTS.md) describe a
separate consumer and cannot establish MMX content reuse or performance.
Interactive frame/output costs and a useful combined content/generation boundary
remain unresolved. This result does not prove no future opportunity exists.

Private49 builds in72.547s, exits0 and freezes39 sources. Only two of35 baseline
files are instrumented;33 and all68,550 AOT sites remain byte-exact. Three added
donor sources have bounded observers, plus one private header. Entire edits
reverse exactly to retained originals. The actual header passes a two-translation-
unit fixture establishing one shared nine-row report. Eight parser corruption
controls reject. An initial fixture-preparation AST selector error and no-launch
capacity refusals are retained; neither is a product finding.

The unchanged route exits0 with14 captures. Raw guest statuses including ticks
match all four retained42 baselines, excluding only host RPC tickets. Whole
111.030567s stereo PCM is canonical. Only `screen-14.0.png` and32MiB RAM digests
differ, as baseline pairs also do; causes remain undiagnosed and raw RAM bytes
were not retained. No LLE, broad gameplay, audio/A-V or interactive pass follows.

All35 native42 sources and the three added donor files' original bytes are
restored. Only the hash-checked private header is removed. **Shared compiled
outputs remain diagnostic49; select the explicit frozen native42 receipt for
product work.** No desktop49 exists, window13 remains unopened, and all nine
parked WIP files, saves/settings, owner/XMB/GoW sessions and evidence are preserved.
The ledger remains1 historical bounded completion/20 Partial/12 Open/4 Parked.
Final LLE comparison remains required and deferred; broader product gates remain
open. Root audit passes228 checks/181 pins. Fresh review adds89 independent
source/raw-output/session/preservation controls; root reproduces all317 checks
and six output artifacts byte for byte. No additional game/build/compiler run
was needed. The same reviewer verifies the proof and issues final disposition
`7d004ad2ce5d7063098b49826ca1d10a3566b4c8fe942fd0f07b352b701652d0`.
It passes the unresolved deferral and directs ONE next PLAN item: catalog6,
Native run-loop whole-job cost, reusing `beads-tud.30.16.2`. The rejected28
inlining experiment stays retired. Final artifact checks add no behavioral
control; a retained pre-execution shell quoting diagnostic was not a product
finding and was not replayed unsafely.

[Machine-readable evidence](reference-results/PSPLLR-FRAME-OUTPUT-COST-20261029.json).
