// Copyright 2024-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

#include "common/assert.h"
#include "common/logging/log.h"
#include "common/uberhar_test_profile.h" // CodexAstraLocal: Bound diagnostics to Native/Combo.
#include "video_core/rasterizer_cache/pixel_format.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h" // CodexAstraLocal: Fulfilled worker binding.
#include "video_core/renderer_vulkan/vk_render_manager.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_texture_runtime.h"
#include <fmt/ranges.h> // CodexAstraUlt-2: Format fixed arrays only at bounded report boundaries.

namespace Vulkan {

constexpr u32 MinDrawsToFlush = 20;

using VideoCore::PixelFormat;
using VideoCore::SurfaceType;

RenderManager::RenderManager(const Instance& instance, Scheduler& scheduler)
    : instance{instance}, scheduler{scheduler} {
    // CodexAstraLocal: Freeze experiments with the renderer, independently of
    // the optional GPU observer. An OFF observer allocates no query pool.
    const bool uberhar = Settings::IsUberharTestProfile(Settings::values.uberhar_test_mode.GetValue());
    reuse_contained_pass = uberhar && Settings::values.uberhar_reuse_contained_pass.GetValue();
    // CodexAstraUlt-2 TEST-ONLY LOG: The diagnostic APK always counts Native/Combo
    // work, even with GPU queries disabled. No timestamp resource is required.
    // A process-local stream distinguishes renderer recreation within one title.
    static std::atomic<u64> next_counter_stream{1};
    counter_enabled = uberhar;
    counter_stream = next_counter_stream.fetch_add(1, std::memory_order_relaxed);
    // CodexAstraLocal TEST-ONLY LOG: Query capability is explicit; no timing
    // failure may disable valid graphics. Remove after pass costs are qualified.
    diagnostics_enabled = uberhar && Settings::values.uberhar_gpu_observer.GetValue();
    LOG_INFO(Render_Vulkan, "Uberhar pass controls: containment={} gpu_observer_requested={} "
             "turnip_flush_requested={} effective_pass_flush={}", reuse_contained_pass,
             diagnostics_enabled, Settings::values.turnip_pass_end_flush.GetValue(), ShouldFlushPass());
    if (!diagnostics_enabled) return;
    try {
    diagnostic_next_report = std::chrono::steady_clock::now() + std::chrono::seconds{5};
    const auto physical = instance.GetPhysicalDevice();
    const auto family = physical.getQueueFamilyProperties()[instance.GetGraphicsQueueFamilyIndex()];
    const auto limits = physical.getProperties().limits;
    if (family.timestampValidBits && limits.timestampComputeAndGraphics) {
        diagnostic_period = limits.timestampPeriod;
        diagnostic_mask = family.timestampValidBits >= 64 ? ~u64{}
            : (u64{1} << family.timestampValidBits) - 1;
        try {
            diagnostic_queries = instance.GetDevice().createQueryPoolUnique(
                {.queryType = vk::QueryType::eTimestamp, .queryCount = 32});
        } catch (const std::exception& error) {
            ++diagnostic_errors;
            LOG_WARNING(Render_Vulkan, "Uberhar pass timing unavailable: {}", error.what());
        }
    }
    LOG_INFO(Render_Vulkan,
        "Uberhar GPU pass timing: schema=2 enabled={} slots=16 stride=257 max_samples_per_frame=4 "
        "wait=false turnip_flush_requested={} effective_pass_flush={}",
        bool(diagnostic_queries), Settings::values.turnip_pass_end_flush.GetValue(), ShouldFlushPass());
    } catch (...) {
        // CodexAstraLocal: Capability lookup, allocation and optional logging
        // are all nonfatal observers. No commands use the pool at construction.
        diagnostic_queries.reset();
        ++diagnostic_errors;
    }
}

// CodexAstraLocal: RendererVulkan drains commands/device before member teardown;
// queries remain alive through the final poll and add no destruction-time wait.
RenderManager::~RenderManager() { PollDiagnostics(true); }

// CodexAstraUlt-2: Identity is sampled at the same owner boundary as counts.
// A reset or changed session cannot silently become a negative frame denominator.
void RenderManager::UpdatePassCounterIdentity(u64 game_submissions, u64 command_lists,
                                             u64 session, u64 title_id) noexcept {
    if (counter_identity_set && (session != counter_session || title_id != counter_title ||
        game_submissions < counter_submissions || command_lists < counter_command_lists)) {
        ++counter_discontinuities;
    }
    counter_identity_set = true;
    counter_session = session;
    counter_title = title_id;
    counter_submissions = game_submissions;
    counter_command_lists = command_lists;
}

// CodexAstraUlt-2 TEST-ONLY LOG: Complete callback intervals are independent of
// display FPS and optional workload-census delivery. Remove after qualification.
void RenderManager::FinishPassFrame(u64 game_submissions, u64 command_lists, u64 session,
                                    u64 title_id) noexcept {
    if (!counter_enabled || counter_finalized) return;
    UpdatePassCounterIdentity(game_submissions, command_lists, session, title_id);
    pass_counters.FinishFrame();
    // CodexAstraUlt-2: Final-tail identities may advance without another callback;
    // retain the exact denominators paired with the completed histogram boundary.
    counter_callback_submissions = game_submissions;
    counter_callback_command_lists = command_lists;
    // CodexAstraUlt-2: At most one clock lookup per sixteen callbacks, plus the
    // first/final report; no extra worker/GPU drain or rendering boundary.
    if (pass_counters.Callback() == 1 ||
        ((pass_counters.Callback() & 15) == 0 &&
         std::chrono::steady_clock::now() >= counter_next_report)) {
        ReportPassCounters(false);
    }
}

// CodexAstraUlt-2 TEST-ONLY LOG: Teardown reports its incomplete tail separately,
// without inventing a callback or requiring another wait. Remove on qualification.
void RenderManager::FinalizePassCounters(u64 game_submissions, u64 command_lists, u64 session,
                                         u64 title_id) noexcept {
    if (!counter_enabled || counter_finalized) return;
    UpdatePassCounterIdentity(game_submissions, command_lists, session, title_id);
    ReportPassCounters(true);
    counter_finalized = true;
}

void RenderManager::ReportPassCounters(bool final) noexcept {
    const auto now = std::chrono::steady_clock::now();
    counter_next_report = now + std::chrono::seconds{5};
    ++counter_sequence;
    try {
        const auto& total = pass_counters.Total();
        const auto& frames = pass_counters.Frames();
        const auto& window = pass_counters.Window();
        const auto tail = pass_counters.TailStarts();
        const auto wall_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
            now.time_since_epoch()).count();
        // CodexAstraUlt-2 TEST-ONLY LOG: Optional bounded delivery never blocks
        // on queue capacity. Sequence gaps expose omissions; cumulative counters
        // and histograms permit later interval recovery. Pixels are started area,
        // not shaded fragments or measured bandwidth. Retire on qualification.
        LOG_INFO_DIAGNOSTIC(Render_Vulkan,
            "Uberhar render passes: schema=1 stream={} session={} title={:016X} seq={} final={} "
            "callback={} command_lists={} top_swaps={} callback_command_lists={} callback_top_swaps={} "
            "wall_ns={} discontinuities={} "
            "starts=[{}] ends=[{}] draws=[{}] pixels=[{}] compute=[{}] end_reasons=[{}] "
            "changes=[{}] reuse=[{}] transitions=[{}] anomalies=[{}] "
            "complete_callbacks={} histogram=[{}] window_callbacks={} window_min={} window_max={} "
            "window_hist=[{}] startup_starts=[{}] tail_starts=[{}] tail_work={} active={} "
            "scope=queued_commands frame_scope=rasterizer_callback",
            counter_stream, counter_session, counter_title, counter_sequence, static_cast<int>(final),
            pass_counters.Callback(), counter_command_lists, counter_submissions,
            counter_callback_command_lists, counter_callback_submissions, wall_ns,
            counter_discontinuities, fmt::join(total.starts, ","), fmt::join(total.ends, ","),
            fmt::join(total.draws, ","), fmt::join(total.pixels, ","), fmt::join(total.compute, ","),
            fmt::join(total.end_reasons, ","), fmt::join(total.changes, ","), fmt::join(total.reuse, ","),
            fmt::join(total.transitions, ","), fmt::join(total.anomalies, ","), frames.callbacks,
            fmt::join(frames.histogram, ","), window.callbacks, window.min, window.max,
            fmt::join(window.histogram, ","), fmt::join(pass_counters.StartupStarts(), ","),
            fmt::join(tail, ","), static_cast<int>(pass_counters.TailWork()), pass_counters.Active());
    } catch (...) {
        // CodexAstraUlt-2: A failed optional format/write attempt leaves a sequence
        // gap and cumulative evidence intact; it must never interrupt rendering.
    }
    pass_counters.ResetWindow();
}

