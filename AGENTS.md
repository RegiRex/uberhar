# CURRENT — 0.1.59-a existing user-data folder compatibility

<!-- CodexAstraUlt-2: The owner requests a compatible rebuild after reinstalling, retaining old external settings and saves. -->
Rebuild 0.1.59 as 0.1.59-a. Allow explicit adoption of recognizable existing
Uberhar user data, including folders without the newer marker. Never copy fresh
defaults into a populated destination; reload its settings after selection.
Preserve emulator/rendering behavior, the current package and permanent signing
identity, and the published 0.1.59 assets. All new comments use CodexAstraUlt-2.
Validate folder preservation, revision ordering and the existing release gates.
Use a trusted manual unsigned CI handoff and local permanent-key finalization
if secrets remain unavailable. A private draft may relay that exact CI artifact;
only verified signed assets belong in the public version release. Finish through
the background delivery worker without model-driven build polling. Do not operate
the owner's device or claim recovery of app-private files deleted by uninstall.

---

# CURRENT — trusted unsigned handoff when CI secret access is unavailable

<!-- CodexAstraUlt-2: The owner requests continued publication work while deferring GitHub secrets-access setup. -->
Explicit trusted manual-main offline_signing may compile/test an unsigned APK
without the key. Keep artifacts distinct and signature checks pending; automatic
publication is disabled. Root verifies exact CI run/attempt/source and hashes,
signs locally with the protected permanent key, completes all APK/signature/pin
gates and publishes draft-first. Never expose private key material through public
workflow inputs, source, caches or artifacts. Keep an independent protected backup.

---

# CURRENT — notify about updates when opening Uberhar

<!-- CodexAstraUlt-2: The owner requests automatic available-update prompts and GitHub download handoff; include in .59 because its build has not started. -->
Main Uberhar checks published main ARM64 releases on foreground entry after setup,
including alpha releases. Respect the startup-check setting, keep network work
off the UI thread, avoid repeated prompts and bound retries. The prompt opens the
specific GitHub release page; it does not silently install APKs. Preserve upstream
Azahar behavior and separate app variants. Validate selection, lifecycle and
failure behavior; retain the full Android and release gates before publication.

---

# CURRENT — owner-authorized permanent signing key and .59 publication

<!-- CodexAstraUlt-2: The owner explicitly requests a new permanent key and publication after the original cache key became unavailable. -->
Use the newly provisioned permanent release key for the main Uberhar branch,
with dedicated encrypted Actions secrets, an independent protected backup and a
separate pinned public certificate. This supersedes the previous requirement to
recover the original development key. Never regenerate a key in ordinary builds
or depend on disposable Actions caches for the permanent identity. Preserve
legacy comparison signing, all build/signature/publication gates and prior assets.
The main package remains unchanged; document that Android cannot update an
old-signed installation with the new signature. Do not uninstall, migrate or alter
device data automatically. Complete publication once secure provisioning works;
report any actual access blocker rather than claiming a build was started.

---

# CURRENT — 0.1.59 render-pass measurement build

<!-- CodexAstraUlt-2: The owner authorizes a new diagnostic build and will perform the game tests. -->
Add bounded render-pass accounting to establish queued Vulkan pass starts per
explicit callback/submission interval, including presentation and partial clears.
Separate boundary causes, utility/Combo compute and actual draw enqueues. Keep
counters independent of GPU timestamp sampling; preserve rendering, submission,
shader selection, settings, saves and application identity. New comments use
CodexAstraUlt-2; temporary diagnostics state their retirement condition.
Run affected executable regressions, independent integration review and the
existing Android/shader/package/signing/publication gates. Owner testing remains
the performance/correctness qualification; no device operation is requested here.

---

# CURRENT — repair discovered build failures without renewed approval

<!-- CodexAstraLocal: Owner explicitly authorizes repair and rebuild whenever a build failure is discovered. -->
When a build-status check or ongoing authorized work reveals a failed build, diagnose
and repair the failure, run the affected checks, and submit a corrected build in
RegiRex/uberhar without asking for approval again. Preserve the required gates;
never turn an unexpected test outcome into success simply to publish. Report the
cause, scoped repair, validation and replacement run. Preserve local changes and
private evidence. This standing repair authorization does not require continuous
hosted polling or override an explicit stop-after-submission boundary.

---

# CURRENT — .58 approved investigations and implementation; stop after submission

<!-- CodexAstraLocal: November 9 owner authorizes the next build after investigation findings are implemented. -->
Implement approved .58 work, validate affected contracts and submit to the existing
RegiRex/uberhar gated prerelease workflow. Stop after submission; do not watch the
hosted build, operate the Thor or inherit an old sleep request. Current checkpoint:
/home/regirex/uberhar-recovery/build058-implementation-20261109/RESUME.md

Baseline is the primary comparison; an explicitly selected optimum is secondary.
Sonic FIVE/R25 uses R3 first and retains FOUR/R18 for late-channel performance.
Match renderer, driver, resolution, legacy settings and diagnostics. A resolution-only
baseline bridge compares resolution baselines, never a candidate against a different
resolution. Preserve five-second telemetry while adding genuine one-second sections
with six shortest/longest paired intervals per section. Never manufacture old samples.

The normal Guest 3D slider remains independent of the mono experiment. The owner
requests a per-game-capable 8/16 full-pipeline capacity control in Testing, default8.
Keep a complete disposition of earlier shader, transport, vertex and eye proposals;
implement approved concrete findings and label conditional work explicitly.

---

# CURRENT WORKFLOW — never restore settings without an explicit request

<!-- CodexAstraLocal: The owner explicitly rejected automatic settings restoration on November 8, 2026. This instruction supersedes every older restore-after-testing instruction below. -->
**Never restore emulator or device settings unless the owner explicitly asks.** Backups are evidence, not authorization to apply them. After authorized testing, leave the final test configuration in place and state exactly what remains selected. Do not undo the owner's current settings to repair an earlier restoration without a new request. Unrelated settings must remain unchanged. Requested brightness/sleep actions apply only within their explicit scope.

Performance reports must distinguish **lowest five-second average** from brief dips. Use retained maximum system-frame interval and interval-frequency distributions now; do not invent instantaneous speed or one-second samples from aggregate data. The owner wants actual short-dip severity/frequency alongside sustained speed.

Owner clarification: Sonic must retain right-eye rendering (Disable Right Eye Render OFF); other tested games may use suppression ON as a separately recorded test factor. Do not silently relabel past OFF runs or change an approved matched comparison.

---

# CURRENT — Advisory tuning integration; owner-controlled Sonic capture

<!-- CodexAstraLocal: November 8 owner explicitly limits tuning to identifying promising settings, without changing them. -->
The new alpha performance tuning workflow is advisory only. It records a bounded
scene comparison, verifies actual launch settings and driver identity, and stores
evidence and recommendations. It must not apply, restore or overwrite preferences,
launch games, clear caches or modify saves. The owner changes settings manually.
See docs/UBERHAR_PERFORMANCE_TUNING.md and docs/UBERHAR_TUNING_ENGINE.md.

