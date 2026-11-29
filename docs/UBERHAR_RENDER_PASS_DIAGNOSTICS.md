# Render-pass diagnostics

<!-- CodexAstraUlt-2: Keep the measurement contract and owner capture procedure beside the parser; remove or revise this document when the diagnostic schema is retired. -->

The 0.1.59 diagnostic build measures Vulkan work queued by Uberhar. It does not
change pass merging, shader selection, draw order, synchronization or driver
settings. A lower pass count is not itself a measured speed improvement.

## Capture a useful comparison

<!-- CodexAstraUlt-2: Collect comparable evidence without clearing caches, restoring preferences or requiring the more expensive census/timestamp observers. -->

1. Record the game, build, driver, resolution, rendering mode and repeatable scene.
   Keep the same settings and scene for comparisons. Record whether the application
   shader cache was already warm; do not infer the driver's cache state from that.
2. Run the scene in Native or Combo and export the ordinary emulator log after the
   run. Pass accounting is automatic in these modes. Detailed GPU pass timing and
   Frame workload census are not required for these counters.
3. For a deliberate pass-reuse comparison, change only Reuse contained render
   passes, restart the game so the launch-owned choice takes effect, and repeat the
   same scene. Preserve the actual final settings; this procedure does not request
   cache deletion, settings restoration, driver installation or save changes.
4. Retain the whole exported log, including launch context and final records. Also
   retain the existing compact frame-telemetry files when comparing frame times.
   Note visible corruption and scene boundaries; the parser cannot infer those
   from pass counts.

## What the counters mean

<!-- CodexAstraUlt-2: Separate command accounting, frame identities and timing evidence so the report cannot mislabel GPU execution or physical display frames. -->

Pass starts count commands queued for recording. They do not prove that the GPU
completed those commands. Game framebuffer, managed utility, direct texture-clear
and presentation-composition passes are separate categories. Full-image clear
commands, transfers and compute dispatches are not graphics render passes.

The callback denominator counts the renderer's existing frame callbacks. Guest
top-screen buffer swaps are a different denominator; neither is a count of unique
physical display presents. A game can perform different amounts of work between
those boundaries. Keep Native and Combo results separate, and examine compute
work as well as graphics passes when evaluating Combo.

The first callback closes startup work and is not a complete callback-to-callback
interval. Later callbacks contribute one histogram observation each, including
callbacks with zero pass starts. A pass can remain active across callbacks; the
measurement counts its start once and never forces it to end at a reporting
boundary. Final incomplete work does not create an additional frame.

Pass end reasons identify necessary and potentially avoidable boundaries. They
are diagnostic evidence, not permission to remove feedback dependencies, resource
barriers, submission opportunities, clears or presentation work. Enlarging a pass
area can reduce splits while increasing attachment load/store work.

`changes` counts classified pass-change requests, using the first matching cause.
Classification can precede a failed enqueue; it is not a count of guaranteed
successful pass endings. `starts` and `ends` are the successful-enqueue counters.
`draws` identifies the originating caller; legal reuse can put utility and game
draws in a pass started by either category. Dividing category draws by category
starts does not produce an exact closed-pass draw distribution.

`transitions` changes domain at graphics-pass starts and compute dispatches. It
includes empty/clear graphics passes and ignores transfer commands and pass ends.
These are observed graphics/compute alternations, not barrier counts, queue
switches or measured synchronization costs. `pixels` sums started render areas;
it does not count shaded fragments or bytes transferred.

The existing sparse GPU timestamp observer is independent evidence. Its samples
cover selected passes plus dependencies, not complete-frame GPU time, pure shader
time or measured memory bandwidth. Do not divide timestamp sample counts by frame
counts to obtain render passes per frame.

## Evidence limits

<!-- CodexAstraUlt-2: Treat lost optional records, partial windows and distinct launches explicitly instead of manufacturing distributions or merging unrelated runs. -->

Logs can be filtered, capped, truncated or lose optional records. Matching
cumulative endpoints recover counts, averages and the cumulative histogram
difference across missing report windows. They cannot recover the omitted
windows' exact minima/maxima or individual callback records. The histogram has
ranges, not exact values; the parser does not manufacture percentiles from it.

`final=1` is a counter snapshot early in rasterizer teardown, before all later
shutdown work necessarily completes. It is not proof that the app exited
successfully, all GPU work finished or subsequent shutdown waits completed. Its
absence does not prove a crash. Startup and incomplete shutdown work remain
labelled separately from full callback windows. Unknown title identities remain
unknown.

Compare frame times and correctness alongside counts. These counters do not
measure attachment traffic, energy, thermal throttling or exclusive CPU/GPU cost,
and they cannot by themselves establish the cause of a slowdown.

## Analyze an exported log

<!-- CodexAstraUlt-2: Select explicit report endpoints for scenes and keep unrelated process-local identities apart. -->

From the repository root:

```sh
python3 tools/uberhar/analyze_render_passes.py exported-log.txt
python3 tools/uberhar/analyze_render_passes.py exported-log.txt --stream 1 --from-sequence 2 --to-sequence 6 --json
```

Use the first report to inspect the available stream and sequence IDs. Both
selected sequence endpoints must exist. The `--from-sequence` record is the
baseline: its preceding window is excluded. The example analyzes the work queued
between reports 2 and 6, rather than assuming those reports identify a particular
scene. `--session` and `--title-id` provide additional filters. Without sequence
selectors, each segment spans its first and last available reports.

