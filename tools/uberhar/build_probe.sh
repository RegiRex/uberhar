#!/usr/bin/env bash
# AstraEH: Compile the real generator into a small host-side test executable.
# Header-only dependencies avoid building the emulator; errors still fail the probe.
set -euo pipefail
mkdir -p build/uberhar-probe
python3 tools/uberhar/check_android_keys.py
# CodexAstraLocal: Each .58 contract has one focused executable gate. These
# preserve existing shader/image/publication checks and never access a device.
c++ -std=c++20 -O2 -Isrc tools/uberhar/test_mono_guest.cpp -o build/uberhar-probe/test-mono-guest
build/uberhar-probe/test-mono-guest
c++ -std=c++20 -O2 -Isrc tools/uberhar/test_cpu_clip_reject.cpp -o build/uberhar-probe/test-cpu-clip-reject
build/uberhar-probe/test-cpu-clip-reject
c++ -std=c++20 -O2 -pthread -Isrc tools/uberhar/test_owned_vertex_upload.cpp -o build/uberhar-probe/test-owned-vertex-upload
build/uberhar-probe/test-owned-vertex-upload
c++ -std=c++20 -O2 -pthread -DFMT_HEADER_ONLY -Isrc -Iexternals/fmt/include -Iexternals/boost \
  tools/uberhar/test_vertex_memo.cpp -o build/uberhar-probe/test-vertex-memo
build/uberhar-probe/test-vertex-memo
python3 tools/uberhar/device_testing/test_frame_telemetry_retention.py
python3 tools/uberhar/test_indexed_cpu_output.py --output build/uberhar-probe/indexed-cpu-output
cmake -S tools/uberhar/spirv_pruning -B build/uberhar-probe/spirv-pruning-build -DCMAKE_BUILD_TYPE=Release
cmake --build build/uberhar-probe/spirv-pruning-build --parallel 2
python3 tools/uberhar/test_spirv_pruning.py --output build/uberhar-probe/spirv-pruning-result \
  --sirit-library build/uberhar-probe/spirv-pruning-build/sirit/libsirit.a
# CodexAstraLocal: Exercise actual pass-boundary rules and bounded workload
# accounting before publication; neither fixture contacts a device.
python3 tools/uberhar/test_work_reduction.py --mutants \
  --output "$(mktemp -d build/uberhar-probe/work-reduction-XXXXXX)/run"