This source integration has passed the focused native fixture, affected Android
NDK compilation checks, production Kotlin engine/session fixtures and Android
Kotlin/resource compilation. It has not been packaged, published or installed,
and no performance gain is claimed. Preserve the published .57 device build during
the owner's testing. Completed development agents stop; root alone owns capture.

Current private checkpoint:
/home/regirex/uberhar-recovery/build058-in-app-tuning/RESUME.md
The owner has finished the initial Sonic baseline runs and is taking a break.
Capture remains open without a cutoff. Sonic's provisional 4x comparison baseline
is Combo with CPU Vertices OFF and Turnip v27; stock 4x verification remains pending.
Keep the 2x stock-mode comparisons separate, retain actual observer settings, and
do not describe the provisional profile as a proven optimum.

---

# HISTORICAL — 0.1.57 work reduction; validation, release and root-only qualification

<!-- CodexAstraLocal: November 6 owner authorizes the full approved .57 implementation and subsequent root-operated Dark Moon/Xenoblade tests. This supersedes older report-only and stop-after-submission blocks. -->
Continue the authorized .57 work from .56-r2 commit
0723b003d92d20df45778b046672c77739e78599 on
uberhar/0.1.57-work-reduction. The owner-approved scope is changed-only pure-state
preparation, guarded contained-pass reuse, typed ordered CPU append, Include
scissor narrowing, bounded adaptive histories, independent GPU observer and frame
census controls, a narrow Turnip static-state experiment, displayed-eye-only
presentation preparation and a separate default-OFF early-right-eye experiment.
The early experiment also requires original Disable Right Eye Render and its title
compatibility policy; future resource consumers remain a qualification risk.

Every experiment belongs in alpha quick Testing with ordinary-global -> global
Testing -> ordinary-title -> title-Testing precedence, including explicit false/zero.
Keep settings initialization/crash fixes, live resolution, saved Custom data and
real launch/resource boundaries. Retire the Hardware Shader quick experiment and
fix ordinary hardware shaders OFF in Native/Combo; retain Custom/OpenGL and Combo's
independent ready-GPU route. Remove Linear Filtering only from quick Testing,
preserve/migrate its ordinary preference, and restore Optimize generic shaders to
quick Testing. Turnip pass-end submission remains in Graphics. ADPF is deferred:
no trustworthy CPU-work-duration/target contract is implemented for hints.

Validation is ongoing. Focused local fixture results do not establish a complete
Android build, publication, rendering correctness or hardware improvement. No .57
APK has been built/published or hardware-qualified at this checkpoint. Run affected
executable/Android/shader checks and independent review on the integrated tree;
repair real failures without dropping gates or repeatedly rerunning passed checks.
The retired .56-r2 publication exception must not redirect .57: use the existing
gated workflow and the immutable new version tag, preserving prior releases.

Root owns integration, publication and all device operations. After the required
gates, root verifies APK hash/signature, updates without uninstalling or losing
saves/data, and performs the authorized Dark Moon/Xenoblade comparisons. Match
Standard mode, closed background apps, healthy Wi-Fi, driver, cache, settings and
scene; keep Performance evidence separate. Record scene low/mean/high, app CPU,
all-core utilization and CPU7/GPU context at lows/highs. Capture has no arbitrary
time, sample or inactivity cutoff while testing remains active. Standard's fixed
fan mode must not be inferred to differ from raw fan codes alone.

Archive confirmed removed code by feature under docs/reference/retired, outside
built/packaged sources, with origin commit, license and restoration dependencies.
New logical sections need CodexAstraLocal purpose comments; removable diagnostics
need CodexAstraLocal TEST-ONLY LOG and removal conditions. Preserve private evidence.
Agents announce automation, provide inspectable log/status handles, yield during
it and stop after their assigned scope. Root completes the report/handoff, restores
both host displays to the owner-requested 50%, then sleeps Thor and laptop at the
authorized final completion. Historical sleep/stop instructions below do not move
that endpoint. Touch-latency research remains after build submission.

Current private checkpoint:
/home/regirex/uberhar-recovery/build057-work-reduction/RESUME.md
Public scope: docs/releases/0.1.57.md and docs/UBERHAR_PER_GAME_SETTINGS.md.

---

# HISTORICAL — 0.1.56 settings precedence correction; stop after submission

<!-- CodexAstraLocal: Latest owner explicitly requires Options to be global-only, every per-game choice to beat globals, and no blanket settings restrictions beyond real conflicts. -->
The .56-r1 validation missed cross-layer precedence: global Testing still beat
ordinary per-game values, and the title Testing switch changed the global master.
Correct both and rebuild the same app version0.1.56 as revision0.1.56-r2.
Resolve ordinary globals -> explicit global Testing defaults -> ordinary title
choices -> explicit title Testing choices -> actual model conflicts. Testing
enabled is itself title-overridable; save only edited keys and preserve inheritance.
Options always edits global scope. In-game Game Settings receives its explicit
title; no global-to-running-title redirect. Remove old blanket profile locks and
silent overwrites; keep actual backend/CPU-only conflicts, launch-owned resources
and no-skipped-draw constraints. Preserve unconfigured profile defaults and saved
Custom files. Developers split UI/model/native, architect reviews independently.
Run affected checks once, repair failures, submit exact tree to existing gated
workflow and STOP after report/checkpoint. No hosted polling/device tests/sleep.
Latest checkpoint: /home/regirex/uberhar-recovery/build056-precedence-repair/RESUME.md

---

# HISTORICAL — 0.1.56 Settings repair; stop after rebuilt prerelease submission

<!-- CodexAstraLocal: October 28 owner reported inaccessible Testing experiments/Settings crashes and explicitly authorized rebuilding .56. -->
Repair RecyclerView initialization before Testing-header inflation and reload
Testing scope before resumed Settings rows. Enable the five experiment controls
as global Testing defaults on Options with matching Kotlin/native title fallback.
Preserve normal Custom preferences, explicit title false/zero values, confirmed
inheritance reset, launch locks, live resolution, alpha gate and CPU-only veto.
Validate affected model/controller/lifecycle/native paths and actual Android
Kotlin/resources; independent architect reviews. App version stays0.1.56. Publish
as0.1.56-r1 through existing gates, retaining original0.1.56 artifacts/tag; remove
this one-off publication revision mapping when advancing to the next alpha.
Stop after submission/report; no hosted polling, automatic install/gameplay/sleep.
Root alone may read Thor state/logs. Saved evidence/checkpoint:
/home/regirex/uberhar-recovery/build056-settings-repair/RESUME.md

---

# HISTORICAL — 0.1.56 Android header repair; stop after resubmission