The parser keeps each input file, stream, session, title and reset/discontinuity
segment separate. Stream/session IDs are process-local; matching numbers in
different exported files do not establish continuity. There is no automatic
cross-file merge. Missing initial evidence is not silently reconstructed from
zero, and one endpoint cannot establish an interval average. Malformed schemas,
inconsistent histogram totals and conflicting duplicate sequences fail closed.
Nonzero accounting anomalies remain visible in both text and JSON, with baseline
anomalies distinguished from new interval anomalies. Their ratios remain available
for investigation but must not be treated as qualified coverage measurements.

The log does not encode a complete driver/settings fingerprint or automatically
identify named scenes. Preserve launch/context records, restart between settings
comparisons and select matching scene endpoints. Live resolution changes within a
stream are not inferred by the parser. Whole-stream summaries are workload
summaries, not automatically valid matched-settings benchmarks.

## Schema 1

<!-- CodexAstraUlt-2: Document every array ordering and paired denominator used by the executable analyzer. -->

Records begin with `Uberhar render passes: schema=1` and use whitespace-separated
`key=value` fields. Arrays are comma-separated decimal counters in brackets. The
first callback emits a startup baseline; progress is attempted approximately
every five seconds at existing callback boundaries, with the clock checked every
sixteen callbacks. Stalls can delay a report. A teardown snapshot is attempted
once. Optional logging can omit any of these records.

| Fields | Contract |
| --- | --- |
| `stream`, `session`, `title`, `seq` | Process-local stream/session IDs, 16-digit hexadecimal title ID and attempted report sequence. Title zero is unknown. |
| `callback`, `complete_callbacks` | Callback ordinal and number of complete intervals; `complete_callbacks = max(callback - 1, 0)`. |
| `command_lists`, `top_swaps` | Current guest command-list and top-screen-swap cumulative endpoints. |
| `callback_command_lists`, `callback_top_swaps` | Endpoints frozen at the most recent callback; final-tail activity cannot change this denominator. |
| `wall_ns` | Absolute steady-clock nanoseconds at report time; not UTC, display time or GPU completion time. |
| `discontinuities` | Cumulative identity/guest-counter discontinuities; the parser never computes a ratio across an increment. |
| `starts`, `ends`, `draws`, `pixels` | Four counters in **framebuffer, utility, presentation, clear** order. |
| `compute` | **rectangle, utility** dispatch counts. |
| `end_reasons` | **explicit, pass_change, submission, feedback, transfer, compute, compute_probe, presentation, clear, shutdown**. |
| `changes` | Classified requests: **policy_submission, framebuffer, renderpass, clear_state, area_only_eligible, area_only_guarded, other**. |
| `reuse` | **exact, contained** reuse counts. |
| `transitions` | **graphics_to_compute, compute_to_graphics** observed domain changes. |
| `anomalies` | **begin_while_active, end_mismatch, draw_without_active_pass** accounting observations; investigate instrumentation and rendering before drawing a correctness conclusion. |
| `histogram` | Cumulative complete-callback pass-count histogram. |
| `window_callbacks`, `window_min`, `window_max`, `window_hist` | Exact statistics since the previous report attempt; empty windows have zero extrema. These reset even when delivery fails. |
| `startup_starts`, `tail_starts` | Four category counts before the first callback, and after the most recent callback. Neither contributes to complete-callback rates. |
| `tail_work` | Any incomplete tail begin/end/draw/compute activity, including tails with zero new pass starts. |
| `active` | Zero for no active accounted pass, otherwise category index plus one. |
| `final`, `scope`, `frame_scope` | Teardown-snapshot flag, `queued_commands` and `rasterizer_callback`; not GPU completion or guest display FPS. |

The sixteen histogram buckets are **0, 1, 2–3, 4–7, 8–15, 16–31, 32–63, 64–127,
128–255, 256–511, 512–1023, 1024–2047, 2048–4095, 4096–8191, 8192–16383,
16384 or more**. Histograms count callbacks, not passes.

For two compatible endpoints, let `C = starts - startup_starts - tail_starts`,
element by element. The primary rates are `sum(delta C) / delta complete_callbacks`
and `sum(delta C) / delta callback_top_swaps`. A zero denominator yields
**unavailable**, not zero. Other counter deltas may include final incomplete work
and are labelled accordingly. Exact window minima/maxima can be combined only
when the retained window evidence covers every selected callback; cumulative
histogram differences remain recoverable across omitted report records.

## Validation

<!-- CodexAstraUlt-2: The host gate checks actual formatter compatibility and evidence handling without claiming Thor performance or Android build coverage. -->

```sh
python3 tools/uberhar/test_render_pass_analysis.py --output build/uberhar-probe/render-pass-analysis
```

This compiles the actual production report formatter and counter fields with the
real counter helper and pinned fmt headers, captures synthetic emitted records,
and parses them. Tests cover distinct category totals, startup/tail exclusion,
matching callback-swap denominators, missing reports, histogram/extrema limits,
scene selection, unknown identity, duplicate/conflicting records, resets and
malformed/inconsistent evidence. This is host instrumentation/parser evidence;
Android packaging, real GPU behavior and Thor performance remain separate gates.