bool RenderManager::ShouldFlushPass() const {
    // CodexAstraLocal: Isolate only the existing pass-end policy on Mesa Turnip.
    // Keep proprietary-driver defaults, threshold and asynchronous Flush intact.
    return instance.ShouldFlush() ||
        (instance.GetDriverID() == vk::DriverId::eMesaTurnip &&
         Settings::values.turnip_pass_end_flush.GetValue());
}

void RenderManager::BeginDiagnosticPass(const RenderPass& info, bool framebuffer_pass) {
    if (!diagnostics_enabled) return;
    ++diagnostic_passes;
    diagnostic_clears += info.do_clear != 0;
    if (!diagnostic_queries || diagnostic_errors || diagnostic_frame_samples >= 4 ||
        diagnostic_passes % 257 != 1) return;
    for (u32 i = 0; i < diagnostic_samples.size(); ++i) {
        auto& sample = diagnostic_samples[i];
        if (sample.pending) continue;
        // CodexAstraLocal: A free slot has no outstanding worker/GPU user. Reset
        // publication before queueing the new immutable owner/pass identity.
        diagnostic_published[i].store(false, std::memory_order_relaxed);
        sample = {};
        sample.pixels = u64{info.render_area.extent.width} * info.render_area.extent.height;
        sample.pending = true;
        sample.clear = info.do_clear != 0;
        sample.framebuffer_pass = framebuffer_pass;
        sample.pass_id = diagnostic_passes;
        sample.frame_begin = diagnostic_frame;
        diagnostic_active = static_cast<int>(i);
        ++diagnostic_frame_samples;
        // CodexAstraLocal: EndRendering already closed the previous pass. Query
        // reset/start precede the new pass, without changing render boundaries.
        scheduler.Record([pool = *diagnostic_queries, i](vk::CommandBuffer cmdbuf) {
            cmdbuf.resetQueryPool(pool, i * 2, 2);
            cmdbuf.writeTimestamp(vk::PipelineStageFlagBits::eTopOfPipe, pool, i * 2);
        });
        return;
    }
    ++diagnostic_full;
}