python3 tools/uberhar/test_frame_workload_census.py --output build/uberhar-probe/frame-workload-census
# CodexAstraLocal: Alpha UI/native eligibility and sampled worker identity are
# executable release gates; neither performs device work or changes rendering.
cmake -DTEST_OUTPUT="$PWD/build/uberhar-probe/alpha-version" -P tools/uberhar/test_alpha_testing_version.cmake
python3 tools/uberhar/test_gpu_pass_attribution.py --output build/uberhar-probe/gpu-pass-attribution
# CodexAstraUlt-2: Require query-independent pass accounting and conservative log
# interpretation before publication; retain all existing renderer/shader gates.
python3 tools/uberhar/test_pass_counters.py --output build/uberhar-probe/pass-counters
python3 tools/uberhar/test_pass_counter_report.py --output build/uberhar-probe/pass-counter-report
python3 tools/uberhar/test_render_pass_analysis.py
# CodexAstraLocal: Preserve the new installer bounds/transaction failures in CI.
# Crypto-backed reader/finalization controls use the separate pinned-dependency step.
python3 tools/uberhar/test_installer_security.py
python3 tools/uberhar/test_cia_install_transaction.py
# CodexAstraLocal: Driver ownership and optional-cache framing/renewal gate this build.
# CodexAstraLocal: Keep bounded compiler/runtime/provenance evidence after failure.
python3 tools/uberhar/test_android_driver_lifecycle.py --output build/uberhar-probe/android-driver-lifecycle
python3 tools/uberhar/test_optional_cache_lifecycle.py
# CodexAstraLocal: Real temporary-file close/reopen, quota and atomic persistence.
python3 tools/uberhar/test_optional_cache_io.py
# CodexAstraLocal: Compile extracted shader jobs/routes before the larger corpus.
# Changed production bodies must work with every ordinary/static fixture shell;
# compilation failure is a gate failure, never a successful negative control.
# CodexAstraUlt: Execute the real queued compiler jobs with frozen optional/required inputs.
python3 tools/uberhar/test_shader_compile_policy.py
# CodexAstraLocal: Execute actual optional-worker completion/failure controls and
# extracted CPU-fragment selection/binding, including deliberately broken routes.
# GPU image/transport execution remains a separate mandatory shader-workflow gate.
python3 tools/uberhar/test_optional_fragment_worker.py
python3 tools/uberhar/test_ready_cpu_fragments.py --mutants
# CodexAstraLocal: Preserve both legacy populations, then qualify the additional
# static-TEV tier's exact keys, reserved budgets, promotion and shared worker lane.
# Actual generated pixels remain a separate shader-workflow requirement.
python3 tools/uberhar/test_optional_fragment_worker.py --static-tev
python3 tools/uberhar/test_ready_cpu_fragments.py --static-tev --mutants
# CodexAstraLocal: Passive memory parser/schedule controls use a fake client and
# clock only; this host gate never contacts ADB or invents bandwidth readings.
python3 tools/uberhar/device_testing/test_memory_probe.py
# CodexAstraLocal: Exercise alpha/beta release classification with the real shell
# block and a local gh substitute; this gate performs no repository publication.
python3 tools/uberhar/test_release_publication.py
# AstraPro: A deferred GPU attempt must not erase an unuploaded vertex uniform block.
python3 tools/uberhar/test_uniform_retry.py
# AstraPro: Preserve current/old/older logs under restarts and filesystem faults.
c++ -std=c++20 -O2 -Isrc tools/uberhar/test_log_retention.cpp \
  -o build/uberhar-probe/test-log-retention
build/uberhar-probe/test-log-retention
# AstraEH: Exercise the actual file writer, including a terminated helper and full storage.
python3 tools/uberhar/test_session_backend.py
# AstraEH: The existing log worker owns idle flushing; no Android timer is required.
c++ -std=c++20 -O2 -pthread -Isrc tools/uberhar/test_log_queue.cpp \
  -o build/uberhar-probe/test-log-queue
build/uberhar-probe/test-log-queue

# AstraEH: Catch incorrect family merges before exercising the numerical shader corpus.
c++ -std=c++20 -O2 -DFMT_HEADER_ONLY -DXXH_INLINE_ALL \
  -Isrc -Isrc/common -Iexternals/fmt/include -Iexternals/boost \
  -Iexternals/xxHash -Iexternals/nihstro/include \
  tools/uberhar/test_tev_family.cpp \
  src/video_core/shader/generator/glsl_fs_shader_gen.cpp \
  src/video_core/shader/generator/pica_fs_config.cpp \
  -o build/uberhar-probe/test-tev-family
build/uberhar-probe/test-tev-family
c++ -std=c++20 -O2 -DFMT_HEADER_ONLY -DXXH_INLINE_ALL \
  -Isrc -Isrc/common -Iexternals/fmt/include -Iexternals/boost \
  -Iexternals/xxHash -Iexternals/nihstro/include \
  tools/uberhar/shader_probe.cpp \
  src/video_core/shader/generator/glsl_fs_shader_gen.cpp \
  src/video_core/shader/generator/pica_fs_config.cpp \
  -o build/uberhar-probe/shader-probe