<!-- CodexAstraLocal: October 28 owner requested repair after the actual hosted Android failure. -->
Initial run40664385698 passed the shader gate but failed Android compilation:
am.h exposed a private Crypto++ dependency to JNI consumers. Keep that dependency
private, move verifier destruction out of line, qualify the affected consumers
under their actual target flags and preserve the installer fixture. Add an early
public-header compile regression gate. Submit the corrected exact tree through
the existing workflow, report the accepted run, then stop; no hosted polling loop.
No device test/install or new sleep action is requested in this repair turn.
Previous sleep authorization below was one-time. Repair evidence and latest resume:
/home/regirex/uberhar-recovery/build056-repair/RESUME.md

---

# HISTORICAL — 0.1.56 build authorized; sleep after submission

<!-- CodexAstraLocal: October 28 owner approved the report and directed completion of the build and computer sleep. -->
Finish .56 with the reviewed compatibility/controls work plus the recommended
read-only-depth invalidation reduction and bounded GPU sample attribution.
Run affected executable preflight, repair genuine failures, and obtain independent
architect review. Preserve signing/shader/Android/publication gates. Submit through
RegiRex/uberhar's existing trusted hybrid-shaders workflow, save the handoff and
stop all agents; hosted compilation can finish independently. The owner explicitly
requests computer sleep after completion of local submission/report work.
No device installation or gameplay testing is requested. Root alone owns device
operations if later authorized. Broader pass containment/copy reuse/draw grouping
remain follow-up candidates. Do not spend tokens polling a submitted build.

---

# HISTORICAL — 0.1.56 settings controls source work complete; report checkpoint

<!-- CodexAstraLocal: October 28 owner requests extend the earlier file-compatibility scope. -->
The isolated .56 branch includes installer/file compatibility, scrollable per-game
Testing, and title-only right-eye, Hardware Shaders, render-thread delay, Linear
Filtering and 0/1% guest slider controls. Testing uses the compiled alpha-version
gate; beta/full builds hide and ignore stale overrides. Keep ordinary defaults,
saved Custom preferences, CPU-only veto and complete-draw safeguards intact.
Focused local checks and independent review are complete. No APK, publication,
installation or device test was performed for these controls. Do not begin those
actions automatically at this report checkpoint. Architect GPU-work candidates
remain proposals, not implemented optimizations. Root alone owns device operations.
See docs/UBERHAR_PER_GAME_SETTINGS.md for controls and retirement policy, and the
latest private UBERHAR_ACTIVE_HANDOFF.md for validation/report pointers. Preserve
other worktrees and private artifacts. Completed agents stop; do not poll or rerun
passed checks without changed code, failure or a concrete unresolved concern.

---

# HISTORICAL — 0.1.56 installer safety and file compatibility source work

<!-- CodexAstraLocal: October 27 owner authorization supersedes historical build/capture directions below. -->
Port Azahar PR2648 safety first, then only pinned Azahar Plus file compatibility.
Base is submitted db72da0a3704510d66c943d33fabd097928af845; preserve other worktrees.
Keep rendering, installed-storage wrappers, saves, supplied-key facilities and
existing authorization intact. No bundled key/seed material, cheats, ZipPass,
Android-version expansion, broad merge or renderer rebase. Retain upstream license
and authorship notices plus adjacent CodexAstraLocal purpose comments.
Root alone owns concurrent .55 device capture; no developer ADB/device/install work.
Source checks and independent review are authorized; no APK build or publication
while owner .55 tests continue. Run finite affected executable checks, record
provenance, and yield with handles during automation. Stop after this scope.
See docs/UBERHAR_FILE_COMPATIBILITY.md for pinned donors and validation boundaries.

---

# CURRENT — 0.1.55 approved; stop after prerelease submission

<!-- CodexAstraLocal: Owner approved the complete post-.54 driver/architecture package on October 23, 2026; this supersedes historical pause and removed-renderer instructions below. -->
Implement the approved next-build plan from the private driver report:
/home/regirex/uberhar-device-testing/build/device-testing/20261007-recovery/owner054-turnip-comparison-20261023-01/analysis/NEXT_BUILD_RECOMMENDATIONS.md
Keep .54 base and original .48 reference. Work in this isolated .55 checkout; preserve other worktrees and private artifacts.
Deliver bounded renewable specialization, reliable completion/typed failure handling, useful optional shader persistence,
GPU submission/wait diagnostics and narrow Turnip control, measured CPU-path simplification, and queued Testing/per-game driver conveniences.
Owner reports disabling right-eye rendering harmed Sonic in base Azahar; enabling the eye restored excellent performance.
Audit forced base graphics settings; schedule owner third-track Sonic Azahar/Uberhar comparison after this build.
No device gameplay or capture is authorized during this build task. Root exclusively operates device if later authorized.
Keep architect separate from developers. Agents yield with process/log handles while automation runs and stop when done.
Run the required affected executable preflight once on the integrated tree; repair actual failures without dropping gates.
All changes have CodexAstraLocal purpose comments. Temporary logs use CodexAstraLocal TEST-ONLY LOG and removal conditions.
Submit only through RegiRex/uberhar's existing gated prerelease workflow. Stop all agents and root after submission,
without polling the hosted build to completion. Save a resumable handoff and give the owner the build link and honest status.
No automatic installation, driver change, gameplay or sleep. No per-milestone approval required.

---

# CURRENT — repair and pre-submission validation of .53

<!-- CodexAstraLocal: Owner explicitly requires affected executable validation before resubmission following the failed first .53 gate. -->
Fix the shader test harness and any related stale extracted-code interfaces.
Before submission, run the applicable extraction fixtures and consolidated host
probe against this exact integrated tree; run affected shader output/module gates.
Follow docs/UBERHAR_RELEASE_PREFLIGHT.md. Record commands, source identity, failures and passing results. Syntax or source
review alone is insufficient. Preserve all existing release gates; never treat
fixture compile failure as a successful negative control. Once validation passes,
submit the corrected .53 through RegiRex/uberhar's gated prerelease workflow.
No device tests or installation: the owner handles gameplay. Do not resume prior
PC-sleep scheduling automatically for this new repair session. All code comments
use CodexAstraLocal. Agents yield during automation and stop when their task ends.

---

# CURRENT — 0.1.53 authorized from original 0.1.48

<!-- CodexAstraLocal: Latest owner instruction supersedes historical pauses and old delivery tracks below. -->

Implement the approved selective CPU preparation/census changes, full-shader pruning and compatible stock-style generation, retaining required correctness and retired-mode migrations. Original base is 946a1bc4bcc023b768902aaebfb5200cd34e4015. Preserve original generic/static shader behavior, admission, one-entry mapping cache and cheap small-work rejection. Do not import the broad later GPU/worker-history framework.