void RenderManager::EndDiagnosticPass() {
    if (diagnostic_active < 0) return;
    const auto i = static_cast<u32>(diagnostic_active);
    scheduler.Record([this, pool = *diagnostic_queries, i](vk::CommandBuffer cmdbuf) {
        cmdbuf.writeTimestamp(vk::PipelineStageFlagBits::eBottomOfPipe, pool, i * 2 + 1);
        // CodexAstraLocal: All post-draw observers precede this command. Host
        // readers acquire publication AND require completed tick/available queries.
        diagnostic_published[i].store(true, std::memory_order_release);
    });
    // CodexAstraLocal: Stamp the final recording tick, after the pass/barrier;
    // only a completed pair can be polled or reused across command buffers.
    diagnostic_samples[i].tick = scheduler.CurrentTick();
    diagnostic_samples[i].ended = true;
    diagnostic_samples[i].frame_end = diagnostic_frame;
    diagnostic_active = -1;
}

// CodexAstraLocal TEST-ONLY LOG: Only sampled draws queue this bounded observer.
// No clocks, Vulkan work or resource owner survive the pass; remove with timing.
void RenderManager::RecordDiagnosticDraw(const PipelineCache& pipelines, u32 color_addr,
                                        u32 depth_addr) {
    if (diagnostic_active < 0) return;
    const auto i = static_cast<u32>(diagnostic_active);
    scheduler.Record([this, &pipelines, i, frame = diagnostic_frame, color_addr, depth_addr]
                     (vk::CommandBuffer) {
        auto& draw = diagnostic_samples[i].attribution;
        const auto* selected = pipelines.GetBoundDiagnosticPipeline();
        const u64 pipeline = selected ? selected->Key() : 0;
        const auto shaders = selected ? selected->ExecutionShaders() : std::array<u64, 3>{};
        const std::array<u32, 2> target{color_addr, depth_addr};
        if (!draw.draws) {
            draw.first_frame = frame;
            draw.first_pipeline = pipeline;
            draw.first_shaders = shaders;
            draw.first_target = target;
        } else {
            draw.pipeline_changes += draw.last_pipeline != pipeline;
            draw.shader_changes += draw.last_shaders != shaders;
            draw.target_changes += draw.last_target != target;
        }
        ++draw.draws;
        draw.unattributed += selected == nullptr;
        draw.last_frame = frame;
        draw.last_pipeline = pipeline;
        draw.last_shaders = shaders;
        draw.last_target = target;
    });
}