build/uberhar-probe/shader-probe build/uberhar-probe/cases
# AstraEH: Compile the production runtime-key/policy code with pinned Vulkan headers.
# Do not add -Isrc/common here: it would shadow the C library's assert.h in Vulkan-Hpp.
c++ -std=c++20 -O2 -DFMT_HEADER_ONLY -DXXH_INLINE_ALL \
  -Isrc -Iexternals/fmt/include -Iexternals/boost -Iexternals/xxHash \
  -Iexternals/nihstro/include -Iexternals/vulkan-headers/include \
  tools/uberhar/test_pipeline_keys.cpp -o build/uberhar-probe/test-pipeline-keys
build/uberhar-probe/test-pipeline-keys
c++ -std=c++20 -O2 -pthread -DFMT_HEADER_ONLY -Isrc -Iexternals/fmt/include \
  tools/uberhar/test_pipeline_policy.cpp -o build/uberhar-probe/test-pipeline-policy
timeout 30s build/uberhar-probe/test-pipeline-policy
# CodexAstraUlt-2: Failed compiler jobs and canceled GPU submissions must wake every owner.
c++ -std=c++20 -O2 -pthread -Isrc tools/uberhar/test_shader_failure.cpp \
  -o build/uberhar-probe/test-shader-failure
timeout 30s build/uberhar-probe/test-shader-failure
# CodexAstraLocal: Bound diagnostic capture windows/copies and distinguish actual
# recorded/accepted/completed classification with supplied host sequences.
c++ -std=c++20 -O2 -pthread -Isrc tools/uberhar/test_vertex_capture_policy.cpp \
  -o build/uberhar-probe/test-vertex-capture-policy
timeout 30s build/uberhar-probe/test-vertex-capture-policy
# CodexAstraLocal: Compile the real finite capture owner against modeled IO and
# independently read its artifacts; replay synthetic input through production CPU.
python3 tools/uberhar/test_vertex_capture.py
python3 tools/uberhar/test_vertex_capture_replay.py
# CodexAstraLocal: Real worker release, completed GPU use and fixed ownership
# must all permit reuse; intended broken lifetime/admission policies fail closed.
python3 tools/uberhar/test_adaptive_cpu_cache.py --mutants
# CodexAstraLocal: Actual compute admission/report hooks must preserve exact
# interval counts, final flushes and bounded diagnostics without changing draws.
# CodexAstraLocal: Retain the current-format depth-write regression as a
# compiled semantic negative control, alongside the existing census controls.
python3 tools/uberhar/test_compute_census.py --mutants
# CodexAstraLocal: Exercise CPU Software framebuffer capture and production
# sampling through the same cases as native tests before publishing Android.
python3 tools/uberhar/test_software_renderer.py
# CodexAstraLocal: Prove new masked/endpoint admission with original CPU vertices
# and immutable command capture; shader CI separately executes the pixel fixtures.
python3 tools/uberhar/test_compute_rect_pixels.py
# CodexAstraUlt-2: Terminal readback errors must leave noexcept cleanup safely.
python3 tools/uberhar/test_download_recovery.py
# CodexAstraUlt: Verify real resource reuse/failed-allocation cleanup and event-only memory counters.
python3 tools/uberhar/test_resource_pool_reuse.py
python3 tools/uberhar/test_stream_buffer_ownership.py
# CodexAstraLocal: A CPU upload wait must precede final pass/pipeline setup,
# while Commit retains the final draw tick. Recording controls require both
# late-Map and early-Commit defects to fail; this is not Vulkan/pixel execution.
python3 tools/uberhar/test_vulkan_stream_order.py
# CodexAstraLocal: Cached UBO/LUT consumers extend allocation lifetime even
# without a dirty upload. Exercise actual ring/refresh and draw-enqueue bodies;
# the separate Vulkan step checks distinct GPU payloads with real fences.
python3 tools/uberhar/test_cached_buffer_lifetime.py
python3 tools/uberhar/test_cached_buffer_draw_use.py
# FableAi: A VBlank with no new guest image presents nothing and never waits for the GPU;
# the sixth unchanged VBlank, a screenshot and both windows still present. The places in
# gpu.cpp that mark an image as changed are not covered here.
python3 tools/uberhar/test_present_changed_frames.py --mutants
# CodexAstraLocal: Deferred no-target returns retain original complete hardware
# bytes and ordered concatenation; this host gate performs no Vulkan/device work.
python3 tools/uberhar/test_deferred_vertex_retention.py
# CodexAstraLocal: Actual coherent lease/ring methods reject stale reservations,
# early retirement and duplicate publication under controlled driver endpoints.
python3 tools/uberhar/test_deferred_upload.py
c++ -std=c++20 -O2 -pthread -Isrc tools/uberhar/test_memory_diagnostics.cpp \
  -o build/uberhar-probe/test-memory-diagnostics