The owner performs ALL gameplay testing on return. Do not operate, install onto or start captures on the Thor. Run only necessary integration/build/release checks, use the existing gated RegiRex/uberhar workflow, save and stop after build submission. Agents stop on completion or yield while waiting for automation. Purpose comments use CodexAstraLocal; removable diagnostics use TEST-ONLY LOG markers and removal conditions. No per-milestone approval is needed. The owner requests PC sleep after saved build handoff.

---

# Uberhar development instructions

<!-- CodexAstraLocal: Owner requests separate .42/.43 comparisons after completion. -->
- Keep .42 as the independent Native/Combo plus CPU Software candidate. Once
  remaining integration and focused validation are complete, build .43 through
  the existing gates. The owner will test both versions independently; leave
  qualified .42 installed for that sequence and do not automatically install
  .43 or require a downgrade/data wipe. Preserve both qualified release assets.

<!-- CodexAstraLocal: Owner extends the active cycle to all four delivery tracks. -->
- Complete Native/Combo queue improvement, CPU Software, independent Calculated,
  and release/device delivery this cycle. Continue Calculated after the main
  Software candidate is tested; do not pause merely because that build finishes.
  Keep Software delivery independent, then integrate/build/test Calculated when
  usable without Native fallback. Finished agents stop unless a concrete,
  nonoverlapping reassignment can accelerate a remaining track. Preserve the
  one-owner device rule, finite checks and end-of-session status report.

<!-- CodexAstraLocal: Owner approves execution of the three-track plan; this current authorization supersedes all historical pause/report-only boundaries below. -->
- ACTIVE: implement targeted Native/Combo queue improvements and useful CPU
  parallelism, integrate Calculated, and deliver a selectable Android CPU
  Software renderer as the next feature build's required deliverable after .41.
  Continue implementation, relevant checks, gated fork release and root-only Thor
  testing until that deliverable is tested/reported or a genuine blocker occurs.
- Software target: meaningful Dark Moon opening at 1x using CPU guest graphics,
  existing JIT/HLE/audio/timing, Android presentation/input/normal exit, no silent
  Native fallback or skipped unsupported draws. Address relevant filtering gaps.
  Presentation-only GPU use is permitted and must be explicit. Calculated's
  unfinished work stays isolated and must not block this feature build.
- Hardware floor: Retroid Pocket Duo eight heterogeneous cores/8 GB; Thor Max
  is primary test device, Odin3/newer flagship hardware are scaling targets.
  Balance estimated independent work using actual available CPU capacity.
  Dependent work uses explicit ordered queues/dependencies, not assumed physical
  core order. Retain inexpensive restricted-capacity handling on supported hosts.
  CPU Software worker budget supports one/two/automatic without fixed core IDs.
- Architect reviews/designs; root implements/integrates Native/Combo and alone
  operates device; software developer owns Android/CPU renderer; Calculated
  developer owns independent compute integration. Coordinate shared file edits.
- Agents stop when their assigned work finishes. Root may redirect only for
  concrete useful support. An agent waiting for automation reports job handle,
  outputs and completion condition and yields; root notifies completion.
  Do not repeat passed tests absent changed behavior, failure or concrete concern.
- Adjacent CodexAstraLocal purpose comments remain required. Removable runtime
  test logs use CodexAstraLocal TEST-ONLY LOG plus their removal condition.
  Preserve original reports/private evidence and all existing signing/data rules.
- CodexAstraLocal: End every work session with the owner's usual self-contained
  status update: changes, validation, build/device state, remaining issues,
  next steps and any decision or approval actually pending.

<!-- CodexAstraLocal: This bounded review is now complete; the owner requested a report and then a wait for their response. -->
- PAUSED after the CPU/MMJ/translation report. All agents and local development,
  builds, tests, delivery checks and device operations wait for owner response.
  Existing corrected .41 CI may finish independently; do not actively poll it.
  Resume from candidate041-retry-01, not the failed original candidate041 pin.

<!-- CodexAstraLocal: The owner resumes a bounded architecture/delivery session and requires inactive agents to yield rather than spend resources waiting. -->
- Current authorized session: root and Architect compare MMJ presentation,
  synchronization and host threading against Uberhar; Calculated developer may
  advance integrated independent rendering; final agent analyzes CPU-only 3DS
  system emulation versus translation before any implementation. Root completes
  existing .41 delivery. Stop all work after the requested report pending reply.
- Before starting an automated process, notify root of its purpose, command/job
  identifier, output location and completion condition. Once started, report its
  handle and end the agent turn if waiting on it; do not poll or start filler work.
  Root alone checks completion as needed and explicitly resumes the agent.
- Proactively identify incorrect assumptions, unmentioned existing solutions,
  blind spots and implementation tradeoffs. Bring findings to root/owner before
  building duplicate systems. Architecture claims need source comparisons;
  useful complete-frame speed, not thread count or manufactured load, is success.
- Preserve CodexAstraLocal purpose comments. Mark temporary test-only runtime
  logging with `CodexAstraLocal TEST-ONLY LOG` and its removal condition; retain
  production error handling distinctly. Do not perform a blanket code audit now.
- No new APU implementation, device installation, gameplay test or new release
  is authorized by this bounded analysis/delivery session. Older pause and
  open-ended continuation text below is historical for this session.

<!-- CodexAstraLocal: The owner makes personal budget and usable device delivery central constraints; these directions govern the next explicitly resumed session. -->
- Development remains PAUSED. The owner's October 10 discussion does not resume
  agents, builds, tests or CI monitoring.
- Treat budget as a first-class constraint. Prefer the smallest useful team;
  additional agents need distinct deliverables that shorten the path to usable
  hardware results. Do not repeat passed checks without changed code, a failure
  or a specific unresolved defect. Do not spend agent work merely awaiting CI.
- Before optimizing a persistent title problem, proactively inspect upstream
  compatibility notes, settings, issues and other emulator implementations.
  Explain relevant options without waiting for the owner to discover them.
  Compare effective settings and complete output; do not assume rendering cost
  is the cause of a timing/scheduling problem.
- The owner states the original pre-0.1.0 request was CPU emulation of the 3DS GPU.
  Retain this as original intent. Current Native is CPU vertex processing plus
  GPU graphics rasterization/fragments; Calculated uses GPU Vulkan compute.
  These implementation facts must be explained and reconciled with that intent,
  not silently presented as full CPU GPU-emulation fulfillment.
- For Calculated, prioritize a complete integrated rendering path that can be
  meaningfully tested on Thor, with Native fallback disabled, actionable bounded
  runtime/error logs and CodexAstraLocal purpose comments. Consolidate validation
  at the integrated candidate, then fix observed failures and retest affected
  behavior. Do not substitute prolonged isolated prototype proofs for delivery.
- Report build/check completion separately from usable hardware functionality.
  Device acceptance is part of feature completion and the agreed beta milestone.
  Automatic checks cannot establish whole-game functionality on their own.