void RenderManager::PollDiagnostics(bool final) noexcept {
    // CodexAstraLocal TEST-ONLY LOG: Mechanism coverage remains visible with GPU
    // queries OFF; check a clock only every64 frame callbacks. Remove on qualification.
    if (final || (++mechanism_frames & 63) == 0) {
        try {
            const auto now = std::chrono::steady_clock::now();
            if (final || now >= mechanism_next_report) {
                LOG_INFO(Render_Vulkan,
                    "Uberhar pass reuse: enabled={} accepted={} refused={} submission_boundaries={} "
                    "gpu_timing_measured={} final={}", reuse_contained_pass, contained_pass_reuses,
                    containment_refusals, containment_submission_boundaries, bool(diagnostic_queries), final);
                // CodexAstraLocal TEST-ONLY LOG: These are next-pass areas, not
                // avoided draws or measured bandwidth. Remove after qualification.
                LOG_INFO(Render_Vulkan,
                    "Uberhar pass union: candidates={} incompatible={} submission_refused={} "
                    "decisions=[{},{},{},{},{},{}] requested_pixels={} started_pixels={} final={}",
                    union_candidates, union_incompatible, union_submission_refusals,
                    union_decisions[0], union_decisions[1], union_decisions[2], union_decisions[3],
                    union_decisions[4], union_decisions[5], union_requested_pixels, union_started_pixels, final);
                mechanism_next_report = now + std::chrono::seconds{5};
            }
        } catch (...) {}
    }
    if (!diagnostics_enabled) return;
    diagnostic_frame_samples = 0;
    // CodexAstraLocal: Ordinal of the existing rasterizer TickFrame boundary;
    // it is not a guest command-list ID or proof of a complete presented frame.
    if (!final) ++diagnostic_frame;
    try {
        if (diagnostic_queries && !diagnostic_errors) {
            for (u32 i = 0; i < diagnostic_samples.size(); ++i) {
                auto& sample = diagnostic_samples[i];
                if (!sample.pending || !sample.ended || !scheduler.IsFree(sample.tick) ||
                    !diagnostic_published[i].load(std::memory_order_acquire)) continue;
                std::array<u64, 4> values{};
                const auto result = instance.GetDevice().getQueryPoolResults(
                    *diagnostic_queries, i * 2, 2, sizeof(values), values.data(), sizeof(u64) * 2,
                    vk::QueryResultFlagBits::e64 | vk::QueryResultFlagBits::eWithAvailability);
                if (result != vk::Result::eSuccess && result != vk::Result::eNotReady) {
                    ++diagnostic_errors;
                    break;
                }
                if (result == vk::Result::eNotReady || !values[1] || !values[3]) {
                    ++diagnostic_unavailable;
                    continue;
                }
                const double ns = ((values[2] - values[0]) & diagnostic_mask) * diagnostic_period;
                diagnostic_ns += ns;
                diagnostic_kind_ns[sample.framebuffer_pass] += ns;
                ++diagnostic_kind_samples[sample.framebuffer_pass];
                diagnostic_max_ns = std::max(diagnostic_max_ns, static_cast<u64>(ns));
                diagnostic_pixels += sample.pixels;
                diagnostic_clear_samples += sample.clear;
                // CodexAstraLocal: A->B->A remains mixed even though endpoint IDs
                // match. Change counts are transitions, never unique-shader counts.
                diagnostic_draws += sample.attribution.draws;
                diagnostic_unattributed += sample.attribution.unattributed;
                diagnostic_mixed_shader_samples += sample.attribution.shader_changes != 0;
                diagnostic_mixed_pipeline_samples += sample.attribution.pipeline_changes != 0;
                if (!diagnostic_slowest.pending || ns > diagnostic_slowest_ns) {
                    diagnostic_slowest = sample;
                    diagnostic_slowest_ns = ns;
                }
                ++diagnostic_sampled;
                sample.pending = false;
            }
        }
        const auto now = std::chrono::steady_clock::now();
        if (!final && now < diagnostic_next_report) return;
        diagnostic_next_report = now + std::chrono::seconds{5};
        scheduler.ReportDiagnostics(final);
        const auto pending = std::count_if(diagnostic_samples.begin(), diagnostic_samples.end(),
            [](const auto& sample) { return sample.pending; });
        // CodexAstraLocal TEST-ONLY LOG: Cumulative values permit interval deltas;
        // sampled pass+dependency time is not pure shader time or a pixel count.
        // Remove after driver policy/admission experiments are qualified.
        LOG_INFO(Render_Vulkan,
            "Uberhar GPU passes {}: schema=2 passes={} reused={} clears={} policy_flushes={} "
            "samples={} gpu_ms={:.3f} max_pass_ms={:.3f} sampled_target_pixels={} clear_samples={} "
            "pending={} ring_full={} unavailable={} errors={} current_tick={} completed_tick={} "
            "framebuffer_samples={} framebuffer_ms={:.3f} utility_samples={} utility_ms={:.3f} "
            "sampled_draws={} unattributed_draws={} mixed_shader_samples={} mixed_pipeline_samples={} "
            "end_explicit={} end_pass_change={} end_submission={} end_feedback={} feedback_requests={} "
            "scope=sampled_pass_plus_dependencies presentation_time=unmeasured bandwidth=unavailable",
            final ? "final" : "progress", diagnostic_passes, diagnostic_reuses, diagnostic_clears,
            diagnostic_flushes, diagnostic_sampled, diagnostic_ns / 1e6, diagnostic_max_ns / 1e6,
            diagnostic_pixels, diagnostic_clear_samples, pending, diagnostic_full,
            diagnostic_unavailable, diagnostic_errors, scheduler.CurrentTick(),
            scheduler.GetMasterSemaphore()->KnownGpuTick(), diagnostic_kind_samples[1],
            diagnostic_kind_ns[1] / 1e6, diagnostic_kind_samples[0], diagnostic_kind_ns[0] / 1e6,
            diagnostic_draws, diagnostic_unattributed, diagnostic_mixed_shader_samples,
            diagnostic_mixed_pipeline_samples, diagnostic_end_reasons[0], diagnostic_end_reasons[1],
            diagnostic_end_reasons[2], diagnostic_end_reasons[3], diagnostic_feedback_requests);
        // CodexAstraLocal TEST-ONLY LOG: One slowest resolved pass per report;
        // no claim of per-shader GPU time, complete-frame time or distinct count.
        // IDs name process-local live objects and may be recycled after retirement.
        // Remove after shader/pass/attachment attribution is qualified.
        if (diagnostic_slowest.pending) {
            const auto& slow = diagnostic_slowest;
            const auto& draw = slow.attribution;
            LOG_INFO(Render_Vulkan,
                "Uberhar GPU pass representative: schema=2 selection=slowest_resolved_since_report "
                "pass={} frame_begin={} frame_end={} draw_frame_first={} draw_frame_last={} "
                "tick={} gpu_ms={:.3f} framebuffer={} clear={} target_pixels={} end_reason={} "
                "draws={} unattributed={} pipeline_changes={} shader_changes={} target_changes={} "
                "pipeline_first={:016X} pipeline_last={:016X} "
                "shaders_first=[{:016X},{:016X},{:016X}] shaders_last=[{:016X},{:016X},{:016X}] "
                "color_first={:08X} depth_first={:08X} color_last={:08X} depth_last={:08X} "
                "frame_scope=rasterizer_tick ids=process_local_live_objects stages=vs_fs_gs "
                "scope=sampled_pass_plus_dependencies shader_time=unapportioned",
                slow.pass_id, slow.frame_begin, slow.frame_end, draw.first_frame, draw.last_frame,
                slow.tick, diagnostic_slowest_ns / 1e6, slow.framebuffer_pass, slow.clear, slow.pixels,
                static_cast<u32>(slow.end_reason), draw.draws, draw.unattributed, draw.pipeline_changes,
                draw.shader_changes, draw.target_changes, draw.first_pipeline, draw.last_pipeline,
                draw.first_shaders[0], draw.first_shaders[1], draw.first_shaders[2],
                draw.last_shaders[0], draw.last_shaders[1], draw.last_shaders[2],
                draw.first_target[0], draw.first_target[1], draw.last_target[0], draw.last_target[1]);
            diagnostic_slowest = {};
            diagnostic_slowest_ns = 0;
        }
    } catch (...) {
        // CodexAstraLocal: Optional observer failure stops further query work,
        // retaining the pool until ordinary GPU teardown instead of risking reuse.
        ++diagnostic_errors;
    }
}