timeout 30s build/uberhar-probe/test-memory-diagnostics
# AstraEH: Real primitive assembly must match native topology and leave no bridge tail.
c++ -std=c++20 -O2 -DFMT_HEADER_ONLY -Isrc -Iexternals/fmt/include -Iexternals/boost \
  tools/uberhar/test_bridge_assembly.cpp src/video_core/pica/primitive_assembly.cpp \
  -o build/uberhar-probe/test-bridge-assembly
build/uberhar-probe/test-bridge-assembly
c++ -std=c++20 -O2 -pthread -Isrc tools/uberhar/test_wait_diagnostics.cpp \
  -o build/uberhar-probe/test-wait-diagnostics
timeout 30s build/uberhar-probe/test-wait-diagnostics
# AstraEH: Emit complete shaders and production transports for offscreen rendering checks.
c++ -std=c++20 -O2 -DFMT_HEADER_ONLY -DXXH_INLINE_ALL \
  -Isrc -Iexternals/fmt/include -Iexternals/boost -Iexternals/xxHash -Iexternals/nihstro/include \
  tools/uberhar/fragment_state_probe.cpp \
  src/video_core/shader/generator/glsl_fs_shader_gen.cpp \
  src/video_core/shader/generator/pica_fs_config.cpp \
  -o build/uberhar-probe/fragment-state-probe
build/uberhar-probe/fragment-state-probe build/uberhar-probe/fragment-state

# CodexAstraLocal: Emit the portable static-TEV plan/family/CPU corpus and run
# ownership controls; its separate mandatory workflow step executes the pixels.
python3 tools/uberhar/test_static_tev_generator.py

# AstraEH: Profile/compute admission gates exercise the same code compiled into Android.
c++ -std=c++20 -O2 -DFMT_HEADER_ONLY -Isrc -Iexternals/fmt/include -Iexternals/boost \
  tools/uberhar/test_compute_rect.cpp -o build/uberhar-probe/test-compute-rect
build/uberhar-probe/test-compute-rect
# Generate native setting keys without configuring the full emulator.
mkdir -p build/uberhar-profile-source/common
cp src/common/setting_keys.h.in build/uberhar-profile-source/common/setting_keys.h.in
python3 - <<'INNER'
from pathlib import Path
root = Path.cwd()
Path("build/uberhar-profile-source/CMakeLists.txt").write_text(
    'cmake_minimum_required(VERSION 3.22)\nproject(UberharProfile NONE)\n'
    f'include("{root}/CMakeModules/GenerateSettingKeys.cmake")\n')
INNER
cmake -S build/uberhar-profile-source -B build/uberhar-profile
c++ -std=c++20 -O2 -DENABLE_VULKAN -DFMT_HEADER_ONLY -Isrc -Ibuild/uberhar-profile \
  -Iexternals/fmt/include -Iexternals/boost tools/uberhar/test_graphics_profile.cpp \
  -o build/uberhar-probe/test-graphics-profile