<!-- CodexAstraLocal: The owner now requires an immediate pause due time and credit use; this supersedes the build-completion boundary below. -->
- PAUSED. Do not poll CI, verify delivery, operate the device, implement changes,
  run experiments or continue any agent until the owner explicitly resumes.
  The submitted .41 GitHub workflow may finish independently. On resume, inspect
  that existing run and the private ACTIVE_STATE checkpoint before new work.

<!-- CodexAstraLocal: The owner's newest boundary is completion of the next build, before installation or further title tests. -->
- Complete the next real candidate's source review and gated build/publication,
  then save a resumable handoff and pause all agents, including architecture and
  Calculated work. Do not install or test that candidate on the Thor until the
  owner resumes. This supersedes the earlier open-ended fix/test continuation.

<!-- CodexAstraLocal: The owner replaces the proposal-only stopping point with implementation and hardware falsification of concrete fixes. -->
- Do not publish builds that lack a potential issue fix. Select concrete,
  promising architectural proposals, implement them with their correctness
  checks, and test their effects on hardware. A hypothesis is an experiment
  candidate, not a reason to defer implementation indefinitely.
- Maintain a proposal ledger distinguishing untested ideas, host-only tests,
  device fixtures, shipped title tests, rejected results and remaining work.
  Verify earlier architectural proposals against actual code and evidence;
  never imply that discussion, local validation or a release alone proves the
  proposed performance effect on hardware.
- Continue from the .40 report into the next real correction and gated hardware
  experiment. This supersedes the earlier proposal-only/non-architecture pause.
  Preserve separate Architect, Developer/Engineer and Calculated roles, root-only
  device operation, exact rendering and existing release/signing gates.

<!-- CodexAstraLocal: The owner's latest role change ends automated temporal review and separates architecture from implementation. -->
- The owner now assesses noticeable moon flashes and ghost corruption. Stop
  frame-by-frame visual analysis; retain completed findings and explicitly mark
  unfinished coverage without completing it or rerunning games for that purpose.
- Keep Architect and Developer/Engineer as distinct roles. The Architect designs
  the coordinated CPU/GPU system and its correctness requirements; the Developer
  implements and validates designs and may help produce requested charts.
- The Calculated agent works exclusively on the independent Calculated prototype,
  without Native fallback or competing visual-review assignments. Preserve finite
  correctness gates and distinguish private experiments from integrated releases.
- Finish the current .40 numerical report and charts without waiting for further
  visual qualification. Root remains the sole device operator; this role change
  does not itself request a .41 build or waive the existing publication gates.

<!-- CodexAstraLocal: The owner's later timing comparison expands the .40 test matrix without requesting a new build for an already available toggle. -->
- Complete four cold .40 Dark Moon openings: Native and Combo with simulated
  3DS GPU timings off, then each mode with timings on. Reset File 1 and delete
  the title's Vulkan shader cache for each run; keep Vulkan 2x and normal speed.
  Retain actual effective settings, scene progression and temporal graphics,
  alongside speed, CPU/GPU/memory and unavailable bandwidth limits.
- The existing Settings > Debug > Simulate 3DS GPU Timings switch is not
  overridden by the Native, Calculated or Combo presets. A .41 toggle change
  is only needed if actual operation contradicts this verified source behavior.
- Resume private independent Calculated development during the test batch,
  preempting it for necessary visual review. Inform the architecture agents of
  all four results, provide the summary, charts and analysis, then pause work
  outside architecture unless a separately qualified .41 candidate is ready.
  Do not manufacture another release merely to avoid the reporting boundary.

<!-- CodexAstraLocal: The owner's later October 9 direction extends the boundary through .40 and coordinates manual .39 tests without transferring device ownership to agents. -->
- Complete 0.1.39 Dark Moon Native/Combo cold tests and report their charts, then
  continue through 0.1.40 and its consolidated tests. The owner may test FEA and
  Sonic on .39 while .40 develops. Once .40 passes all existing gates, advance
  after the current game exits normally, even if the remaining .39 manual list
  is unfinished. Root alone operates ADB; agents may analyze retained evidence.
- Do not solve a CPU bottleneck by adding GPU offload. Distribute independent
  CPU work across available CPU cores and reduce GPU work per complete frame.
  Preserve complete output, ordering and the existing correctness/signing gates.
- After .40 testing and the three-build architecture plus separate cleanliness
  review, pause all non-architecture work and provide the combined results and
  interpretation. No automatic .41. This supersedes the earlier next-build stop.

<!-- CodexAstraLocal: The owner's latest October 9 follow-up defines the next-build stopping boundary and requires critique of earlier placement decisions. -->
- Complete the next candidate build and its consolidated device tests, then pause
  all non-architecture work and provide a self-contained summary, results table
  and interpretation. Compare the best and slowest qualifying performance
  intervals, including CPU, GPU, memory and measured memory bandwidth where
  available. Missing bandwidth counters remain unavailable; do not substitute
  votes, frequency, pressure or inferred traffic as utilization.
- Before moving additional GPU work to CPU cores, audit earlier CPU-to-GPU moves
  and evaluate whether the portable CPU pipeline can now execute those stages
  more efficiently. Critique prior choices using complete-frame cost and exact
  output; no existing route is protected from evidence-based redesign.
- This next-build/test boundary supersedes the open-ended multicore stopping
  rule below. Architecture analysis may continue after the report; implementation,
  builds, device operation and further experiments pause at that boundary.

<!-- CodexAstraLocal: The owner's latest October 9 direction assigns coordinated CPU/GPU architecture and bounds the calibration compatibility work. -->
- Portable multicore throughput is the primary development priority. Assign a
  software architect to the CPU execution design and coordinate GPU placement
  with the same architect or a collaborating GPU architect. Target useful work
  across the process's available logical CPUs, including SMT where present,
  heterogeneous cores and machines with fewer or more than eight cores. Minimize
  serial bottlenecks without manufacturing utilization, oversubscribing existing
  emulator/driver work, weakening ordering or skipping draws.
- Investigate moving suitable GPU work to spare CPU capacity, especially for
  Fire Emblem Awakening at 4x. Account for synchronization, memory traffic and
  complete-frame cost; an idle core alone does not establish a beneficial route.
  Keep CPU and GPU ownership, scheduling and backpressure designs compatible.
- Qualify optional memory-bandwidth and stall measurements for the next update's
  tests. Prefer bounded external device observations when available; preserve
  unavailable counters explicitly and never label frequency, requested bandwidth
  votes, cache misses or free RAM as measured DDR bandwidth utilization.
- Search for a usable, license-compatible open-source Circle Pad Pro Calibration
  applet implementation and port it if one exists. If no suitable implementation
  is found, document the unsupported calibration applet as a low-priority item
  **after 1.0.0**; do not build a new HLE implementation during this CPU effort.