void RenderManager::BeginRendering(const Framebuffer* framebuffer,
                                   Common::Rectangle<u32>, bool reads_storage) {
    // FableAi: The pass covers the whole framebuffer, not the draw's rectangle. A game that
    // moves its viewport between draws then keeps one pass open instead of ending it and
    // loading and storing the attachments again for each move; Xenoblade Chronicles 3D began
    // a pass for every two draws. Each draw is still confined to its rectangle by the dynamic
    // scissor the rasterizer sets, and the pass loads and stores, so pixels outside a draw's
    // rectangle are unchanged. Claudhar does the same.
    const vk::Rect2D render_area = {
        .offset{.x = 0, .y = 0},
        .extent = framebuffer->Extent(),
    };
    const RenderPass new_pass = {
        .framebuffer = framebuffer->Handle(),
        .render_pass = framebuffer->RenderPass(),
        .render_area = render_area,
        .clear = {},
        .do_clear = false,
    };
    // CodexAstraLocal: End the previous pass using its own attachment metadata before replacement.
    BeginRendering(new_pass, true, !framebuffer->shadow_rendering && !reads_storage,
                   framebuffer->Extent());
    images = framebuffer->Images();
    aspects = framebuffer->Aspects();
    shadow_rendering = framebuffer->shadow_rendering;
}