build/uberhar-probe/test-graphics-profile
# CodexAstraLocal: Keep Android title/testing inheritance isolated from saved global preferences.
python3 tools/uberhar/test_android_settings_layers.py
# CodexAstraUlt: Execute production route control with the generated setting keys.
python3 tools/uberhar/test_combo_generic_route.py
# CodexAstraUlt: Reproduce triangle quaternion parity using the real CPU submission
# and generated vertex program; the shader job also executes the emitted GPU cases.
python3 tools/uberhar/test_gpu_quaternion_parity.py
# CodexAstraUlt: The wider Vulkan fetch must retain CPU defaults before guest code.
python3 tools/uberhar/test_gpu_attribute_padding.py
# CodexAstraLocal: Never-written consumed output W must retain the complete CPU
# batch before GPU reads/uploads; also exercise real output lifetime and mapping.
python3 tools/uberhar/test_gpu_output_guard.py
# CodexAstraLocal: Exercise actual JIT and production-generated ordered dots;
# shader CI separately verifies mixed depth coverage and both SPIR-V policies.
python3 tools/uberhar/test_gpu_dot_depth.py
# CodexAstraLocal: Execute real draw-local dispatch, FIFO/state carry and the
# extracted diagnostic call sites with profiler disabled and enabled.
python3 tools/uberhar/test_shader_draw_context.py
# CodexAstraLocal: Joined workers preserve controls/lifetimes; full ordered batches
# and actual interpreter/JIT differential mutants gate parallel shader admission.
c++ -std=c++20 -O2 -pthread -frounding-math -Isrc tools/uberhar/test_parallel_work.cpp \
  -o build/uberhar-probe/test-parallel-work
timeout 45s build/uberhar-probe/test-parallel-work
c++ -std=c++20 -O2 -pthread -DFMT_HEADER_ONLY -Isrc -Iexternals/fmt/include \
  -Iexternals/boost tools/uberhar/test_parallel_batch.cpp \
  src/video_core/pica/primitive_assembly.cpp -o build/uberhar-probe/test-parallel-batch
timeout 60s build/uberhar-probe/test-parallel-batch
# CodexAstraLocal: Execute actual sleeping transport/lifetime controls and exact
# serialized assembly, including callback throws and deliberately broken paths.
python3 tools/uberhar/test_parallel_work_transport.py
python3 tools/uberhar/test_parallel_assembly.py
# CodexAstraLocal: Actual reserved CPU appends may overlap completed shader grains;
# later failure must restore full assembly/output before the pool is reused.
python3 tools/uberhar/test_cpu_prefix.py --output build/uberhar-probe/cpu-prefix
# CodexAstraLocal: Actual upload codecs must preserve bytes and orientation when
# large immutable tiles are shared across the bounded CPU worker pool.
python3 tools/uberhar/test_parallel_texture.py --output build/uberhar-probe/parallel-texture
python3 tools/uberhar/test_parallel_vertex.py --mutants
# CodexAstraLocal: Exact source identity must survive uploads, cache collisions,
# descriptor/entry/uniform/output changes and serialized guest-state restoration.
python3 tools/uberhar/test_parallel_cache.py --mutants
# CodexAstraLocal: Execute deliberately colliding source keys through the real
# JIT, including live-setup reuse, before trusting a compiled independence proof.
python3 tools/uberhar/test_shader_jit_identity.py --mutants
# CodexAstraLocal: Queued shaders retain exact immutable code after setup/cache
# destruction; six broken ownership/identity paths must fail explicitly.
python3 tools/uberhar/test_shader_jit_lease.py
# CodexAstraLocal: Whole-draw queues own inputs and make independent progress;
# synthetic JIT/FIFO/assembly/work-floor controls guard order and terminal failure.
python3 tools/uberhar/test_cpu_draw_queue.py
# CodexAstraLocal: Same-draw reuse must preserve invalid-index/setup ordering
# and reload input memory after an asynchronous refusal and reconciliation.
python3 tools/uberhar/test_vertex_preparation.py
# CodexAstraLocal: Actual DSP/RPC ownership and pending async-job lifetimes must
# refuse parallel guest-memory reads; configured settings alone cannot admit them.
python3 tools/uberhar/test_parallel_memory.py --mutants

