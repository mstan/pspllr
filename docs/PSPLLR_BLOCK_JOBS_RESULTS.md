# PSPLLR block jobs: contract and results

`block_jobs` in a title's coverage guide runs each straight stretch of
compiled code as one job of up to 32 instructions plus at most one branch and its
delay slot. It replaces `scalar_jobs`, and the two cannot be selected together.
JIT and IR stay off, there is still one CPU, memory and kernel, and output with
the option off is byte for byte what the generator wrote before.

The option is opt-in per title. `discover_coverage.py` writes it only with `--block-jobs`:
the evidence below is one title on one processor, so a new title does not get it by
default before a second one has been checked.

## What the single-step path checks, and what a job does instead

| Check before or after each instruction | In a job |
|---|---|
| PC is the expected one | Entry label; a job has no other way in |
| Live word equals the compiled word | All words of the job compared once at entry, from guest memory, every time the job runs; nothing remembers an earlier match |
| Another write to code during the job | Only a store of the job itself can do that. Every store is tested against the words still to run |
| Data address and alignment | Still per access |
| Enabled FPU trap (`div.s`) | Still per instruction |
| Downcount charge | Once at the job's end; single steps also only read it at block ends |
| Block follower (`StepIRBlock`) | Job ends at the follower's own block ends. Checked for every job at start-up against the follower's table; one disagreement turns all jobs off and logs an error |
| Breakpoints, profiler, witness, observation | Tested at entry; any of them selects single steps |
| Core state | Tested at entry and before going on to the next block |

The single-step code stays in place for every instruction. A job hands over to it
at the exact instruction boundary, with the registers, PC, downcount, delay-slot
and block state of that boundary, when a word differs, a store reached one of its
later words, an address is not plain main memory, a trap would fire, or it is
entered inside a delay slot or a continued block. So a changed word, whoever wrote
it, is refused at the same instruction as before and goes to the patched-code tier
or the counted interpreter as before. While a mod plan has changed code, a job
returns to the run loop after every block.

An instruction edited by a title's generator hook is never covered: `insert` drops
every job that contains one. System calls, `cache`, `sync` and all instructions the
compiler does not translate are never part of a job.

The comparison has an SSE2 form and a portable form under one interface; big-endian
hosts compare word by word through the memory accessor.

## Tests

`tools/pspref/pspllr_block_jobs_test.py` builds the same guest code with and without
jobs and runs both from random states: registers, FPU, VFPU, memory, PC, downcount,
block state and every counter must agree. It includes a self-changing-code case over
each position of a job. Controls with a broken store check, code guard or cycle
charge must fail. These run on this x64 host only.


## Results, December 29, 2026

.hack//Link (ULJS00266), Ryzen 7 9800X3D, same input script, two interleaved runs
of each build inside one timing lease on a PC that also ran other jobs (machine CPU
42-65%). Busy milliseconds per presented frame; for each frame the faster of the two
runs, which removes most interruptions by other programs. The presented guest frames
are identical in all runs.

| Window | Single steps + scalar jobs | Block jobs | Frames over 16.7 ms |
|---|---:|---:|---:|
| Opening movie | 5.33 | 1.64 | 5 -> 0 of 481 |
| Field | 7.34 | 3.15 | 49 -> 1 of 1194 |
| Cutscene and walk | 8.94 | 3.31 | 407 -> 2 of 1786 |
| Combat, mean | 12.54 | 3.69 | 272 -> 0 of 715 |
| Combat, 99th percentile | 34.59 | 11.04 | |

The "after" build also moves the synthesizer from a host thread into guest time.
That change alone made no measurable gain, so the gain above is not from it.

Unchanged between the builds on the movie and combat scripts: 38 screenshots, thread
states at every checkpoint, the PCM of the sound, interpreted instructions, zero code
misses and zero unsupported data. The block-job build counts 2.05% more compiled
instructions because scalar jobs did not count theirs before.

Cost: the executable grows from 437 to 544 MB, because the single-step code stays
beside the jobs.

Remaining combat time by samples: compiled game code 56%, other runtime 18%, dispatch
and guards 14% (`JobData` 6%, `Run` 5%), graphics 10%, interpreter and VFPU helpers 3%.

A second comparison on December 30, against the main branch of that day: a fight in .hack//Link, three
runs of each build on the same input. This set is block jobs, the synthesizer in guest time, the NaN rule
and the count of scalar jobs; it was measured before it was moved onto later changes of main.

| | Main | This set |
|---|---:|---:|
| Processor time, seconds, median of three | 54.6 | 34.9 (-36%) |
| Program size, MB | 397.7 | 517.7 |
| Pictures | | 26 of 26 equal |
| Interpreted instructions | 545,584 | 545,584 |

The sound differs from main in 7,680 of 6,632,704 samples. Main with only the synthesizer change gives
exactly the sound of the whole set, and main does not repeat its own sound from run to run.

Not measured: any other title, any other processor, and a build without SSE2.