void RenderManager::BeginRendering(const RenderPass& new_pass, bool framebuffer_pass,
                                  bool allow_containment, vk::Extent2D framebuffer_extent) {
    // CodexAstraLocal: The original driver flushed only on a requested state
    // transition. A union may equal the new request even though the preceding
    // request differed, or contain repeated identical requests; retain both cases.
    const bool request_changed = pass.render_pass && !(last_requested_pass == new_pass);
    const bool submission_due = request_changed && num_draws > MinDrawsToFlush && ShouldFlushPass();
    last_requested_pass = new_pass;
    if (pass == new_pass && !submission_due) [[likely]] {
        // CodexAstraLocal: Exact reuse must not erase a hazard introduced by
        // this draw; subsequent smaller draws cannot treat that pass as ordinary.
        containment_eligible &= allow_containment;
        num_draws++;
        if (diagnostics_enabled) ++diagnostic_reuses;
        // CodexAstraUlt-2: Count reuse requests independently of timestamp sampling.
        if (counter_enabled) pass_counters.Reuse(false);
        return;
    }

    // CodexAstraLocal: PPSSPP-style compatible pass reuse, without reordering
    // commands or changing LOAD/STORE. Retain the original area through A/B/C;
    // utility, clear, feedback and explicit submission boundaries remain intact.
    const auto contains = [](const vk::Rect2D& outer, const vk::Rect2D& inner) {
        return inner.offset.x >= outer.offset.x && inner.offset.y >= outer.offset.y &&
               s64{inner.offset.x} + inner.extent.width <= s64{outer.offset.x} + outer.extent.width &&
               s64{inner.offset.y} + inner.extent.height <= s64{outer.offset.y} + outer.extent.height;
    };
    // CodexAstraLocal: Retain an existing driver's submission opportunity at
    // would-be pass boundaries; merging must not starve the GPU command queue.
    if (reuse_contained_pass && pass.render_pass && submission_due)
        ++containment_submission_boundaries;
    if (reuse_contained_pass && !submission_due && pass.render_pass && containment_eligible && allow_containment &&
        framebuffer_pass && !pass.do_clear && !new_pass.do_clear &&
        pass.framebuffer == new_pass.framebuffer && pass.render_pass == new_pass.render_pass &&
        contains(pass.render_area, new_pass.render_area)) {
        ++contained_pass_reuses;
        ++num_draws;
        // CodexAstraUlt-2: This is actual reuse, unlike a next-pass union candidate.
        if (counter_enabled) pass_counters.Reuse(true);
        return;
    }
    if (reuse_contained_pass && pass.render_pass) ++containment_refusals;

    // CodexAstraLocal: Two neighboring ordinary areas may seed a bounded union
    // for the NEXT pass. The original pass ends normally; no active area mutates,
    // no guest draw is reordered and no history crosses another EndRendering.
    RenderPass next_pass = new_pass;
    if (reuse_contained_pass && pass.render_pass) {
        ++union_candidates;
        if (submission_due) {
            ++union_submission_refusals;
        } else if (!containment_eligible || !allow_containment || !framebuffer_pass ||
                   pass.do_clear || new_pass.do_clear || pass.framebuffer != new_pass.framebuffer ||
                   pass.render_pass != new_pass.render_pass || pass_extent != framebuffer_extent) {
            ++union_incompatible;
        } else {
            const auto convert = [](const vk::Rect2D& area) {
                return PassUnionPolicy::Rect{area.offset.x, area.offset.y, area.extent.width,
                                             area.extent.height};
            };
            const auto result = PassUnionPolicy::MakeUnion(convert(pass.render_area),
                convert(new_pass.render_area), framebuffer_extent.width, framebuffer_extent.height);
            ++union_decisions[static_cast<std::size_t>(result.decision)];
            if (result) {
                next_pass.render_area = vk::Rect2D{{result.area.x, result.area.y},
                                                   {result.area.width, result.area.height}};
                union_requested_pixels += u64{new_pass.render_area.extent.width} * new_pass.render_area.extent.height;
                union_started_pixels += u64{result.area.width} * result.area.height;
            }
        }
    }

    // CodexAstraUlt-2 TEST-ONLY LOG: One primary reason partitions classified
    // pass-change requests; a later enqueue/flush failure may prevent completion.
    // Area-only eligibility is a lead, never proof a merge is safe
    // or faster; hazards/utility/extent differences remain guarded. Remove on qualification.
    if (counter_enabled && pass.render_pass) {
        using Change = PassCounters::Change;
        Change change = Change::Other;
        if (submission_due) change = Change::PolicySubmission;
        else if (pass.framebuffer != new_pass.framebuffer) change = Change::Framebuffer;
        else if (pass.render_pass != new_pass.render_pass) change = Change::Renderpass;
        else if (pass.do_clear != new_pass.do_clear ||
                 std::memcmp(&pass.clear, &new_pass.clear, sizeof(vk::ClearValue)) != 0)
            change = Change::ClearState;
        else if (pass.render_area != new_pass.render_area)
            change = containment_eligible && allow_containment && framebuffer_pass &&
                !pass.do_clear && !new_pass.do_clear && pass_extent == framebuffer_extent
                ? Change::AreaOnlyEligible : Change::AreaOnlyGuarded;
        pass_counters.Changed(change);
    }
    // CodexAstraLocal: Classify the existing state-change boundary only.
    EndRendering(PassEndReason::PassChange);
    BeginDiagnosticPass(next_pass, framebuffer_pass);
    scheduler.Record([info = next_pass](vk::CommandBuffer cmdbuf) {
        const vk::RenderPassBeginInfo renderpass_begin_info = {
            .renderPass = info.render_pass,
            .framebuffer = info.framebuffer,
            .renderArea = info.render_area,
            .clearValueCount = info.do_clear ? 1u : 0u,
            .pClearValues = &info.clear,
        };
        cmdbuf.beginRenderPass(renderpass_begin_info, vk::SubpassContents::eInline);
    });
    // CodexAstraUlt-2: Count only successful enqueue, including utility callers.
    counter_managed_kind = framebuffer_pass ? PassCounters::Kind::Framebuffer : PassCounters::Kind::Utility;
    RecordPassBegin(counter_managed_kind,
        u64{next_pass.render_area.extent.width} * next_pass.render_area.extent.height);

    pass = next_pass;
    last_requested_pass = new_pass;
    pass_extent = framebuffer_extent;
    containment_eligible = framebuffer_pass && allow_containment && !new_pass.do_clear;
}