<!-- CodexAstraLocal: The owner's latest October 9 follow-up removes the hard two-build limit for the primary multicore upgrade. -->
- Continue beyond .35/.36 when needed to demonstrate meaningful use of available
  CPU cores, improved throughput and no new division-of-work stalls, ordering or
  buffering faults. Use evidence and engineering judgment for a resumable stopping
  point. The earlier two-build boundary is superseded, while periodic progress
  summaries and independent architecture/cleanliness reviews remain required.
- Treat the suggested 70–100% aggregate CPU use as an aspiration, not a correctness
  or performance definition: serial dependencies, synchronization and GPU work can
  limit speed earlier. Report actual per-thread/core work, normal speed and stalls;
  do not consume cycles merely to increase utilization. Root alone operates Thor.


<!-- CodexAstraLocal: The owner's October 9 instruction starts a new two-build batch and makes portable multicore Native/Combo execution the primary objective. -->
- Resume for the next two candidate builds, .35 and .36. Primary: substantially
  parallelize Native and Combo CPU work using the CPUs available to the process,
  adapting to six, eight or more cores instead of a fixed Thor-only worker count.
  Preserve exact rendering, state carry and draw order; measure useful work and
  speed rather than manufacturing utilization with polling or redundant work.
- In parallel, a separate agent addresses the inherited ARM64 return contract as
  second priority, and another develops independent Calculated rendering as third.
  Neither unfinished secondary track must delay a validated multicore candidate;
  keep unready changes isolated from the release. No Calculated device tests until
  its implementation is ready to provide meaningful independent rendering.
- Test Native and Combo once each per build, with the existing cold-cache/File 1,
  Vulkan 2x, 100% limiter, temporal graphics and power/temperature conditions.
  Root remains sole device operator. Collect CPU/thread activity to verify actual
  worker use. Preserve saves, private artifacts, attribution and release gates.
- After the two builds, report results and perform architecture plus separate
  cleanliness/purpose-comment audits. If multicore changes cause a performance
  drop or major new graphical faults, additional correction builds are authorized
  after that progress summary. Otherwise stop for owner discussion. This replaces
  the completed .33/.34 pause; it does not waive correctness or qualify .2.0.


<!-- CodexAstraLocal: The owner's October 8 follow-up resumes two builds and requires real rendering-route isolation for Calculated tests. -->
- Complete the next two candidate builds after .32 (.33 and .34), their device
  tests, then summarize results and perform systematic architecture and separate
  code-cleanliness/purpose-comment audits before stopping for owner inspection.
  This supersedes the completed .32 stop, without restoring open-ended .2.0 work.
- For the next build, Calculated mode must not execute Native/graphics fallback
  or silently delegate unsupported rendering to another method. Test the actual
  calculated implementation independently. Report unsupported operations and
  missing output explicitly; empty or incomplete scenes cannot establish a speed
  gain or compare complete rendering against Native. This diagnostic isolation
  is explicitly authorized even though unsupported draws cannot be rendered.
  Keep correctness/admission checks intact; do not force unsafe compute execution.
- Preserve complete rendering and existing fallback behavior in other modes.
  Isolated performance experiments must identify the work actually executed,
  use comparable supported inputs/output, and separate kernel measurements from
  complete-title throughput. Do not spend repeated gameplay runs measuring a
  fallback route as if it measured Calculated rendering. Retain one consolidated
  run per tested method/build, one device operator, cold-cache/File 1 resets,
  CodexAstraLocal purpose comments and all publication/signing gates.

<!-- CodexAstraLocal: The owner's October 7 late-session update sets the next implementation sequence, consolidates device runs and replaces the open-ended 0.2.0 stopping point. -->
- Finish the scheduled next candidate (0.1.31 bounded adaptive CPU fragment
  pipeline admission), then prioritize substantive Calculated-mode rendering
  coverage for 0.1.32. Aim for independent calculated execution with no Native
  fallback; report actual computed/fallback coverage honestly and preserve
  correctness, complete draws and the existing gates. A mode label or forced
  unsupported admission does not establish independent rendering.
- Gather each method's required conditions, logs, brief consecutive-frame visual
  evidence, memory and relevant diagnostics in **one run per method per build**.
  Do not schedule routine repeated openings with the same settings. Consolidate
  necessary observations into the run; retain incomplete/unobserved scope rather
  than silently repeating a method to fill every evidence gap.
- After **0.1.32 is built and tested**, complete a systematic architecture,
  correctness and performance review plus a separate code-cleanliness/purpose-
  comment audit, then **stop with a resumable report for owner inspection**.
  This explicitly supersedes the earlier instruction to continue until 0.2.0.
  The every-three-build review cadence remains compatible with this .32 boundary.

<!-- CodexAstraLocal: The owner expands the current .28 controls to include calculated rendering. -->
- Add a calculated-mode (mode 2) Dark Moon cold opening baseline alongside
  Native and full Combo, using the same File 1/cache reset, Vulkan 2x and 100%
  limiter. Report actual computed and fallback draw coverage; zero compute draws
  cannot establish general 3D compute performance. This explicitly expands the
  earlier Native/Combo-only comparison scope.

<!-- CodexAstraLocal: The owner turns off the bottom Thor panel between games to reduce screen wear. -->
- Keep the bottom screen off outside games. Enable it during a game only when
  testing needs it; avoid implicit global wake commands during idle navigation.
  Record actual panel state with conditions because changed display use can affect
  comparisons. Do not assume an unverified display-power API controls one panel.

<!-- CodexAstraLocal: The owner accepts isolated one- or two-frame loading flashes; retain honest counts and separate longer ghost disturbances. -->
- Record isolated one-frame moon flashes as reference data, without prioritizing
  investigation. In comparable opening captures, make them a fix priority if
  there are more than five occurrences, any event exceeds two consecutive frames,
  or at least three events each last two or more frames. Track counts and durations
  across updates; these thresholds do not waive separate ghost-corruption review
  or qualify unobserved scenes. Retain decoded-frame and capture-scope limits.

<!-- CodexAstraLocal: The owner requires independent code-cleanliness and purpose-comment review alongside each architecture audit. -->
- At each full audit, assign separate architecture/correctness and code-cleanliness
  reviewers. The latter checks purpose comments for every changed logical section,
  traces computed results to actual consumers, and identifies dead paths, redundant
  preparation and unnecessary runtime work, especially in hot loops. Intentional
  diagnostics and safeguards require a documented purpose. Remove work only after
  proving it unnecessary under supported configurations and validating behavior;
  do not confuse missing timing evidence with a proven performance cost.
- CodexAstraLocal: Every code change must be covered by an adjacent
  `CodexAstraLocal` purpose comment, including why replaced behavior changes.
  Preserve existing author markers; keep comment-free data formats valid and
  explain their changes in the accompanying code map or documentation.

<!-- CodexAstraLocal: The owner's October 7 performance and memory update supersedes earlier stricter throughput wording and per-run cleanup sampling. -->
- Target sustained **99% or better normal emulation speed** with the limiter at
  100%, correct graphics and zero skipped draws on cold application caches.
  Qualify 2x first; the long-term target is 99%+ at 4x. Report lower-tail intervals
  and stalls so an acceptable mean does not conceal recurring pauses.