# AstraEH: Exact CPU cache/stack behavior and safe generic-module reuse gate the next build.
c++ -std=c++20 -O2 -Isrc -Iexternals/boost tools/uberhar/test_vertex_runtime.cpp \
  -o build/uberhar-probe/test-vertex-runtime
build/uberhar-probe/test-vertex-runtime
# AstraEH: Prepared native transport and final-vertex reuse must be bitwise identical
# to the inherited output path and retain FIFO, winding and cross-draw assembly.
c++ -std=c++20 -O2 -DFMT_HEADER_ONLY -Isrc -Iexternals/fmt/include -Iexternals/boost \
  tools/uberhar/test_vertex_output.cpp src/video_core/pica/output_vertex.cpp \
  src/video_core/pica/shader_unit.cpp src/video_core/pica/primitive_assembly.cpp \
  -o build/uberhar-probe/test-vertex-output
build/uberhar-probe/test-vertex-output
# CodexAstraLocal: Finite CPU observation must preserve the complete FIFO/carry
# and assembler path under clock/phase failures; strict reports cannot invent time.
python3 tools/uberhar/test_vertex_timing.py
python3 tools/uberhar/test_vertex_timing_reader.py
c++ -std=c++20 -O2 -DXXH_INLINE_ALL -Isrc -Iexternals/xxHash \
  tools/uberhar/test_spirv_cache.cpp -o build/uberhar-probe/test-spirv-cache
build/uberhar-probe/test-spirv-cache

# AstraEH: Check actual interpreter execution, not only its stack container.
c++ -std=c++20 -O2 -DMICROPROFILE_ENABLED=0 -DFMT_HEADER_ONLY -DXXH_INLINE_ALL \
  -Isrc -Iexternals/fmt/include -Iexternals/boost -Iexternals/xxHash \
  -Iexternals/nihstro/include -Iexternals/microprofile \
  tools/uberhar/test_vertex_interpreter.cpp src/video_core/shader/shader_interpreter.cpp \
  src/video_core/pica/shader_setup.cpp src/video_core/pica/shader_unit.cpp \
  -o build/uberhar-probe/test-vertex-interpreter
timeout 30s build/uberhar-probe/test-vertex-interpreter

# AstraEH: Run accounting must exclude explicit pauses and survive clock/state discontinuities.
c++ -std=c++20 -O2 -Isrc tools/uberhar/test_frame_diagnostics.cpp \
  -o build/uberhar-probe/test-frame-diagnostics
build/uberhar-probe/test-frame-diagnostics

# CodexAstraLocal: Exact one-second sections preserve legacy totals and bounded delivery.
c++ -std=c++20 -O2 -pthread -DFMT_HEADER_ONLY -Isrc -Iexternals/fmt/include \
  tools/uberhar/test_frame_telemetry.cpp -o build/uberhar-probe/test-frame-telemetry
build/uberhar-probe/test-frame-telemetry > build/uberhar-probe/frame-telemetry.jsonl
python3 -c 'import json; from pathlib import Path; rows=[json.loads(x) for x in Path("build/uberhar-probe/frame-telemetry.jsonl").read_text().splitlines()]; assert len(rows)==2 and rows[1]["kind"]=="final"'

# AstraEH: Phase evidence never hides a gameplay stall or treats streaming as confirmed loading.
c++ -std=c++20 -O2 -pthread -Isrc tools/uberhar/test_activity.cpp \
  -o build/uberhar-probe/test-activity
build/uberhar-probe/test-activity

# AstraEH: Startup cache evidence must distinguish empty files from unverified reuse.
c++ -std=c++20 -O2 -Isrc tools/uberhar/test_cache_diagnostics.cpp \
  -o build/uberhar-probe/test-cache-diagnostics
build/uberhar-probe/test-cache-diagnostics