void RenderManager::EndRendering(PassEndReason reason) {
    // CodexAstraLocal TEST-ONLY LOG: Feedback requests may find no active pass;
    // count those separately from actual endings. Remove with pass diagnostics.
    if (diagnostics_enabled && reason == PassEndReason::Feedback) ++diagnostic_feedback_requests;
    if (!pass.render_pass) {
        return;
    }
    // CodexAstraUlt-2: Preserve both schema-2 logs' historical four-reason
    // contract. The independent census retains all ten detailed reason IDs.
    const auto legacy_reason = static_cast<u32>(reason) <= static_cast<u32>(PassEndReason::Feedback)
        ? reason : PassEndReason::Explicit;
    if (diagnostics_enabled) ++diagnostic_end_reasons[static_cast<std::size_t>(legacy_reason)];
    if (diagnostic_active >= 0) diagnostic_samples[diagnostic_active].end_reason = legacy_reason;

    scheduler.Record([images = images, aspects = aspects,
                      shadow_rendering = shadow_rendering](vk::CommandBuffer cmdbuf) {
        u32 num_barriers = 0;
        vk::PipelineStageFlags pipeline_flags{};
        vk::AccessFlags src_access_flags{};
        std::array<vk::ImageMemoryBarrier, 2> barriers;
        for (u32 i = 0; i < images.size(); i++) {
            if (!images[i]) {
                continue;
            }
            const bool is_color = static_cast<bool>(aspects[i] & vk::ImageAspectFlagBits::eColor);
            if (is_color) {
                pipeline_flags |= shadow_rendering
                                      ? vk::PipelineStageFlagBits::eFragmentShader
                                      : vk::PipelineStageFlagBits::eColorAttachmentOutput;
                src_access_flags = shadow_rendering ? vk::AccessFlagBits::eShaderWrite
                                                    : vk::AccessFlagBits::eColorAttachmentWrite;
            } else {
                pipeline_flags |= vk::PipelineStageFlagBits::eEarlyFragmentTests |
                                  vk::PipelineStageFlagBits::eLateFragmentTests;
                src_access_flags = vk::AccessFlagBits::eDepthStencilAttachmentWrite;
            }
            barriers[num_barriers++] = vk::ImageMemoryBarrier{
                .srcAccessMask = src_access_flags,
                .dstAccessMask =
                    vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eTransferRead,
                .oldLayout = vk::ImageLayout::eGeneral,
                .newLayout = vk::ImageLayout::eGeneral,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = images[i],
                .subresourceRange{
                    .aspectMask = aspects[i],
                    .baseMipLevel = 0,
                    .levelCount = 1,
                    .baseArrayLayer = 0,
                    .layerCount = VK_REMAINING_ARRAY_LAYERS,
                },
            };
        }
        cmdbuf.endRenderPass();
        if (num_barriers == 0) {
            return;
        }
        cmdbuf.pipelineBarrier(pipeline_flags,
                               vk::PipelineStageFlagBits::eFragmentShader |
                                   vk::PipelineStageFlagBits::eTransfer,
                               vk::DependencyFlagBits::eByRegion, 0, nullptr, 0, nullptr,
                               num_barriers, barriers.data());
    });
    // CodexAstraUlt-2: Mirror the real ending, before a policy flush can invoke
    // the submission callback. No-active-pass requests are not pass endings.
    RecordPassEnd(counter_managed_kind, reason);

    EndDiagnosticPass();

    // Reset state.
    pass.render_pass = VK_NULL_HANDLE;
    last_requested_pass = {};
    images = {};
    aspects = {};
    shadow_rendering = false;
    containment_eligible = false;
    pass_extent = {};

    // The Mali guide recommends flushing at the end of each major renderpass
    // Testing has shown this has a significant effect on rendering performance
    if (num_draws > MinDrawsToFlush && ShouldFlushPass()) {
        // FableAi: A pass that ends because the scheduler is already submitting must
        // not ask for another flush. The nested flush submitted the real work under
        // the next tick and left the outer one to submit an empty buffer under the
        // earlier tick, so the timeline semaphore was signalled out of order.
        if (reason != PassEndReason::Submission) {
            scheduler.Flush();
            if (diagnostics_enabled) ++diagnostic_flushes;
        }
        num_draws = 0;
    }
}