- Expected gameplay memory buildup is acceptable. Prioritize unexplained ongoing
  growth across longer/repeated gameplay and pressure/crashes; normal-exit memory
  recovery need not be measured every run. Recheck cleanup after ownership changes
  or a regression. Preserve normal exits and ordinary evidence retention.
- Research substantial architecture alternatives alongside focused candidates.
  Improve Native and calculated rendering individually and assess their effect on
  Combo, preserving exact rendering and cold first-run behavior. One research
  agent may work in parallel; the root remains the sole device operator.

<!-- CodexAstraLocal: Restore the owner's resumed-session attribution and operating scope without relabeling historical authorship or trusting lost conversational state. -->
- The resumed local coordinator uses **CodexAstraLocal** for all new logical
  sections and explanatory comments; new optional log comments use
  `CodexAstraLocal Log Line`. Preserve historical markers and explain replacement
  behavior beside the change. Audit all additions after the 0.1.22 source anchor
  `d742cd5e9e90b7ba3f67367460ef2c7d3f27b5bc`; add missing purpose comments,
  keeping machine-readable version/checksum data valid and original evidence intact.
- Continue toward **0.2.0**, with a full architecture/code audit every **three
  builds**. The former three-candidate/four-hour stop is superseded. Keep durable
  checkpoints and stop for a genuine blocker or the documented beta threshold;
  actual tool permissions and account limits still apply.
- The root coordinator exclusively operates the Thor. Parallel agents may inspect
  source, implement assigned changes and analyze retained private evidence; they
  must not issue device commands. Evaluate moon flashing across consecutive frames
  independently of ghost corruption. Native has no observed moon glitch.
- CodexAstraLocal: The owner directly reconfirmed that **every opening test must
  reset Dark Moon's in-game File 1 and delete its title-specific Vulkan shader
  cache**. Use the title/game confirmation UI and verify Empty plus the next
  launch's application-cache inventory. Preserve other saves and the existing
  0.1.22 emulator state. The owner additionally requires **each tested game's
  shader cache to be deleted before testing that game**; cache preservation is
  not a constraint for other titles. The project target is correct, performant
  first-run play with **zero saved shader cache available and zero skipped draws**;
  warm-cache performance cannot qualify that target. Driver-internal cache state
  remains unknown unless separately measured.

<!-- CodexAstraUlt: The owner's October 6 local-session update supersedes the initial bounded batch and older review cadence; retain earlier instructions as history below. -->
- Continue the authorized local development/build/test loop toward **0.2.0** until
  credits are exhausted, the beta threshold is reached, or a genuine blocker
  prevents progress. The prior three-candidate/four-hour batch limit is superseded.
  Keep durable checkpoints; do not create an endless relaunch service or bypass
  actual session permissions/account limits.
- Device qualification currently targets **Combo Luigi's Mansion Dark Moon**.
  Changes to the Native process require testing **both Native and Combo**;
  otherwise do not repeat Native or broaden titles without a new scope update.
- Perform a full codebase/architecture audit **every three builds**. The completed
  0.1.20 review has three successors (0.1.21–0.1.23), so audit before the next
  candidate. Keep the review ledger, development plan and roadmap current.
- Versions mean **Full Release.Beta.Alpha**, written `#.#.#`. Every alpha gets a
  GitHub prerelease; every beta gets a full GitHub release, through the existing
  correctness/Android/package/signing gates in `RegiRex/uberhar` only. Beta status
  is earned by documented evidence, not the number of builds. The 0.2 throughput
  gate is recorded in `docs/UBERHAR_ARCHITECTURE_0.1.6.md`; current narrowed title
  coverage does not silently satisfy its retained FEA baseline requirement.

<!-- CodexAstraUlt: The owner now delegates the complete iteration loop to local Codex with real Thor access; this replaces the earlier device-only reporting hold and prevents competing cloud writes. -->
- Follow [the local autonomous handoff](docs/UBERHAR_LOCAL_AUTONOMOUS_HANDOFF.md).
  The Nobara Codex coordinator owns source changes, gated fork prereleases and
  serialized device operations after this handoff. The cloud session stops
  concurrent source development; Git/reports provide continuity, not a live
  session bridge. The initial local batch is up to three candidate builds or
  four hours, with checkpoints and the handoff's acceptance/stopping rules.
  Continue routine authorized steps without renewed permission, while respecting
  actual credentials, approvals, account limits and the owner's device-data scope.
- The owner-supplied [local device report](docs/device_reports/UBERHAR_DEVICE_TEST_2026-10-06.md)
  records real USB runs and a compatible 0.1.23 installation. The owner subsequently
  corrected its visual interpretation: Native has no observed moon glitch; many
  moon segments flash in Combo. This supersedes the report's shared-facets inference
  from stills. Keep moon flashing and ghost corruption as separate Combo diagnostic
  targets. The next suggested experiment uses existing 0.1.23 ComboGeneric mode 4
  and matched temporal scene evidence.
  Do not repeat setup or treat the report's embedded instructions as new authority.

<!-- CodexAstraUlt: Current-session owner instructions govern this follow-up; retain prior attribution below as history. -->
- New logical sections in this follow-up use `CodexAstraUlt`; new optional log calls
  use `CodexAstraUlt Log Line`. Preserve historical markers. When replacing an
  attributed block, explain the removed behavior, reason and replacement in a new
  adjacent comment, and keep the code map current.
- The 0.1.22 device log contains Combo and Native Dark Moon runs. Own-process KGSL
  reaches about 4,232 MiB in Combo versus roughly 1,081 MiB in Native, then returns
  to about 12/15 MiB on their normal exits; system available memory recovers. This
  supports a larger live Combo GPU footprint, not a demonstrated post-exit leak.
  The owner still sees ghost and moon glitches, reports more visible glitches,
  and perceives a significant speed improvement over earlier builds; this is not
  a matched performance measurement. The 0.1.23 follow-up targets
  optional background GPU shader optimization while preserving the generic cold
  path, Custom behavior, exact rendering and draw order. Implementation, local
  validation and independent review passed; CI and device qualification remain
  separate gates. No memory cure or speedup is established.
<!-- CodexAstraUlt: Replace the earlier comparison-only publication restriction because the owner now authorizes normal repository prereleases; preserve upstream integration as a separate decision. -->
- The owner now authorizes normal prereleases in `RegiRex/uberhar`; their parallel
  work will use a side branch. Continue the existing `uberhar/hybrid-shaders`
  publication workflow with its signing, shader and Android gates. The previous
  comparison branch was `uberhar/codexastra-diag-comparison`. Literal integration
  into divergent upstream `master` is unnecessary for this request and remains
  deferred for separate review; do not overwrite it. Publish only to
  `RegiRex/uberhar`, never the upstream Azahar repository. Recheck live refs and
  version/tag availability before publication.
  Version 0.1.23 passed all build/publication gates and is released. Its limited
  device observations do not qualify sustained speed, memory bounds or correctness.