# AstraEH: Exact preparation/census reuse must survive collision, eviction and title/profile changes.
c++ -std=c++20 -O2 -DFMT_HEADER_ONLY -DXXH_INLINE_ALL \
  -Isrc -Iexternals/fmt/include -Iexternals/boost -Iexternals/xxHash \
  -Iexternals/nihstro/include -Iexternals/vulkan-headers/include \
  tools/uberhar/test_tev_preparation.cpp \
  src/video_core/shader/generator/glsl_fs_shader_gen.cpp \
  src/video_core/shader/generator/pica_fs_config.cpp \
  -o build/uberhar-probe/test-tev-preparation
build/uberhar-probe/test-tev-preparation

# AstraEH: Suppress uploads only when ordered command state retains every required ABI byte.
c++ -std=c++20 -O2 -DFMT_HEADER_ONLY -Isrc -Iexternals/fmt/include \
  -Iexternals/boost -Iexternals/xxHash -Iexternals/nihstro/include \
  tools/uberhar/test_push_constants.cpp -o build/uberhar-probe/test-push-constants
build/uberhar-probe/test-push-constants

# AstraEH: Fused input must preserve exact scalar conversion/register semantics and safe fallback.
c++ -std=c++20 -O2 -DFMT_HEADER_ONLY -Isrc -Iexternals/fmt/include -Iexternals/boost \
  tools/uberhar/test_vertex_input.cpp src/video_core/pica/shader_unit.cpp \
  -o build/uberhar-probe/test-vertex-input
build/uberhar-probe/test-vertex-input
# CodexAstraLocal: Complete recipes must preserve real legacy input decoding,
# interpreter/JIT carry, FIFO/output/assembly and exact once-per-draw usage counts.
# This synthetic gate requires both semantic and actual-source failing controls.
python3 tools/uberhar/test_vertex_input_recipes.py --mutants
# CodexAstraLocal: Packed register reads must preserve inherited loader layouts
# and live input bytes, including defaults, padding and malformed component counts.
python3 tools/uberhar/test_vertex_register_decode.py

# AstraPro: Optional GPU eligibility, real winding/assembly and framebuffer ownership must be exact.
c++ -std=c++20 -O2 -DFMT_HEADER_ONLY -DXXH_INLINE_ALL \
  -Isrc -Iexternals/fmt/include -Iexternals/boost -Iexternals/xxHash \
  -Iexternals/vulkan-headers/include tools/uberhar/test_ready_gpu_vertices.cpp \
  src/video_core/pica/primitive_assembly.cpp -o build/uberhar-probe/test-ready-gpu-vertices
build/uberhar-probe/test-ready-gpu-vertices

# AstraPro: Optional specialization must be bounded and cannot alias configs by hash.
c++ -std=c++20 -O2 -DFMT_HEADER_ONLY -DXXH_INLINE_ALL \
  -Isrc -Iexternals/fmt/include -Iexternals/boost -Iexternals/xxHash \
  -Iexternals/nihstro/include tools/uberhar/test_fragment_promotion.cpp \
  src/video_core/shader/generator/pica_fs_config.cpp \
  -o build/uberhar-probe/test-fragment-promotion
build/uberhar-probe/test-fragment-promotion

# AstraPro: Bound fixed GPU uploads and reuse only immutable Native mapping plans.
python3 tools/uberhar/test_fixed_attribute_reserve.py
# CodexAstraUlt-2: Compare real Native/GPU input packing and quarantine zero-stride promotion.
python3 tools/uberhar/test_gpu_input_parity.py
# CodexAstraUlt: Exercise production APT responses and bounded repeated-warning delivery.
python3 tools/uberhar/test_applet_utility_logs.py
c++ -std=c++20 -O2 -DFMT_HEADER_ONLY -Isrc -Iexternals/fmt/include -Iexternals/boost \
  tools/uberhar/test_vertex_plan_cache.cpp src/video_core/pica/output_vertex.cpp \
  src/video_core/pica/shader_unit.cpp src/video_core/pica/primitive_assembly.cpp \
  -o build/uberhar-probe/test-vertex-plan-cache
build/uberhar-probe/test-vertex-plan-cache