vk::RenderPass RenderManager::GetRenderpass(VideoCore::PixelFormat color,
                                            VideoCore::PixelFormat depth, bool is_clear) {
    std::scoped_lock lock{cache_mutex};

    const u32 color_index =
        color == VideoCore::PixelFormat::Invalid ? NumColorFormats : static_cast<u32>(color);
    const u32 depth_index =
        depth == VideoCore::PixelFormat::Invalid
            ? NumDepthFormats
            : (static_cast<u32>(depth - VideoCore::PixelFormat::NumColorFormat));

    ASSERT_MSG(color_index <= NumColorFormats && depth_index <= NumDepthFormats,
               "Invalid color index {} and/or depth_index {}", color_index, depth_index);

    vk::UniqueRenderPass& renderpass = cached_renderpasses[color_index][depth_index][is_clear];
    if (!renderpass) {
        const vk::Format color_format = instance.GetTraits(color).native;
        const vk::Format depth_format = instance.GetTraits(depth).native;
        const vk::AttachmentLoadOp load_op =
            is_clear ? vk::AttachmentLoadOp::eClear : vk::AttachmentLoadOp::eLoad;
        renderpass = CreateRenderPass(color_format, depth_format, load_op);
    }

    return *renderpass;
}

vk::UniqueRenderPass RenderManager::CreateRenderPass(vk::Format color, vk::Format depth,
                                                     vk::AttachmentLoadOp load_op) const {
    u32 attachment_count = 0;
    std::array<vk::AttachmentDescription, 2> attachments;

    bool use_color = false;
    vk::AttachmentReference color_attachment_ref{};
    bool use_depth = false;
    vk::AttachmentReference depth_attachment_ref{};

    if (color != vk::Format::eUndefined) {
        attachments[attachment_count] = vk::AttachmentDescription{
            .format = color,
            .loadOp = load_op,
            .storeOp = vk::AttachmentStoreOp::eStore,
            .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
            .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
            .initialLayout = vk::ImageLayout::eGeneral,
            .finalLayout = vk::ImageLayout::eGeneral,
        };

        color_attachment_ref = vk::AttachmentReference{
            .attachment = attachment_count++,
            .layout = vk::ImageLayout::eGeneral,
        };

        use_color = true;
    }

    if (depth != vk::Format::eUndefined) {
        attachments[attachment_count] = vk::AttachmentDescription{
            .format = depth,
            .loadOp = load_op,
            .storeOp = vk::AttachmentStoreOp::eStore,
            .stencilLoadOp = load_op,
            .stencilStoreOp = vk::AttachmentStoreOp::eStore,
            .initialLayout = vk::ImageLayout::eGeneral,
            .finalLayout = vk::ImageLayout::eGeneral,
        };

        depth_attachment_ref = vk::AttachmentReference{
            .attachment = attachment_count++,
            .layout = vk::ImageLayout::eGeneral,
        };

        use_depth = true;
    }

    const vk::SubpassDescription subpass = {
        .pipelineBindPoint = vk::PipelineBindPoint::eGraphics,
        .inputAttachmentCount = 0,
        .pInputAttachments = nullptr,
        .colorAttachmentCount = use_color ? 1u : 0u,
        .pColorAttachments = &color_attachment_ref,
        .pResolveAttachments = 0,
        .pDepthStencilAttachment = use_depth ? &depth_attachment_ref : nullptr,
    };

    const vk::RenderPassCreateInfo renderpass_info = {
        .attachmentCount = attachment_count,
        .pAttachments = attachments.data(),
        .subpassCount = 1,
        .pSubpasses = &subpass,
        .dependencyCount = 0,
        .pDependencies = nullptr,
    };

    return instance.GetDevice().createRenderPassUnique(renderpass_info);
}

} // namespace Vulkan