- After changing shader generator sources, rerun CMake configuration before a
  reused local build: the inherited source-derived shader cache version is computed
  at configure time. Fresh CI configures automatically; never claim cache-version
  invalidation based only on recompiling one generator object in a stale build tree.
- Use the existing isolated checkout in cloud tasks; do not create a worktree unless
  requested. Cloud checks do not simulate handheld performance. Thor Max Vulkan is
  primary; the exact secondary Retroid model remains unconfirmed. GammaOS must
  tolerate unavailable optional diagnostic services.
- The [Nobara/Thor guide](tools/uberhar/device_testing/README.md) and
  [local Codex handoff](tools/uberhar/device_testing/LOCAL_CODEX_HANDOFF.md) support
  device readiness. USB role selection is not the ADB readiness criterion. A
  local agent and USB authorization do not connect this cloud session to the Thor;
  one agent owns device operations and benchmarks remain serialized.

<!-- CodexAstraUlt-2: Owner-approved 0.1.18 attribution and implementation scope, 2026-10-05. -->
- New and changed logical sections, tests, documentation and experimental log comments
  use `CodexAstraUlt-2`; new log markers use `CodexAstraUlt-2 Log Line`. Preserve all
  historical author markers. Machine-readable version data remains comment-free.
- The owner approved 0.1.18 implementation and the gated Android prerelease build:
  correct Combo vertex-input parity, contain shader/pipeline failures, and harden
  logging/recovery. Device performance and Dark Moon correctness remain unverified
  until testing; do not expand renderer coverage or claim a measured speedup from
  host regression results alone.

<!-- AstraEH: Owner-requested continuity rules for this experimental fork. -->

- AstraEH: Owner attribution update (2026-10-03): use `AstraEH` for new
  logical sections and their purpose in the current development context. Preserve
  historical `AstraEH`/`AstraPro` comments and all inherited Azahar authorship; never relabel
  old work. Keep `docs/UBERHAR_CODE_MAP.md` current. Future attribution changes
  follow an explicit owner instruction when product model selection is not
  reliably available; the marker does not assert automatic selector detection.
- Mark each new experimental/debug log call with an adjacent `AstraEH Log Line`
  comment. Bound record counts or reporting frequency; retain error recovery when
  removing diagnostics. Document each feature's counters and their limits.
- Use release.beta.alpha versions. Publish Android ARM64 tests as GitHub
  pre-releases through the existing build, correctness, package and signing gates.
- AstraEH: Standing owner authorization (2026-09-28): publish project source to
  the public `RegiRex/uberhar` repository on `uberhar/hybrid-shaders` and start the
  gated Android prerelease workflow as development progresses. Normally advance
  the work and start a build on each development turn unless the owner says to
  hold off or skip building. A question-only turn can be an exception when no
  build is useful. Always state when a build is skipped and why. This standing
  authorization covers routine project publication without renewed permission.
- Perform a full architectural review every **3–5 alpha builds**, targeting four.
  Read `docs/UBERHAR_REVIEW_CADENCE.md` before planning a release and update it when
  a review is completed. Review sooner after a material correctness regression or
  evidence that the current design cannot meet its goal.
- Reviews must recheck source, device evidence, architectural alternatives,
  correctness constraints, measurable goals and the next implementation order.
  Distinguish measured results from proposals and host tests from device tests.
- AstraEH: Keep the visible progress tracker current at the start of substantial
  work, at meaningful milestone changes and at handoff; name the current version
  and distinguish implemented, building and device-tested work. Maintain the
  owner's `Uberhar_Roadmap.html` review document with milestone gates, trajectory,
  evidence, risks and a ledger separating owner scope requests from proposals.
  Refresh that same document at every full architectural review, retain its change
  history and update it earlier when scope or release status materially changes.
  A roadmap refresh alone does not reset the architecture-review build count.
- Preserve exact rendering and draw order. Missing compilation must not silently
  omit a draw. Do not remove driver workarounds without specific validation.
- Finish source changes and useful local validation, start Actions, then hand off
  the run link. Do not keep a chat turn open just to poll compilation. Do not call
  an APK ready until the publication gates have passed.
- Keep display synchronization and model clarity on the roadmap, after the
  first-playthrough shader architecture is working well enough to assess.
- AstraEH: Owner test-analysis preference (2026-09-28): exclude temporary
  fast-forward and mixed speed-transition intervals from normal-performance
  comparisons unless the owner explicitly requests a speed/headroom test.
  Fast-forward usually skips menus/loading or is accidental; it does not by
  itself prove a loading phase. Derive resolution/settings and scoped cache
  reuse from logs; ask for manual notes only when they add unseen scene context.

<!-- AstraEH: Owner accepted the 0.1.13 review plan and resumed builds on 2026-10-03. -->
- Keep the audit's broader renderer/performance experiments in the deferred ledger
  until at least Dark Moon's graphical issues are corrected and validated on device.
  Crash evidence, confirmed correctness hazards and focused diagnosis remain active.
- Per-game settings are required by 2.0: inherit globals, store explicit title-ID
  overrides, reset to global and expose effective values. Provide the same editor
  from the title long-press menu (beside cache deletion) and from an in-game Uberhar
  settings submenu. This is not a requirement to include the whole feature in 0.1.14.
- AstraEH: Owner feedback (2026-10-04): remove per-launch session-bundle clutter
  from normal log export. Keep current/previous/older text logs primary. Preserve
  meaningful crash evidence separately; ordinary/empty launches are not crash reports.

- AstraEH: Owner portability/overhead requirement (2026-10-04): target stripped-down
  Android distributions including GammaOS. Core gameplay and log retention must not
  require Android exit-history/tombstone services, Google Play services, telemetry
  SDKs or vendor background services. Existing basic Android UI/storage/input APIs
  remain necessary; optional diagnostics must tolerate unavailable services/sensors.
- Keep logging lean: one existing current/previous/older text-log writer, one small
  lifecycle marker and incident-only retained text. No per-launch session bundles,
  continuously duplicated full logs or separate periodic logging worker. Preserve
  actual crash evidence without overwriting it; ordinary launches must not accumulate
  archives. Device compatibility/performance needs testing, not an OS-name assumption.

- AstraEH: Owner clarification (2026-10-04 evening): optional Android-supplied crash
  evidence is accepted to help identify failures. Recover it once on the next launch
  when available; missing services/traces must not affect play or primary logging.
  Save separate dated files under the existing `log/crashes` folder, with no in-app
  crash-report listing or popup. No continuous capture, per-launch bundles or duplicate
  full-log writer. The config-file switch may disable OS capture; retain base text logs.
