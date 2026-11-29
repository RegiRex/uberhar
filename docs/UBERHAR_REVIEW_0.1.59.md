# 0.1.59 render-pass measurement review

<!-- CodexAstraUlt-2: Record the reviewed diagnostic scope, evidence and limits without inventing runtime measurements. -->

Base: published 0.1.58, `e9c71e94a792d1b7845197ba02ca588d7fd7f7a7`.
The owner requested a new diagnostic APK to investigate excessive render passes.
The archived game summaries lack matched complete pass/frame counts. The earlier
`passes=` log omits direct presentation and partial-clear passes, and its timing
samples cannot substitute for frame counts.

## Architecture and integration

<!-- CodexAstraUlt-2: Preserve rendering policy while making the observed work and denominator explicit. -->

One fixed-size owner-thread counter object observes successful command enqueues.
It covers all three Vulkan pass-start sites and keeps managed framebuffer,
managed utility, presentation and direct-clear categories separate. Actual draw
enqueues and all three compute-dispatch sites have corresponding hooks. Counts
remain active in Native/Combo with optional GPU timestamp sampling disabled.
No GPU command, wait, barrier, submission opportunity or pass-reuse policy is added
or changed. Category draw origins can differ from the reused pass's start category.

Existing callback boundaries pair cumulative counts with guest top-screen swaps
and command lists. Startup and incomplete teardown work do not manufacture frames.
The callback distribution uses fixed histogram bins and exact retained-window
extrema. Optional five-second reports carry sequence and cumulative evidence;
missing records do not justify reconstructing unobserved exact extrema. Final
means a counter snapshot during teardown, not successful application shutdown.

Pass endings distinguish state changes, submissions, feedback, transfers, clears,
compute, presentation and Combo selector probes. Primary change classifications
describe requests; an enqueue failure can prevent the requested ending. Successful
begin/end counters remain authoritative. Started areas are not fragment or memory
traffic measurements. Necessary dependency boundaries must not be removed solely
because their counts are high.

## Validation and review findings

<!-- CodexAstraUlt-2: Recording fixtures establish contracts; retained release gates establish packaging, and owner tests establish device behavior. -->

Focused executable checks passed for the pure counters, actual production report
formatter/lifecycle with pinned fmt, production pass boundaries and their defect
controls, Vulkan stream ordering, existing GPU attribution, compute census,
accelerated draw accounting, readback recovery and frame-workload census. The log
analyzer passed eighteen checks including production-format compatibility,
missing/partial records, scene endpoint selection and accounting-anomaly warnings.
Package metadata and offline publication-contract checks also passed.

Independent review corrected two evidence hazards: an optional timing-observer
enqueue could fail after a real draw, so the cheap draw counter now runs first;
legal utility/framebuffer pass reuse must not be reported as a draw-kind mismatch.
Legacy schema-2 end-reason semantics remain compatible while the new log records
detailed causes. Changed extracted fixtures retain their existing assertions and
deliberate-defect checks; new fixtures execute production counter/report methods.

This workspace did not provide an Android SDK/NDK. Host checks do not establish
ARM64 compilation or GPU behavior. The unchanged hosted Android/shader/package/
signing/publication gates remain required before declaring an APK ready. No Thor
operation or measured performance result is part of this source review.

## Next evidence

<!-- CodexAstraUlt-2: Optimize after a matched game experiment identifies useful boundaries, not from a universal pass-count target. -->

The owner should test repeatable scenes with recorded build, driver, resolution
and settings, retaining exported logs and frame telemetry. Compare Native/Combo
separately, then deliberately compare pass reuse OFF/ON under otherwise matched
conditions. Evaluate frame times and visible correctness alongside counts and
area changes. The analyzer cannot infer scenes, live settings changes, driver
cache coldness, GPU completion or physical memory traffic.

See [measurement contract and analyzer](UBERHAR_RENDER_PASS_DIAGNOSTICS.md).
