// Copyright 2023-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

#include <limits> // AstraPro: Reject wraparound before speculative memory reads.
#include "common/alignment.h"
#include "common/literals.h"
#include "common/logging/log.h"
#include "common/math_util.h"
#include "common/microprofile.h"
#include "common/settings.h"
#include "video_core/uberhar_cpu_clip_reject.h"
#include "common/uberhar_activity.h" // CodexAstraUlt: Existing atomic run correlation.
#include "common/uberhar_test_profile.h" // CodexAstraLocal: Capture only optional Combo routes.
#include "common/scope_exit.h" // AstraPro: Clear speculative draw state on every exit.
#include "core/core.h"
#include "core/loader/loader.h"
#include "core/memory.h"
#include "video_core/pica/pica_core.h"
#include "video_core/gpu.h" // CodexAstraLocal: Honor original per-title eye compatibility.
#include "video_core/right_eye_disabler.h"
#include "video_core/pica/vertex_loader.h" // CodexAstraLocal: Authoritative capture input descriptors.
#include "video_core/renderer_vulkan/renderer_vulkan.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_rasterizer.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/pica/uberhar_cpu_draw_queue.h" // CodexAstraLocal: Owned CPU completion tickets.
#include "video_core/texture/texture_decode.h"
#include "video_core/shader/generator/glsl_fs_shader_gen.h"

namespace Vulkan {

namespace {

MICROPROFILE_DEFINE(Vulkan_VS, "Vulkan", "Vertex Shader Setup", MP_RGB(192, 128, 128));
MICROPROFILE_DEFINE(Vulkan_GS, "Vulkan", "Geometry Shader Setup", MP_RGB(128, 192, 128));
MICROPROFILE_DEFINE(Vulkan_Drawing, "Vulkan", "Drawing", MP_RGB(128, 128, 192));

using TriangleTopology = Pica::PipelineRegs::TriangleTopology;
using VideoCore::SurfaceType;

using namespace Common::Literals;
using namespace Pica::Shader::Generator;

constexpr u64 STREAM_BUFFER_SIZE = 64_MiB;
// FableAi: Each time one of these rings wraps, the render thread flushes and waits for
// the GPU to finish everything queued (see StreamBuffer::Map). Measured on the Thor in
// Fire Emblem at 4x: 61 uniform wraps of 19 ms and 8 lookup-table wraps of 47 ms in a
// 75-second Combo session. Four times the size means a quarter of the wraps for 30 MiB
// more host-visible memory. This makes the stall rarer; it does not remove it.
constexpr u64 UNIFORM_BUFFER_SIZE = 32_MiB;
constexpr u64 TEXTURE_BUFFER_SIZE = 8_MiB;

constexpr vk::BufferUsageFlags BUFFER_USAGE =
    vk::BufferUsageFlagBits::eVertexBuffer | vk::BufferUsageFlagBits::eIndexBuffer;

struct DrawParams {
    u32 vertex_count;
    s32 vertex_offset;
    u32 binding_count;
    std::array<u32, 16> bindings;
    bool is_indexed;
};

[[nodiscard]] u64 TextureBufferSize(const Instance& instance) {
    // Use the smallest texel size from the texel views
    // which corresponds to eR32G32Sfloat
    const u64 max_size = instance.MaxTexelBufferElements() * 8;
    return std::min(max_size, TEXTURE_BUFFER_SIZE);
}

} // Anonymous namespace

RasterizerVulkan::RasterizerVulkan(Memory::MemorySystem& memory, Pica::PicaCore& pica,
                                   VideoCore::CustomTexManager& custom_tex_manager,
                                   VideoCore::RendererBase& renderer,
                                   Frontend::EmuWindow& emu_window, const Instance& instance,
                                   Scheduler& scheduler, RenderManager& renderpass_cache,
                                   DescriptorUpdateQueue& update_queue_, u32 image_count)
    : RasterizerAccelerated{memory, pica}, instance{instance}, scheduler{scheduler},
      renderpass_cache{renderpass_cache}, update_queue{update_queue_},
      pipeline_cache{instance, scheduler, renderpass_cache, update_queue},
      runtime{instance, scheduler, renderpass_cache, update_queue, image_count},
      res_cache{memory, custom_tex_manager, runtime, regs, renderer},
      stream_buffer{instance, scheduler, BUFFER_USAGE, STREAM_BUFFER_SIZE},
      uniform_buffer{instance,
                     scheduler,
                     vk::BufferUsageFlagBits::eUniformBuffer,
                     UNIFORM_BUFFER_SIZE,
                     BufferType::Stream,
                     StreamBuffer::Reuse::TwoHalves},
      texture_buffer{instance,
                     scheduler,
                     vk::BufferUsageFlagBits::eUniformTexelBuffer,
                     TextureBufferSize(instance),
                     BufferType::Stream,
                     StreamBuffer::Reuse::TwoHalves},
      texture_lf_buffer{instance,
                        scheduler,
                        vk::BufferUsageFlagBits::eUniformTexelBuffer,
                        TextureBufferSize(instance),
                        BufferType::Stream,
                        StreamBuffer::Reuse::TwoHalves},
      async_shaders{Settings::values.async_shader_compilation.GetValue()} {
    // CodexAstraLocal: Launch-owned controls keep worker and renderer policy
    // fixed until the next game, independently of live UI preferences.
    include_scissor = Settings::IsUberharTestProfile(Settings::values.uberhar_test_mode.GetValue()) &&
                      Settings::values.uberhar_include_scissor.GetValue();
    early_right_eye = Settings::IsUberharTestProfile(Settings::values.uberhar_test_mode.GetValue()) &&
                      Settings::values.uberhar_early_right_eye.GetValue();
    cpu_clip_reject = Settings::IsUberharTestProfile(Settings::values.uberhar_test_mode.GetValue()) &&
                      Settings::values.uberhar_cpu_clip_reject.GetValue();

    // CodexAstraLocal: Preserve optional rectangle routing for supported Vulkan profiles.
    if (Settings::values.uberhar_test_mode.GetValue() != Settings::UberharTestMode::Custom) {
        compute_rect = std::make_unique<ComputeRectRenderer>(instance, scheduler, update_queue);
    }
    vertex_buffers.fill(stream_buffer.Handle());

    // Query uniform buffer alignment.
    uniform_buffer_alignment = instance.UniformMinAlignment();
    uniform_size_aligned_vs_pica =
        Common::AlignUp<u32>(sizeof(VSPicaUniformData), uniform_buffer_alignment);
    uniform_size_aligned_vs = Common::AlignUp<u32>(sizeof(VSUniformData), uniform_buffer_alignment);
    uniform_size_aligned_fs = Common::AlignUp<u32>(sizeof(FSUniformData), uniform_buffer_alignment);

    // Define vertex layout for software shaders
    MakeSoftwareVertexLayout();
    pipeline_info.state.vertex_layout = software_layout;

    const vk::Device device = instance.GetDevice();
    texture_lf_view = device.createBufferViewUnique({
        .buffer = texture_lf_buffer.Handle(),
        .format = vk::Format::eR32G32Sfloat,
        .offset = 0,
        .range = VK_WHOLE_SIZE,
    });
    texture_rg_view = device.createBufferViewUnique({
        .buffer = texture_buffer.Handle(),
        .format = vk::Format::eR32G32Sfloat,
        .offset = 0,
        .range = VK_WHOLE_SIZE,
    });
    texture_rgba_view = device.createBufferViewUnique({
        .buffer = texture_buffer.Handle(),
        .format = vk::Format::eR32G32B32A32Sfloat,
        .offset = 0,
        .range = VK_WHOLE_SIZE,
    });

    // CodexAstraLocal TEST-ONLY LOG: Identify natural submission pass ends without
    // adding a flush; remove this reason tag after the GPU-cost comparison.
    scheduler.RegisterOnSubmit([&renderpass_cache] {
        renderpass_cache.EndRendering(PassEndReason::Submission);
    });

    // Prepare the static buffer descriptor set.
    const auto buffer_set = pipeline_cache.Acquire(DescriptorHeapType::Buffer);
    update_queue.AddBuffer(buffer_set, 0, uniform_buffer.Handle(), 0, sizeof(VSPicaUniformData));
    update_queue.AddBuffer(buffer_set, 1, uniform_buffer.Handle(), 0, sizeof(VSUniformData));
    update_queue.AddBuffer(buffer_set, 2, uniform_buffer.Handle(), 0, sizeof(FSUniformData));
    update_queue.AddTexelBuffer(buffer_set, 3, *texture_lf_view);
    update_queue.AddTexelBuffer(buffer_set, 4, *texture_rg_view);
    update_queue.AddTexelBuffer(buffer_set, 5, *texture_rgba_view);

    const auto texture_set = pipeline_cache.Acquire(DescriptorHeapType::Texture);
    Surface& null_surface = res_cache.GetSurface(VideoCore::NULL_SURFACE_ID);
    Sampler& null_sampler = res_cache.GetSampler(VideoCore::NULL_SAMPLER_ID);

    // Prepare texture and utility descriptor sets.
    for (u32 i = 0; i < 3; i++) {
        update_queue.AddImageSampler(texture_set, i, 0, null_surface.ImageView(),
                                     null_sampler.Handle());
    }

    const auto utility_set = pipeline_cache.Acquire(DescriptorHeapType::Utility);
    update_queue.AddStorageImage(utility_set, 0, null_surface.StorageView());
    update_queue.AddImageSampler(utility_set, 1, 0, null_surface.ImageView(),
                                 null_sampler.Handle());
    update_queue.Flush();
}

RasterizerVulkan::~RasterizerVulkan() {
    ReportWorkReduction(true);
    // FableAi: Session totals of mid-frame stalls caused by uniform/LUT ring wraps.
    uniform_buffer.ReportWrapWaits();
    texture_buffer.ReportWrapWaits();
    texture_lf_buffer.ReportWrapWaits();
    // CodexAstraUlt-2 TEST-ONLY LOG: Retain queued teardown work as a partial
    // interval, never another frame. Remove after render-pass qualification.
    const auto pass_activity = Common::UberharActivity::Capture();
    renderpass_cache.FinalizePassCounters(pass_activity.presents, pica.command_lists_submitted,
                                         pass_activity.run, pipeline_cache.GetProgramID());
    // CodexAstraLocal TEST-ONLY LOG: Preserve the final incomplete callback
    // window without inventing another presented frame. Remove with the census.
    if (pica.frame_census && pica.frame_census->Enabled()) {
        pica.frame_census->FinishFrame({++census_callback_index, pica.command_lists_submitted,
            Common::UberharActivity::submissions.load(std::memory_order_relaxed), true, true, true},
            census_log);
    }
    // CodexAstraLocal TEST-ONLY LOG: Final actual-queue coverage for Hardware Shaders;
    // remove after the placement comparison, preserving normal draw ownership.
    try {
        LOG_INFO(Render_Vulkan, "Uberhar ordinary GPU totals: draws={} vertices={} scope=queued_draws",
                 ordinary_gpu_draws, ordinary_gpu_vertices);
    } catch (...) {
        // CodexAstraLocal TEST-ONLY LOG: A missing diagnostic must not affect renderer destruction.
    }
    // AstraPro Log Line: One bounded lifetime summary, never a per-draw log.
    LOG_INFO(Render_Vulkan,
             "Uberhar uniform transport totals: pending_vs_resyncs={} "
             "scope=rasterizer_lifetime observed=unuploaded_clip_viewport_block_revisited",
             pending_vs_uniform_resyncs);
    // AstraPro Log Line: One final capacity summary, no crash-cause inference.
    LOG_INFO(Render_Vulkan,
             "Uberhar fixed attributes totals: max_bytes={} over_legacy_reservation={} "
             "reserved_bytes=272 scope=rasterizer_lifetime",
             fixed_attribute_max_bytes, fixed_attribute_over_legacy);
    // CodexAstraUlt Log Line: Extend the input-only lifetime summary with the
    // quaternion-correction boundary; a killed process may skip this destructor.
    // FableAi Log Line: lit_without_sign_correction replaces quaternion_interpolation.
    // It counts lit draws the GPU shaded with no quaternion sign correction; those are
    // no longer sent back to the CPU, so action=cpu covers only the fields before it.
    LOG_INFO(Render_Vulkan,
             "Uberhar GPU input fallback totals: zero_stride={} short_stride={} "
             "default_attribute={} register_alias={} scope=rasterizer_lifetime action=cpu "
             "lit_without_sign_correction={}",
             ready_vertex_zero_stride_rejections,
             ready_vertex_layout_rejections[static_cast<std::size_t>(
                 ReadyVertexPolicy::InputLayoutIssue::ShortStride)],
             ready_vertex_layout_rejections[static_cast<std::size_t>(
                 ReadyVertexPolicy::InputLayoutIssue::DefaultAttribute)],
             ready_vertex_layout_rejections[static_cast<std::size_t>(
                 ReadyVertexPolicy::InputLayoutIssue::RegisterAlias)],
             ready_vertex_lit_without_sign_correction);
    if (ready_vertex_output_checks != 0) {
        // CodexAstraUlt Log Line: One optional-route coverage summary; neither
        // an un-rejected shader nor this count establishes general output parity.
        // CodexAstraLocal Log Line: Retain the recovered bounded summary so real
        // route coverage and memo reuse can be checked after normal game exit.
        LOG_INFO(Render_Vulkan,
                 "Uberhar GPU output fallback totals: checked={} consumed_w={} "
                 "never_written_w={} memo_entries={} memo_hits={} memo_scans={} "
                 "scope=rasterizer_lifetime action=cpu guard=missing_write_union_only",
                 ready_vertex_output_checks, ready_vertex_output_w_checks,
                 ready_vertex_output_rejections, ready_vertex_output_writes.Size(),
                 ready_vertex_output_writes.Hits(), ready_vertex_output_writes.Scans());
    }
    // CodexAstraLocal: Drain existing rectangle/timestamp commands before owner destruction.
    if (compute_rect) {
        scheduler.Finish();
        compute_rect->Poll();
        compute_rect->Report();
    }
    // CodexAstraLocal: Use the existing drained shutdown opportunity. Capture
    // adds no GPU wait and reports incomplete evidence honestly after failure.
    if (vertex_capture)
        vertex_capture->Finish(scheduler.TrySubmittedTick(),
                               scheduler.GetMasterSemaphore()->KnownGpuTick());
    // CodexAstraUlt: Members still own their resources here. The Instance emits a
    // second sample after those members die, without adding a shutdown GPU wait.
    instance.ReportMemoryUsage("before_dependents", pipeline_cache.GetProgramID(),
                               Common::UberharActivity::session.load(std::memory_order_relaxed),
                               scheduler.CurrentTick(), scheduler.GetMasterSemaphore()->KnownGpuTick());
}

// CodexAstraLocal TEST-ONLY LOG: Include short trials and final totals without
// adding a GPU wait. Remove after the .57 controls are hardware-qualified.
void RasterizerVulkan::ReportWorkReduction(bool final) {
    // CodexAstraLocal: Include indexed-output costs in the existing bounded owner report.
    ReportIndexedCpuOutput(final);
    // CodexAstraLocal TEST-ONLY LOG: Retire with clip-rejection qualification.
    // These bytes precede optional indexed transport; they are not measured GPU bandwidth.
    LOG_INFO(Render_Vulkan, "Uberhar CPU clip rejection: enabled={} attempts={} eligible={} ineligible_batches={} "
        "inspected_triangles={} rejected_triangles={} expanded_bytes_removed={} empty_batches={} "
        "malformed={} decisions=[{},{},{},{},{},{}] samples={} inspection_compaction_ns={} "
        "max_sample_ns={} scope=postpacked_no_guest_shader_or_packing_saved final={}",
        cpu_clip_reject, clip_attempts, clip_eligible, clip_ineligible, clip_triangles, clip_rejected, clip_bytes,
        clip_empty_batches, clip_malformed, clip_decisions[0], clip_decisions[1], clip_decisions[2],
        clip_decisions[3], clip_decisions[4], clip_decisions[5], clip_samples, clip_sample_ns, clip_max_ns, final);
    // CodexAstraLocal TEST-ONLY LOG: Join sparse actual LCD consumer identities
    // with the existing transfer/target census. This is a point-in-time snapshot,
    // not content-generation tracking or proof that offscreen output is unused.
    // Remove when the independent eye producer/consumer investigation is complete.
    if (pica.frame_census && pica.frame_census->Enabled()) {
        for (u32 screen = 0; screen < 2; ++screen) {
            const auto& scan = pica.regs.framebuffer_config[screen];
            LOG_INFO(Render_Vulkan,
                "Uberhar eye consumer snapshot: callback={} command_lists={} screen={} "
                "active_slot={} left1={:#x} right1={:#x} left2={:#x} right2={:#x} "
                "width={} height={} stride={} format={} content_generation=unknown "
                "scope=current_snapshot omission_proof=false final={}",
                census_callback_index, pica.command_lists_submitted, screen, scan.active_fb,
                scan.address_left1, scan.address_right1, scan.address_left2, scan.address_right2,
                scan.width.Value(), scan.height.Value(), scan.stride, scan.format, final);
        }
    }
    LOG_INFO(Render_Vulkan,
        "Uberhar work reduction: state_reuse={} unchanged_writes={} changed_writes={} "
        "fragment_config_builds={} fragment_config_reuses={} include_scissor={} "
        "narrowed_scissors={} scissor_area_before={} scissor_area_after={} "
        "scissor_no_change={} scissor_empty={} scissor_saved_area={} area_is_bounds=true final={}",
        pica.changed_state_only, pica.unchanged_register_writes, pica.changed_register_writes,
        pipeline_cache.fragment_config_builds, pipeline_cache.fragment_config_reuses,
        include_scissor, narrowed_scissors, scissor_area_before, scissor_area_after,
        scissor_no_change, scissor_empty, scissor_area_before - scissor_area_after, final);
    LOG_INFO(Render_Vulkan,
        "Uberhar early eye: enabled={} hazard={} decisions=[{},{},{},{},{}] "
        "draws_omitted={} cpu_vertices_retained={} gpu_vertices_omitted={} "
        "cheap_gate_refusals={} scope=direct_right_scanout future_dependencies=experimental final={}",
        early_right_eye, early_eye_hazard, eye_decisions[0], eye_decisions[1], eye_decisions[2],
        eye_decisions[3], eye_decisions[4], eye_draws_omitted,
        eye_cpu_vertices_retained, eye_gpu_vertices_omitted, eye_cheap_gate_refusals, final);
}

void RasterizerVulkan::TickFrame() {
    scheduler.WaitWorker();
    // CodexAstraLocal TEST-ONLY LOG: Reuse the ordinary owner frame boundary;
    // timestamp resolution never flushes or waits for unfinished GPU work.
    renderpass_cache.PollDiagnostics();
    // CodexAstraUlt-2 TEST-ONLY LOG: Pair every queued-pass interval with this
    // existing drained callback, even with census/timestamps OFF. Remove after
    // pass-cost qualification; top-screen swaps are a separate denominator.
    const auto pass_activity = Common::UberharActivity::Capture();
    renderpass_cache.FinishPassFrame(pass_activity.presents, pica.command_lists_submitted,
                                     pass_activity.run, pipeline_cache.GetProgramID());
    // CodexAstraLocal TEST-ONLY LOG: Finish on the existing drained owner
    // boundary. Callback, command-list and game-submission identities are distinct.
    // Remove this hook with the census after workload attribution is qualified.
    if (pica.frame_census && pica.frame_census->Enabled()) {
        pica.frame_census->FinishFrame({++census_callback_index, pica.command_lists_submitted,
            Common::UberharActivity::submissions.load(std::memory_order_relaxed), true, true, false},
            census_log);
    }
    // CodexAstraLocal TEST-ONLY LOG: Attribute work reduction independently of
    // GPU timestamp instrumentation. Remove after .57 controls are qualified.
    if ((memory_diagnostic_frames & 63) == 0) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= next_work_report) {
            ReportWorkReduction(false);
            next_work_report = now + std::chrono::seconds{5};
        }
    }
    // CodexAstraLocal: Reuse only this existing drained command boundary; the
    // cache separately checks compiler release and actual GPU completion.
    pipeline_cache.RetireReadyCpuAfterWorkerDrain();
    if (vertex_capture) {
        // CodexAstraLocal: One coherent phase/startup token avoids false edges;
        // submission is observed only after the existing worker drain.
        const auto activity = Common::UberharActivity::Capture();
        vertex_capture->NextSwap(pipeline_cache.GetProgramID(), activity.run, activity.token & 3U,
            (activity.token & 4U) != 0, scheduler.TrySubmittedTick(),
            scheduler.GetMasterSemaphore()->KnownGpuTick());
    }
    res_cache.TickFrame();
    // AstraEH: Read only completed GPU queries; do not add a per-frame GPU wait.
    if (compute_rect)
        compute_rect->Poll();
    // CodexAstraUlt: Reuse the renderer owner's frame cadence. Idle/stalled rendering
    // may delay a native sample; Android process health keeps its existing IO cadence.
    if ((memory_diagnostic_frames++ & 63) == 0) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= next_memory_snapshot) {
            instance.ReportMemoryUsage(next_memory_snapshot == std::chrono::steady_clock::time_point{}
                                           ? "start" : "progress",
                                       pipeline_cache.GetProgramID(),
                                       Common::UberharActivity::session.load(std::memory_order_relaxed),
                                       scheduler.CurrentTick(),
                                       scheduler.GetMasterSemaphore()->KnownGpuTick());
            // CodexAstraLocal: Consume the census once at the existing bounded
            // reporting cadence. Reuse now; do not sample clocks for each draw.
            if (compute_rect)
                compute_rect->ReportCensus(now);
            next_memory_snapshot = now + std::chrono::seconds{30};
        }
    }
}

void RasterizerVulkan::LoadDefaultDiskResources(
    const std::atomic_bool& stop_loading, const VideoCore::DiskResourceLoadCallback& callback) {

    u64 program_id;
    if (Core::System::GetInstance().GetAppLoader().ReadProgramId(program_id) !=
        Loader::ResultStatus::Success) {
        program_id = 0;
    }

    if (callback) {
        callback(VideoCore::LoadCallbackStage::Prepare, 0, 0, "");
    }

    pipeline_cache.SetProgramID(program_id);
    // CodexAstraLocal: Cold Android loading bypasses the rights-switch
    // hook, so it must reach the same one-shot diagnostic initializer.
    InitializeVertexCapture(program_id);
    pipeline_cache.SetAccurateMul(accurate_mul);
    pipeline_cache.LoadCache(stop_loading, callback);
    // AstraEH: The compute program is prepared before the loading screen completes.
    if (compute_rect && !stop_loading)
        compute_rect->Initialize(pipeline_cache.DriverCache());
    if (callback) {
        callback(VideoCore::LoadCallbackStage::Complete, 0, 0, "");
    }
}

void RasterizerVulkan::SyncDrawState() {
    SyncDrawUniforms();
    // CodexAstraLocal: Convert current guest cull/blend/depth/stencil state directly.
    pipeline_info.state.rasterization.cull_mode.Assign(regs.rasterizer.cull_mode);
    // If the framebuffer is flipped, request to also flip vulkan viewport
    const bool is_flipped = regs.framebuffer.framebuffer.IsFlipped();
    pipeline_info.state.rasterization.flip_viewport.Assign(is_flipped);
    pipeline_info.state.blending.blend_enable = regs.framebuffer.output_merger.alphablend_enable;
    pipeline_info.state.blending.color_blend_eq.Assign(
        regs.framebuffer.output_merger.alpha_blending.blend_equation_rgb);
    pipeline_info.state.blending.alpha_blend_eq.Assign(
        regs.framebuffer.output_merger.alpha_blending.blend_equation_a);
    pipeline_info.state.blending.src_color_blend_factor.Assign(
        regs.framebuffer.output_merger.alpha_blending.factor_source_rgb);
    pipeline_info.state.blending.dst_color_blend_factor.Assign(
        regs.framebuffer.output_merger.alpha_blending.factor_dest_rgb);
    pipeline_info.state.blending.src_alpha_blend_factor.Assign(
        regs.framebuffer.output_merger.alpha_blending.factor_source_a);
    pipeline_info.state.blending.dst_alpha_blend_factor.Assign(
        regs.framebuffer.output_merger.alpha_blending.factor_dest_a);
    pipeline_info.dynamic_info.blend_color = regs.framebuffer.output_merger.blend_const.raw;
    pipeline_info.state.blending.logic_op = regs.framebuffer.output_merger.logic_op;

    const u32 color_mask = regs.framebuffer.framebuffer.allow_color_write != 0
                               ? (regs.framebuffer.output_merger.depth_color_mask >> 8) & 0xF
                               : 0;
    pipeline_info.state.blending.color_write_mask = color_mask;
    const auto& stencil_test = regs.framebuffer.output_merger.stencil_test;
    const bool test_enable = stencil_test.enable && regs.framebuffer.framebuffer.depth_format ==
                                                        Pica::FramebufferRegs::DepthFormat::D24S8;

    pipeline_info.state.depth_stencil.stencil_test_enable.Assign(test_enable);
    pipeline_info.state.depth_stencil.stencil_fail_op.Assign(stencil_test.action_stencil_fail);
    pipeline_info.state.depth_stencil.stencil_pass_op.Assign(stencil_test.action_depth_pass);
    pipeline_info.state.depth_stencil.stencil_depth_fail_op.Assign(stencil_test.action_depth_fail);
    pipeline_info.state.depth_stencil.stencil_compare_op.Assign(stencil_test.func);
    pipeline_info.dynamic_info.stencil_reference = stencil_test.reference_value;
    pipeline_info.dynamic_info.stencil_compare_mask = stencil_test.input_mask;
    pipeline_info.dynamic_info.stencil_write_mask =
        (regs.framebuffer.framebuffer.allow_depth_stencil_write != 0)
            ? static_cast<u32>(regs.framebuffer.output_merger.stencil_test.write_mask)
            : 0;
    const bool test_enabled = regs.framebuffer.output_merger.depth_test_enable == 1 ||
                              regs.framebuffer.output_merger.depth_write_enable == 1;
    const auto compare_op = regs.framebuffer.output_merger.depth_test_enable == 1
                                ? regs.framebuffer.output_merger.depth_test_func.Value()
                                : Pica::FramebufferRegs::CompareFunc::Always;

    pipeline_info.state.depth_stencil.depth_test_enable.Assign(test_enabled);
    pipeline_info.state.depth_stencil.depth_compare_op.Assign(compare_op);
    const bool write_enable = (regs.framebuffer.framebuffer.allow_depth_stencil_write != 0 &&
                               regs.framebuffer.output_merger.depth_write_enable);
    pipeline_info.state.depth_stencil.depth_write_enable.Assign(write_enable);
}

void RasterizerVulkan::SetupVertexArray() {
    const auto [vs_input_index_min, vs_input_index_max, vs_input_size] = vertex_info;
    if (vertex_capture && vertex_capture->WantsPayload()) {
        // CodexAstraLocal: Describe the production loader without reading guest
        // memory. Bound its diagnostic/error paths and isolate exceptions;
        // the unchanged real upload proceeds if optional description fails.
        try {
            const auto& loaders = regs.pipeline.vertex_attributes.attribute_loaders;
            if (std::any_of(std::begin(loaders), std::end(loaders),
                            [](const auto& loader) { return loader.component_count > 12; })) {
                vertex_capture->EndDraw();
            } else {
                const Pica::VertexLoader loader{memory, regs.pipeline};
                std::array<Pica::NativeInputAttribute, 16> native_inputs{};
                for (u32 i = 0; i < native_inputs.size(); ++i)
                    native_inputs[i] = loader.DescribeNativeInput(i);
                vertex_capture->PreparePayload(regs, pica.vs_setup, pica.input_default_attributes,
                    native_inputs, loader.GetNumTotalAttributes(), vs_input_index_min, vs_input_index_max);
            }
        } catch (...) {
            vertex_capture->EndDraw();
        }
    }
    auto [array_ptr, array_offset, invalidate] = stream_buffer.Map(vs_input_size, 16);

    /**
     * The Nintendo 3DS has 12 attribute loaders which are used to tell the GPU
     * how to interpret vertex data. The program firsts sets GPUREG_ATTR_BUF_BASE to the base
     * address containing the vertex array data. The data for each attribute loader (i) can be found
     * by adding GPUREG_ATTR_BUFi_OFFSET to the base address. Attribute loaders can be thought
     * as something analogous to Vulkan bindings. The user can store attributes in separate loaders
     * or interleave them in the same loader.
     **/
    const auto& vertex_attributes = regs.pipeline.vertex_attributes;
    const PAddr base_address = vertex_attributes.GetPhysicalBaseAddress(); // GPUREG_ATTR_BUF_BASE
    const u32 stride_alignment = instance.GetMinVertexStrideAlignment();

    VertexLayout& layout = pipeline_info.state.vertex_layout;
    layout.binding_count = 0;
    layout.attribute_count = 16;
    enable_attributes.fill(false);

    u32 buffer_offset = 0;
    for (const auto& loader : vertex_attributes.attribute_loaders) {
        if (loader.component_count == 0 || loader.byte_count == 0) {
            continue;
        }

        // Analyze the attribute loader by checking which attributes it provides
        u32 offset = 0;
        for (u32 comp = 0; comp < loader.component_count && comp < 12; comp++) {
            const u32 attribute_index = loader.GetComponent(comp);
            if (attribute_index >= 12) {
                // Attribute ids 12, to 15 signify 4, 8, 12 and 16-byte paddings respectively.
                offset = Common::AlignUp(offset, 4);
                offset += (attribute_index - 11) * 4;
                continue;
            }

            const u32 size = vertex_attributes.GetNumElements(attribute_index);
            if (size == 0) {
                continue;
            }

            offset =
                Common::AlignUp(offset, vertex_attributes.GetElementSizeInBytes(attribute_index));

            const u32 input_reg = regs.vs.GetRegisterForAttribute(attribute_index);
            const auto format = vertex_attributes.GetFormat(attribute_index);

            VertexAttribute& attribute = layout.attributes[input_reg];
            attribute.binding.Assign(layout.binding_count);
            attribute.location.Assign(input_reg);
            attribute.offset.Assign(offset);
            attribute.type.Assign(format);
            attribute.size.Assign(size);

            enable_attributes[input_reg] = true;
            offset += vertex_attributes.GetStride(attribute_index);
        }

        const PAddr data_addr =
            base_address + loader.data_offset + (vs_input_index_min * loader.byte_count);
        const u32 vertex_num = vs_input_index_max - vs_input_index_min + 1;
        u32 data_size = loader.byte_count * vertex_num;
        res_cache.FlushRegion(data_addr, data_size);

        const MemoryRef src_ref = memory.GetPhysicalRef(data_addr);
        if (src_ref.GetSize() < data_size) {
            LOG_ERROR(Render_Vulkan,
                      "Vertex buffer size {} exceeds available space {} at address {:#016X}",
                      data_size, src_ref.GetSize(), data_addr);
        }

        const u8* src_ptr = src_ref.GetPtr();
        u8* dst_ptr = array_ptr + buffer_offset;

        // Align stride up if required by Vulkan implementation.
        const u32 aligned_stride =
            Common::AlignUp(static_cast<u32>(loader.byte_count), stride_alignment);
        if (aligned_stride == loader.byte_count) {
            std::memcpy(dst_ptr, src_ptr, data_size);
        } else {
            for (std::size_t vertex = 0; vertex < vertex_num; vertex++) {
                std::memcpy(dst_ptr + vertex * aligned_stride, src_ptr + vertex * loader.byte_count,
                            loader.byte_count);
            }
        }

        // CodexAstraLocal: Copy only initialized uploaded row bytes, after the
        // existing cache flush/conversion and before stream reuse can occur.
        if (vertex_capture && vertex_capture->WantsPayload())
            vertex_capture->CopyVertex(layout.binding_count, loader.data_offset,
                loader.byte_count, aligned_stride, vertex_num, dst_ptr);

        // Create the binding associated with this loader
        VertexBinding& binding = layout.bindings[layout.binding_count];
        binding.binding.Assign(layout.binding_count);
        binding.fixed.Assign(0);
        // Will be adjusted on pipeline build, to keep the info transferable.
        binding.byte_count.Assign(loader.byte_count);

        // Keep track of the binding offsets so we can bind the vertex buffer later
        binding_offsets[layout.binding_count++] = static_cast<u32>(array_offset + buffer_offset);
        buffer_offset += Common::AlignUp(aligned_stride * vertex_num, 4);
    }

    stream_buffer.Commit(buffer_offset);

    // Assign the rest of the attributes to the last binding
    SetupFixedAttribs();
}

void RasterizerVulkan::SetupFixedAttribs() {
    const auto& vertex_attributes = regs.pipeline.vertex_attributes;
    VertexLayout& layout = pipeline_info.state.vertex_layout;

    // AstraPro: Reserve the leading fallback vector PLUS up to sixteen distinct
    // fixed-register vectors. The old 16-vector reservation could write/commit
    // 272 bytes into a 256-byte reservation. This is a proven capacity bound,
    // not evidence that Dark Moon used this worst-case layout.
    auto [fixed_ptr, fixed_offset, _] = stream_buffer.Map(17 * sizeof(Common::Vec4f), 0);
    binding_offsets[layout.binding_count] = static_cast<u32>(fixed_offset);

    // Reserve the last binding for fixed and default attributes
    // Place the default attrib at offset zero for easy access
    static const Common::Vec4f default_attrib{0.f, 0.f, 0.f, 1.f};
    std::memcpy(fixed_ptr, default_attrib.AsArray(), sizeof(Common::Vec4f));

    // Find all fixed attributes and assign them to the last binding
    u32 offset = sizeof(Common::Vec4f);
    for (std::size_t i = 0; i < 16; i++) {
        if (vertex_attributes.IsDefaultAttribute(i)) {
            const u32 reg = regs.vs.GetRegisterForAttribute(i);
            if (!enable_attributes[reg]) {
                const auto& attr = pica.input_default_attributes[i];
                const std::array data = {attr.x.ToFloat32(), attr.y.ToFloat32(), attr.z.ToFloat32(),
                                         attr.w.ToFloat32()};

                const u32 data_size = sizeof(float) * static_cast<u32>(data.size());
                std::memcpy(fixed_ptr + offset, data.data(), data_size);

                VertexAttribute& attribute = layout.attributes[reg];
                attribute.binding.Assign(layout.binding_count);
                attribute.location.Assign(reg);
                attribute.offset.Assign(offset);
                attribute.type.Assign(Pica::PipelineRegs::VertexAttributeFormat::FLOAT);
                attribute.size.Assign(4);

                offset += data_size;
                enable_attributes[reg] = true;
            }
        }
    }

    // Loop one more time to find unused attributes and assign them to the default one
    // If the attribute is just disabled, shove the default attribute to avoid
    // errors if the shader ever decides to use it.
    for (u32 i = 0; i < 16; i++) {
        if (!enable_attributes[i]) {
            VertexAttribute& attribute = layout.attributes[i];
            attribute.binding.Assign(layout.binding_count);
            attribute.location.Assign(i);
            attribute.offset.Assign(0);
            attribute.type.Assign(Pica::PipelineRegs::VertexAttributeFormat::FLOAT);
            attribute.size.Assign(4);
        }
    }

    // Define the fixed+default binding
    VertexBinding& binding = layout.bindings[layout.binding_count];
    binding.binding.Assign(layout.binding_count++);
    binding.fixed.Assign(1);
    binding.byte_count.Assign(offset);

    // AstraPro: Count layouts exceeding the former reservation without logging
    // each draw or attributing the earlier crash to an unobserved layout.
    fixed_attribute_max_bytes = std::max(fixed_attribute_max_bytes, offset);
    fixed_attribute_over_legacy += offset > 16 * sizeof(Common::Vec4f);
    // CodexAstraLocal: Freeze the actual initialized default upload before
    // stream-buffer reuse; absent/discovery requests copy no payload.
    if (vertex_capture && vertex_capture->WantsPayload())
        vertex_capture->CopyFixed({fixed_ptr, offset});
    stream_buffer.Commit(offset);
}

bool RasterizerVulkan::SetupVertexShader() {
    MICROPROFILE_SCOPE(Vulkan_VS);
    return pipeline_cache.UseProgrammableVertexShader(regs, pica.vs_setup,
                                                      pipeline_info.state.vertex_layout);
}

bool RasterizerVulkan::SetupGeometryShader() {
    MICROPROFILE_SCOPE(Vulkan_GS);

    if (regs.pipeline.use_gs != Pica::PipelineRegs::UseGS::No) {
        LOG_ERROR(Render_Vulkan, "Accelerate draw doesn't support geometry shader");
        return false;
    }

    // Enable the quaternion fix-up geometry-shader only if we are actually doing per-fragment
    // lighting and care about proper quaternions. Otherwise just use standard vertex+fragment
    // shaders. We also don't need a geometry shader if the barycentric extension is supported,
    // but that will be decided later as the GS config needs to be cached anyways.
    if (regs.lighting.disable) {
        pipeline_cache.UseTrivialGeometryShader();
        return true;
    }

    return pipeline_cache.UseFixedGeometryShader(regs);
}

// AstraPro: PICA admits only complete, independent no-GS triangle lists. Keep
// Native unchanged; Combo uses the inherited GPU VS/GS translation only when ready.
bool RasterizerVulkan::AccelerateDrawBatchReady(bool is_indexed) {
    // CodexAstraLocal: The ordinal is global within the optional entry point,
    // independent of filters. Every early return discards staged evidence only.
    if (vertex_capture)
        vertex_capture->BeginDraw(regs, pica.vs_setup, is_indexed);
    SCOPE_EXIT({ if (vertex_capture) vertex_capture->EndDraw(); });
    // AstraPro: Never bypass buffered CPU output left by an earlier non-draw.
    if (!vertex_batch.empty())
        return false;
    // AstraPro: Revalidate actual debugger/assembly/winding/topology state. The
    // Shader enum alone does not mean a guest geometry shader is executing.
    if (!ReadyVertexPolicy::IsEligible(pica.GetReadyGpuVertexAdmission()))
        return false;
    // CodexAstraUlt-2: Reject known input divergence before reads or GPU setup;
    // PicaCore will execute the complete CPU batch with the live zero-stride data.
    if (ReadyVertexPolicy::HasActiveZeroStrideLoader(regs.pipeline)) {
        if (++ready_vertex_zero_stride_rejections <= 4) {
            // CodexAstraUlt-2 Log Line: First four per rasterizer lifetime;
            // CodexAstraUlt-2: This records fallback coverage, not a crash diagnosis.
            LOG_INFO(Render_Vulkan,
                     "Uberhar GPU input fallback: reason=zero_stride title={:016X} "
                     "ordinal={} vertices={} action=cpu limit=4",
                     pipeline_cache.GetProgramID(), ready_vertex_zero_stride_rejections,
                     regs.pipeline.num_vertices);
        }
        return false;
    }
    // CodexAstraUlt: Extend the CodexAstraUlt-2 early input-parity fallback without
    // replacing its zero-stride accounting. Reject reproduced default, alias and
    // copied-tail differences before any speculative reads, pipelines or uploads.
    const auto input_issue = ReadyVertexPolicy::ClassifyInputLayout(regs.pipeline, regs.vs);
    if (input_issue != ReadyVertexPolicy::InputLayoutIssue::None) {
        auto& rejections = ready_vertex_layout_rejections[static_cast<std::size_t>(input_issue)];
        if (++rejections <= 4) {
            // CodexAstraUlt Log Line: Four records per reason per rasterizer;
            // coverage evidence only, not proof of a title's corruption or crash cause.
            LOG_INFO(Render_Vulkan,
                     "Uberhar GPU input fallback: reason={} title={:016X} "
                     "ordinal={} vertices={} action=cpu limit=4",
                     ReadyVertexPolicy::InputLayoutIssueName(input_issue),
                     pipeline_cache.GetProgramID(), rejections, regs.pipeline.num_vertices);
        }
        return false;
    }
    // CodexAstraUlt: The inherited Android accelerator disables geometry shaders
    // even when that loses quaternion sign correction.
    // FableAi: A lit draw is no longer kept on the CPU for that reason. When the device
    // has neither correction path the GPU shades it uncorrected, as the stock path and
    // Claudhar do, and the draw is counted below once it has really gone to the GPU.
    // See LacksQuaternionSignCorrection for the figures behind this.
    const bool lit_uncorrected = ReadyVertexPolicy::LacksQuaternionSignCorrection(
        !regs.lighting.disable, instance.UseGeometryShaders(),
        instance.IsFragmentShaderBarycentricSupported());
    // CodexAstraUlt: Contain the reproduced mapped-output W=0/W=1 difference
    // before any uploads. A never-written consumed W stays zero throughout the
    // CPU batch; retaining that whole batch also preserves register carry/FIFO.
    // This leaves generated defaults and Native/Custom execution unchanged.
    // CodexAstraLocal: LoadVertices constructs a zeroed ShaderUnit for each draw,
    // then keeps it for that draw's FIFO misses. Reject before index reads and
    // GPU setup; any possible W write leaves conditional/carry parity unresolved.
    ++ready_vertex_output_checks;
    const u16 consumed_w = ReadyVertexPolicy::ConsumedOutputW(regs.vs, regs.rasterizer);
    if (consumed_w != 0) {
        ++ready_vertex_output_w_checks;
        const u64 program_hash = pica.vs_setup.GetProgramCodeHash();
        const u64 swizzle_hash = pica.vs_setup.GetSwizzleDataHash();
        const u16 written_w = ready_vertex_output_writes.Get(
            pica.vs_setup.GetProgramCode(), pica.vs_setup.GetSwizzleData(), program_hash,
            swizzle_hash);
        const u16 missing_w = consumed_w & ~written_w;
        if (missing_w != 0) {
            if (++ready_vertex_output_rejections <= 8) {
                // CodexAstraUlt Log Line: Eight details per rasterizer, no guest
                // words/vertices and no attribution to a particular visible fault.
                // CodexAstraLocal Log Line: Revalidate this early-return coverage
                // independently of the moon flashing and ghost-corruption results.
                LOG_INFO(Render_Vulkan,
                         "Uberhar GPU output fallback: reason=consumed_w_never_written "
                         "title={:016X} ordinal={} program={:016X} swizzle={:016X} entry={} "
                         "consumed_w={:04X} possible_w={:04X} missing_w={:04X} vertices={} "
                         "action=cpu limit=8 proof=missing_write_union_only",
                         pipeline_cache.GetProgramID(), ready_vertex_output_rejections,
                         program_hash, swizzle_hash, regs.vs.main_offset.Value(), consumed_w,
                         written_w, missing_w, regs.pipeline.num_vertices);
            }
            return false;
        }
    }
    // AstraPro: The stock accelerator assumes a valid index range. Validate it
    // before its min/max scan; malformed optional input retains legacy handling.
    if (is_indexed) {
        const u64 address = static_cast<u64>(regs.pipeline.vertex_attributes.GetPhysicalBaseAddress()) +
                            regs.pipeline.index_array.offset;
        if (address > std::numeric_limits<u32>::max())
            return false;
        const auto indices = memory.GetPhysicalRef(static_cast<PAddr>(address));
        const u32 width = regs.pipeline.index_array.format ? 2 : 1;
        if (!indices.GetPtr() || indices.GetSize() / width < regs.pipeline.num_vertices)
            return false;
    } else if (static_cast<u64>(regs.pipeline.vertex_offset) + regs.pipeline.num_vertices - 1 >
               std::numeric_limits<u32>::max()) {
        return false;
    }
    // AstraPro: Reject optional fragment misses before scanning/flushing/uploading
    // vertices. A previous user-config snapshot may conservatively defer a draw;
    // the final config/profile/modules are checked again after full state sync.
    if (!pipeline_cache.ReadyGpuFragmentPreflight(regs, user_config))
        return false;
    ready_vertex_attempt = true;
    ready_vertex_pipeline = nullptr;
    SCOPE_EXIT({
        ready_vertex_attempt = false;
        ready_vertex_pipeline = nullptr;
    });
    const bool drawn = AccelerateDrawBatch(is_indexed);
    ready_vertex_lit_without_sign_correction += drawn && lit_uncorrected;
    return drawn;
}

bool RasterizerVulkan::AccelerateDrawBatch(bool is_indexed) {
    // CodexAstraLocal: Acceleration admission now serves only supported graphics paths.
    // AstraEH: A decision cannot leak into a later batch or an unsupported draw.
    cpu_bridge = {};
    if (regs.pipeline.use_gs != Pica::PipelineRegs::UseGS::No) {
        if (regs.pipeline.gs_config.mode != Pica::PipelineRegs::GSMode::Point) {
            return false;
        }
        if (regs.pipeline.triangle_topology != Pica::PipelineRegs::TriangleTopology::Shader) {
            return false;
        }
    }

    pipeline_info.state.rasterization.topology.Assign(regs.pipeline.triangle_topology);
    if (regs.pipeline.triangle_topology == TriangleTopology::Fan &&
        !instance.IsTriangleFanSupported()) {
        LOG_DEBUG(Render_Vulkan,
                  "Skipping accelerated draw with unsupported triangle fan topology");
        return false;
    }

    // Vertex data setup might involve scheduler flushes so perform it
    // early to avoid invalidating our state in the middle of the draw.
    vertex_info = AnalyzeVertexArray(is_indexed, instance.GetMinVertexStrideAlignment());
    if (ready_vertex_attempt && vertex_info.vs_input_size > ReadyVertexPolicy::MaxUploadBytes)
        return false; // AstraPro: Bound speculative upload cost; CPU still renders the draw.
    if (vertex_info.Invalid()) {
        // AstraPro: An optional promotion must not change the CPU path's handling
        // of an invalid vertex analysis. Ordinary hardware mode retains its behavior.
        return !ready_vertex_attempt;
    }
    if (ready_vertex_attempt) {
        // AstraPro: Do not inherit the ordinary hardware path's log-and-copy
        // behavior for a short source mapping. Validate every upload before any
        // of these ranges is copied. No byte content survives beyond this draw.
        const auto& attributes = regs.pipeline.vertex_attributes;
        const u64 count = static_cast<u64>(vertex_info.vs_input_index_max) -
                          vertex_info.vs_input_index_min + 1;
        for (const auto& loader : attributes.attribute_loaders) {
            if (!loader.component_count || !loader.byte_count)
                continue;
            const u64 address = static_cast<u64>(attributes.GetPhysicalBaseAddress()) +
                                loader.data_offset +
                                static_cast<u64>(vertex_info.vs_input_index_min) * loader.byte_count;
            const u64 size = count * loader.byte_count;
            if (address > std::numeric_limits<u32>::max() ||
                size > (u64{1} << 32) - address)
                return false;
            const auto source = memory.GetPhysicalRef(static_cast<PAddr>(address));
            if (!source.GetPtr() || source.GetSize() < size)
                return false;
        }
    }
    SetupVertexArray();

    if (!SetupVertexShader()) {
        return false;
    }
    if (!SetupGeometryShader()) {
        return false;
    }
    // AstraPro: Decompilation can do foreground work, but shader-module and
    // driver-pipeline compilation are never waited on by this optional route.
    if (ready_vertex_attempt && !pipeline_cache.ReadyVertexShaders())
        return false;

    return Draw(true, is_indexed);
}

bool RasterizerVulkan::AccelerateDrawBatchInternal(bool is_indexed) {
    if (is_indexed) {
        SetupIndexArray();
    }

    const bool wait_built = !async_shaders || regs.pipeline.num_vertices <= 6;
    if (!pipeline_cache.BindPipeline(pipeline_info, wait_built, nullptr, !cpu_bridge.preferred,
                                     ready_vertex_pipeline)) {
        // AstraPro: A ready-key mismatch requires CPU recovery, not a skipped draw.
        // CodexAstraLocal: The alpha ordinary-HW experiment must also retry the full CPU
        // route on refusal. Preserve inherited Custom async behavior outside the profiles.
        if (Settings::IsUberharTestProfile(Settings::values.uberhar_test_mode.GetValue()))
            return false;
        return !ready_vertex_attempt;
    }

    const DrawParams params = {
        .vertex_count = regs.pipeline.num_vertices,
        .vertex_offset = -static_cast<s32>(vertex_info.vs_input_index_min),
        .binding_count = pipeline_info.state.vertex_layout.binding_count,
        .bindings = binding_offsets,
        .is_indexed = is_indexed,
    };

    // CodexAstraLocal: Share the unchanged draw body between ordinary
    // recording and the opt-in token published only after that real draw.
    const auto draw = [this, params](vk::CommandBuffer cmdbuf) {
        std::array<vk::DeviceSize, 16> offsets;
        std::transform(params.bindings.begin(), params.bindings.end(), offsets.begin(),
                       [](u32 offset) { return static_cast<vk::DeviceSize>(offset); });
        cmdbuf.bindVertexBuffers(0, params.binding_count, vertex_buffers.data(), offsets.data());
        if (params.is_indexed) {
            cmdbuf.drawIndexed(params.vertex_count, 1, 0, params.vertex_offset, 0);
        } else {
            cmdbuf.draw(params.vertex_count, 1, 0, 0);
        }
    };

    // CodexAstraLocal: Ordinary draws keep the original command owner. Even
    // an empty shared capture token is constructed only for an armed attempt.
    if (ready_vertex_attempt && vertex_capture && vertex_capture->HasAttempt()) {
        const auto bound = pipeline_cache.CaptureVertexBinding(
            regs, pica.vs_setup, pipeline_info, ready_vertex_pipeline->Key());
        // CodexAstraLocal: Final tick comes after every upload/bind that could
        // flush. Commit only stages an owner; Recorded follows the actual draw.
        if (bound) {
            const auto evidence =
                vertex_capture->Commit(*bound, uniform_buffer, scheduler.CurrentTick());
            if (evidence) {
                scheduler.Record([draw, evidence](vk::CommandBuffer cmdbuf) {
                    draw(cmdbuf);
                    evidence.Recorded();
                });
                // CodexAstraUlt-2 TEST-ONLY LOG: Count this captured enqueue once,
                // before the optional observer can fail; remove after qualification.
                renderpass_cache.RecordPassDraw(PassCounters::Kind::Framebuffer);
                // CodexAstraLocal TEST-ONLY LOG: Associate sampled passes with actual draws;
                // remove with the GPU-cost comparison, preserving capture ownership.
                renderpass_cache.RecordDiagnosticDraw(
                    pipeline_cache, regs.framebuffer.framebuffer.GetColorBufferPhysicalAddress(),
                    regs.framebuffer.framebuffer.GetDepthBufferPhysicalAddress());
                // CodexAstraLocal: Capture publication is still a real draw;
                // stamp only after its final bind/index preparation and enqueue.
                // CodexAstraLocal: Retiring GPU-specialized owners need the
                // same final-use tick as CPU owners, including captured draws.
                pipeline_cache.CompleteReadyGpuDraw(ready_vertex_pipeline);
                MarkCachedShaderBuffersUsed();
                return true;
            }
        }
    }
    scheduler.Record(draw);
    // CodexAstraUlt-2 TEST-ONLY LOG: Count the accepted draw before an optional
    // observer enqueue can fail; remove after pass qualification.
    renderpass_cache.RecordPassDraw(PassCounters::Kind::Framebuffer);
    // CodexAstraLocal TEST-ONLY LOG: Sample fulfilled worker-side pipeline selection;
    // remove after GPU pass-cost attribution, without changing command ordering.
    renderpass_cache.RecordDiagnosticDraw(
        pipeline_cache, regs.framebuffer.framebuffer.GetColorBufferPhysicalAddress(),
        regs.framebuffer.framebuffer.GetDepthBufferPhysicalAddress());
    // CodexAstraLocal TEST-ONLY LOG: Count actual enqueued ordinary GPU draws, not
    // accepted no-ops/missing targets. Remove after the hardware-placement comparison.
    if (!ready_vertex_attempt) {
        ++ordinary_gpu_draws;
        ordinary_gpu_vertices += params.vertex_count;
    }
    // CodexAstraLocal: No failed/pending attempt reaches this successful draw stamp.
    if (ready_vertex_pipeline) pipeline_cache.CompleteReadyGpuDraw(ready_vertex_pipeline);

    // CodexAstraLocal: A rejected/pending pipeline returned above without a
    // draw. Only this actual enqueue extends cached shader-buffer lifetime.
    MarkCachedShaderBuffersUsed();

    return true;
}

void RasterizerVulkan::SetupIndexArray() {
    const bool index_u8 = regs.pipeline.index_array.format == 0;
    const bool native_u8 = index_u8 && instance.IsIndexTypeUint8Supported();
    const u32 index_buffer_size = regs.pipeline.num_vertices * (native_u8 ? 1 : 2);
    const vk::IndexType index_type = native_u8 ? vk::IndexType::eUint8EXT : vk::IndexType::eUint16;

    const u8* index_data =
        memory.GetPhysicalPointer(regs.pipeline.vertex_attributes.GetPhysicalBaseAddress() +
                                  regs.pipeline.index_array.offset);

    auto [index_ptr, index_offset, _] = stream_buffer.Map(index_buffer_size, 2);

    if (index_u8 && !native_u8) {
        u16* index_ptr_u16 = reinterpret_cast<u16*>(index_ptr);
        for (u32 i = 0; i < regs.pipeline.num_vertices; i++) {
            index_ptr_u16[i] = index_data[i];
        }
    } else {
        std::memcpy(index_ptr, index_data, index_buffer_size);
    }

    // CodexAstraLocal: Retain original width plus actual widened bytes
    // in submission order; a later guest-memory reread is not evidence.
    if (vertex_capture && vertex_capture->WantsPayload())
        vertex_capture->CopyIndices(index_u8 ? 1 : 2, native_u8 ? 1 : 2,
                                   {index_ptr, index_buffer_size});

    stream_buffer.Commit(index_buffer_size);

    scheduler.Record(
        [this, index_offset = index_offset, index_type = index_type](vk::CommandBuffer cmdbuf) {
            cmdbuf.bindIndexBuffer(stream_buffer.Handle(), index_offset, index_type);
        });
}

// CodexAstraLocal: Refuse before dispatch if any route needs actual vertices for
// an owner-side decision. A permanent compute-state rejection is independent of
// shader output, including expanded blend/channel support; its census is retained.
RasterizerVulkan::DeferredHardwareWriter RasterizerVulkan::PrepareDeferredVertices(u32 count) const {
    if (!count || count % 3 || cpu_bridge.ready || vertex_capture ||
        ready_vertex_attempt || !vertex_batch.empty() || !scheduler.HasWorkerThread() ||
        !stream_buffer.CanDeferUpload())
        return nullptr;
    if (compute_rect) {
        constexpr u32 expandable = (1U << unsigned(ComputeRectReject::ColorWrite)) |
                                    (1U << unsigned(ComputeRectReject::Blend));
        const u32 raw = ComputeRectStateRejections(regs);
        if (!(raw & ~expandable))
            return nullptr;
    }
    return &WriteDeferredTriangles;
}

bool RasterizerVulkan::DrawDeferredVertices(const std::shared_ptr<Pica::CpuDrawPacket>& packet) {
    // CodexAstraLocal: Recheck the side-effect-free admission before touching
    // renderer state. Published work is never re-shaded as recovery after enqueue.
    if (!packet || !PrepareDeferredVertices(packet->VertexCount()))
        throw VideoCore::ShaderRecoveryError{};
    pipeline_info.state.rasterization.topology.Assign(Pica::PipelineRegs::TriangleTopology::List);
    pipeline_info.state.vertex_layout = software_layout;
    // CodexAstraLocal: Every admitted CPU packet retains the graphics shader interface.
    pipeline_cache.UseTrivialVertexShader();
    pipeline_cache.UseTrivialGeometryShader();
    return Draw(false, false, packet);
}

void RasterizerVulkan::DrainDeferredCommands() {
    // CodexAstraLocal: CPU recording releases bounded packet captures. GPU
    // submission/retirement still follows the original resource/tick machinery.
    scheduler.WaitWorker();
}

void RasterizerVulkan::DrawTriangles() {
    // CodexAstraLocal: CPU-produced batches retain the established graphics consumer.
    if (vertex_batch.empty()) {
        // AstraEH: Invalid/empty CPU output must not leave a prepared handle latched.
        cpu_bridge = {};
        return;
    }

    if (cpu_bridge.ready) {
        // AstraEH: Measure only CPU preparation; exclude this function's GPU setup/submission.
        const auto elapsed = std::chrono::steady_clock::now() - cpu_bridge_start;
        pipeline_cache.RecordCpuBridgeVertices(
            std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count(),
            static_cast<u32>(vertex_batch.size()));
    }

    pipeline_info.state.rasterization.topology.Assign(Pica::PipelineRegs::TriangleTopology::List);
    pipeline_info.state.vertex_layout = software_layout;

    pipeline_cache.UseTrivialVertexShader();
    pipeline_cache.UseTrivialGeometryShader();

    Draw(false, false);
    // AstraEH: The prepared generic pipeline is valid for exactly this guest batch.
    cpu_bridge = {};
}

// CodexAstraLocal: Later reads cannot restore an omitted image. Stop the
// experimental route for this session and report the observed dependency, while
// preserving the ordinary read/copy operation for diagnosis and future frames.
void RasterizerVulkan::ObserveOmittedEyeRead(PAddr address, u64 size) {
    if (!early_right_eye || early_eye_hazard || !size) return;
    for (const auto& [start, length] : omitted_eye_ranges) {
        if (length && u64{address} < u64{start} + length && u64{start} < u64{address} + size) {
            early_eye_hazard = true;
            LOG_ERROR(Render_Vulkan,
                "Uberhar early eye dependency: read={:08X} bytes={} omitted={:08X} bytes={} "
                "action=disable_experiment already_omitted_output_recovered=false",
                address, size, start, length);
            return;
        }
    }
}

// CodexAstraLocal TEST-ONLY LOG: Copy immutable descriptors only after a real
// enqueue. OFF returns before conversions/table scans. Configured texture mips
// are not measured sampled mips, and rectangle bounds are not fragment counts.
// Remove this adapter with the census after workload attribution is qualified.
void RasterizerVulkan::RecordWorkloadDraw(const VideoCore::FramebufferHelper<Traits>& helper,
                                        bool indexed, u32 count,
                                        VideoCore::FrameWorkloadCensus::Route route) {
    if (!pica.frame_census || !pica.frame_census->Enabled()) return;
    using Census = VideoCore::FrameWorkloadCensus;
    Census::Draw draw{};
    const auto& guest = regs.framebuffer.framebuffer;
    const auto* fb = helper.Framebuffer();
    auto& target = draw.target;
    target.known = Census::Target::GuestColor | Census::Target::GuestDepth | Census::Target::GuestExtent |
                   Census::Target::HostExtent | Census::Target::HostSamples | Census::Target::HostLayers;
    target.color_address = guest.GetColorBufferPhysicalAddress();
    target.depth_address = guest.GetDepthBufferPhysicalAddress();
    target.guest_width = guest.GetWidth();
    target.guest_height = guest.GetHeight();
    target.guest_color_format = static_cast<u32>(guest.color_format.Value());
    target.guest_depth_format = static_cast<u32>(guest.depth_format.Value());
    target.host_width = fb->Extent().width;
    target.host_height = fb->Extent().height;
    // CodexAstraLocal: Current framebuffer creation and images explicitly use
    // one layer/sample; if that backend contract changes, update this witness.
    target.host_samples = 1;
    target.host_layers = 1;
    if (fb->color_id) {
        target.known |= Census::Target::HostColorFormat;
        target.host_color_format = static_cast<u32>(instance.GetTraits(fb->Format(SurfaceType::Color)).native);
    }
    if (fb->depth_id) {
        target.known |= Census::Target::HostDepthFormat;
        target.host_depth_format = static_cast<u32>(instance.GetTraits(fb->Format(SurfaceType::Depth)).native);
    }
    if (route != Census::Route::ComputeRectangle) {
        target.known |= Census::Target::Viewport | Census::Target::Scissor | Census::Target::RenderArea;
        const auto viewport = helper.Viewport();
        target.viewport = {viewport.x, viewport.y, viewport.width, viewport.height};
        const auto rect = [](const Common::Rectangle<u32>& value) {
            return Census::Rect{static_cast<s32>(value.left), static_cast<s32>(value.bottom),
                                static_cast<s32>(value.GetWidth()), static_cast<s32>(value.GetHeight())};
        };
        target.scissor = rect(pipeline_info.dynamic_info.scissor);
        target.render_area = rect(helper.DrawRect());
    }
    const auto textures = regs.texturing.GetTextures();
    for (u32 i = 0; i < textures.size(); ++i) {
        if (!textures[i].enabled) continue;
        const auto& texture = textures[i].config;
        auto& out = draw.textures[i];
        draw.texture_mask |= 1U << i;
        out.known = Census::Texture::Address | Census::Texture::Extent | Census::Texture::Format |
                    Census::Texture::MipRange | Census::Texture::Filters | Census::Texture::LodBias;
        out.unit = i;
        out.address = texture.GetPhysicalAddress();
        out.width = texture.width.Value();
        out.height = texture.height.Value();
        out.format = static_cast<u32>(textures[i].format);
        // CodexAstraLocal: Type bits exist only on texture unit zero; reserved
        // bits on the other units are not evidence of a configured texture type.
        if (i == 0) {
            out.known |= Census::Texture::Type;
            out.type = static_cast<u32>(texture.type.Value());
        }
        out.mip_min = texture.lod.min_level.Value();
        out.mip_max = texture.lod.max_level.Value();
        out.min_filter = texture.min_filter.Value();
        out.mag_filter = texture.mag_filter.Value();
        out.mip_filter = texture.mip_filter.Value();
        out.lod_bias_raw = static_cast<u32>(texture.lod.bias.Value());
    }
    draw.route = route;
    draw.submitted_vertices = count;
    draw.indexed = indexed;
    pica.frame_census->RecordDraw(draw);
}

// CodexAstraLocal: Inspect actual independently addressed cube faces, including
// deferred draws. A conservative bound includes the mip chain, not just level0.
void RasterizerVulkan::ObserveEyeTextureReads() {
    // CodexAstraLocal: No omitted output means there is no dependency to inspect.
    // Avoid descriptor/range scans on every ordinary draw while retaining the
    // existing conservative hazard checks as soon as any range is omitted.
    if (!early_right_eye || early_eye_hazard ||
        (!omitted_eye_ranges[0].second && !omitted_eye_ranges[1].second)) return;
    const auto textures = regs.texturing.GetTextures();
    for (u32 unit = 0; unit < textures.size(); ++unit) {
        const auto& texture = textures[unit];
        if (!texture.enabled) continue;
        const u64 length = u64{texture.config.width.Value()} * texture.config.height.Value() * 8;
        using Type = Pica::TexturingRegs::TextureConfig::TextureType;
        if (unit == 0 && (texture.config.type == Type::TextureCube || texture.config.type == Type::ShadowCube)) {
            for (u32 face = 0; face < 6; ++face) {
                ObserveOmittedEyeRead(regs.texturing.GetCubePhysicalAddress(
                    static_cast<Pica::TexturingRegs::CubeFace>(face)), length);
            }
        } else {
            ObserveOmittedEyeRead(texture.config.GetPhysicalAddress(), length);
        }
    }
}

bool RasterizerVulkan::TryOmitUnusedEye(bool accelerate, u32 cpu_vertices) {
    if (!early_right_eye || early_eye_hazard) return false;
    // CodexAstraLocal: Reject disabled/unsupported titles before constructing
    // texture descriptors. Dark Moon keeps its documented compatibility veto;
    // offscreen address guesses cannot prove that a later left-eye read is safe.
    if (Settings::values.render_3d.GetValue() != Settings::StereoRenderOption::Off ||
        Settings::values.mono_render_option.GetValue() != Settings::MonoRenderOption::LeftEye ||
        !Settings::values.disable_right_eye_render.GetValue() ||
        !Core::System::GetInstance().GPU().GetRightEyeDisabler().CompatibilityAllowsSuppression()) {
        ++eye_decisions[static_cast<std::size_t>(UnusedEyePolicy::Decision::Disabled)];
        ++eye_cheap_gate_refusals;
        return false;
    }
    const auto& scan = pica.regs.framebuffer_config[0];
    const auto& fb = regs.framebuffer.framebuffer;
    const auto& merger = regs.framebuffer.output_merger;
    const PAddr right = scan.active_fb == 0 ? scan.address_right1 : scan.address_right2;
    const bool writes_depth = fb.allow_depth_stencil_write != 0 &&
        (merger.depth_write_enable || (merger.stencil_test.enable && merger.stencil_test.write_mask));
    // CodexAstraLocal: Dedicated scanout identity and dimensions are cheap
    // prerequisites. Keep all depth, feedback and format checks for candidates.
    const auto candidate_color = fb.GetColorBufferPhysicalAddress();
    const bool not_right = !candidate_color || !right || candidate_color != right ||
        candidate_color == scan.address_left1 || candidate_color == scan.address_left2;
    const bool wrong_shape = !fb.GetWidth() || !fb.GetHeight() ||
        fb.GetWidth() != scan.width.Value() || fb.GetHeight() != scan.height.Value();
    if (not_right || wrong_shape) {
        const auto reason = not_right ? UnusedEyePolicy::Decision::NotRight : UnusedEyePolicy::Decision::Shape;
        ++eye_decisions[static_cast<std::size_t>(reason)];
        ++eye_cheap_gate_refusals;
        return false;
    }
    const auto textures = regs.texturing.GetTextures();
    bool feedback = false;
    // CodexAstraLocal: Cube/ShadowCube feedback has independent face addresses;
    // keep that complex route outside the deliberately narrow suppression trial.
    using TextureType = Pica::TexturingRegs::TextureConfig::TextureType;
    feedback = textures[0].enabled && (textures[0].config.type == TextureType::TextureCube ||
                                      textures[0].config.type == TextureType::ShadowCube);
    const auto color = fb.GetColorBufferPhysicalAddress();
    const u64 size = u64{fb.GetWidth()} * fb.GetHeight() * 4;
    // CodexAstraLocal: Matching base addresses are insufficient when scanout
    // shares a larger range with the left eye or uses a different representation.
    // Refuse those ambiguous cases rather than treating them as saved work.
    const u32 format = static_cast<u32>(fb.color_format.Value());
    // CodexAstraLocal: PICA render-target and LCD scanout enums swap RGB565 and
    // RGB5A1, so compare representations rather than equal raw enum values.
    const u32 scan_format = format == 2 ? 3 : format == 3 ? 2 : format;
    const bool matching_layout = format <= 4 &&
        scan_format == static_cast<u32>(scan.color_format.Value()) &&
        scan.stride == u64{fb.GetWidth()} * (format == 0 ? 4 : format == 1 ? 3 : 2);
    for (const u32 left : {scan.address_left1, scan.address_left2}) {
        feedback |= left && u64{left} < u64{color} + size && u64{color} < u64{left} + size;
    }
    for (const auto& texture : textures) {
        const u64 start = texture.config.GetPhysicalAddress();
        const u64 length = u64{texture.config.width.Value()} * texture.config.height.Value() * 4 * 6;
        feedback |= texture.enabled && start < u64{color} + size && u64{color} < start + length;
    }
    const auto decision = UnusedEyePolicy::Classify({
        color, right, fb.GetWidth(), fb.GetHeight(), scan.width.Value(), scan.height.Value(),
        {scan.address_left1, scan.address_left2},
        Settings::values.render_3d.GetValue() == Settings::StereoRenderOption::Off &&
            static_cast<int>(Settings::values.mono_render_option.GetValue()) == 0,
        matching_layout && Settings::values.disable_right_eye_render.GetValue() &&
            Core::System::GetInstance().GPU().GetRightEyeDisabler().CompatibilityAllowsSuppression(),
        writes_depth, regs.pipeline.use_gs != Pica::PipelineRegs::UseGS::No,
        regs.framebuffer.IsShadowRendering() || regs.lighting.config0.enable_shadow, feedback});
    ++eye_decisions[static_cast<std::size_t>(decision)];
    if (decision != UnusedEyePolicy::Decision::Eligible) return false;
    auto& pending = omitted_eye_ranges[scan.active_fb == 0 ? 0 : 1];
    if (pending.second && pending != std::pair<PAddr, u64>{color, size}) {
        // CodexAstraLocal TEST-ONLY LOG: Never forget a skipped range on buffer
        // rotation; retire this trial instead. Remove with the eye experiment.
        early_eye_hazard = true;
        LOG_WARNING(Render_Vulkan, "Uberhar early eye dependency: reason=scanout_range_churn "
                                  "action=disable_experiment already_omitted_output_recovered=false");
        return false;
    }
    pending = {color, size};
    ++eye_draws_omitted;
    if (accelerate) eye_gpu_vertices_omitted += regs.pipeline.num_vertices;
    else eye_cpu_vertices_retained += cpu_vertices;
    return true;
}

// CodexAstraLocal: Supported draws accept CPU or ready graphics vertices after
// retiring the independent original-input compute backend.
bool RasterizerVulkan::Draw(bool accelerate, bool is_indexed,
                          const std::shared_ptr<Pica::CpuDrawPacket>& deferred) {
    MICROPROFILE_SCOPE(Vulkan_Drawing);
    SyncDrawState();
    ObserveEyeTextureReads();
    // CodexAstraLocal: Preserve PICA state, timing and CPU primitive assembly.
    // The independent OFF-by-default experiment omits only rendering; deferred
    // packets still resolve through the ordinary ownership/completion boundary.
    if (!deferred && TryOmitUnusedEye(accelerate, static_cast<u32>(vertex_batch.size()))) {
        vertex_batch.clear();
        return true;
    }
    // CodexAstraLocal: A normal draw can consume old attachment contents through
    // blend/logic/depth/stencil. Conservatively include both attachment ranges;
    // this may retire a harmless trial but never silently forgets a dependency.
    if (early_right_eye && !early_eye_hazard) {
        const auto& fb = regs.framebuffer.framebuffer;
        const u64 bytes = u64{fb.GetWidth()} * fb.GetHeight() * 4;
        ObserveOmittedEyeRead(fb.GetColorBufferPhysicalAddress(), bytes);
        ObserveOmittedEyeRead(fb.GetDepthBufferPhysicalAddress(), bytes);
    }

    const bool shadow_rendering = regs.framebuffer.IsShadowRendering();
    const bool has_stencil = regs.framebuffer.HasStencil();

    const bool write_color_fb = shadow_rendering || pipeline_info.GetFinalColorWriteMask(instance);
    const bool write_depth_fb = pipeline_info.IsDepthWriteEnabled();
    const bool using_color_fb =
        regs.framebuffer.framebuffer.GetColorBufferPhysicalAddress() != 0 && write_color_fb;
    const bool using_depth_fb =
        !shadow_rendering && regs.framebuffer.framebuffer.GetDepthBufferPhysicalAddress() != 0 &&
        (write_depth_fb || regs.framebuffer.output_merger.depth_test_enable != 0 ||
         (has_stencil && pipeline_info.state.depth_stencil.stencil_test_enable));

    const auto fb_helper = res_cache.GetFramebufferSurfaces(using_color_fb, using_depth_fb);
    const Framebuffer* framebuffer = fb_helper.Framebuffer();
    if (!framebuffer->Handle()) {
        if (deferred) {
            // CodexAstraLocal: Ordinary non-strict draws retain their CPU batch
            // when no framebuffer exists. Preserve those exact already-shaded
            // bytes for the next draw; never drop them or execute the shader twice.
            const auto bytes = deferred->HardwareBytes();
            vertex_batch.resize(deferred->VertexCount());
            ASSERT(bytes.size() == vertex_batch.size() * sizeof(HardwareVertex));
            std::memcpy(vertex_batch.data(), bytes.data(), bytes.size());
        }
        return true;
    }

    pipeline_info.state.attachments.color = framebuffer->Format(SurfaceType::Color);
    pipeline_info.state.attachments.depth = framebuffer->Format(SurfaceType::Depth);
    // CodexAstraLocal: Only resolved depth/stencil format proves whether this draw writes.
    // Read-only tests must not invalidate otherwise reusable depth surface contents.
    fb_helper.SetDepthWriteEnabled(pipeline_info.IsDepthWriteEnabled());

    // CodexAstraLocal: Preserve the exact optional Combo rectangle admission.
    // AstraEH: Admit a complete compute operation before texture/fragment setup.
    // Unsupported draws retain the native route, and the framebuffer helper still
    // publishes correct cache invalidation for either route when this scope exits.
    std::optional<ComputeRectPacket> compute_packet;
    int timing_slot = -1;
    if (compute_rect && !accelerate) {
        ++compute_rect->considered;
        // CodexAstraLocal: Prepare the exact state proof once and retain its
        // raw mask for census. Native keeps the inherited gate; only compute
        // modes examine new endpoint replacements. No guest register copy occurs.
        const auto vertices = std::span<const HardwareVertex>{vertex_batch};
        // CodexAstraLocal: Deferred admission proved rejection by a permanent
        // register-state bit, so no empty-vertex approximation enters admission.
        const auto compute_state = deferred
            ? ComputeRectState{ComputeRectStateRejections(regs), 0, true}
            : PrepareComputeRectState(regs, vertices, compute_rect->AllowsExpandedRectangles());
        compute_rect->ObserveState(compute_state.raw_rejections,
                                  deferred ? deferred->VertexCount() : vertex_batch.size());
        if (!compute_state) {
            ++compute_rect->unsupported;
        } else if (!framebuffer->color_id || framebuffer->color_level != 0 ||
                   framebuffer->Format(SurfaceType::Color) != VideoCore::PixelFormat::RGBA8) {
            ++compute_rect->format_rejected;
        } else {
            auto& surface = res_cache.GetSurface(framebuffer->color_id);
            const auto viewport = fb_helper.Viewport();
            const auto rect = fb_helper.DrawRect();
            if (surface.traits.native != vk::Format::eR8G8B8A8Unorm ||
                !surface.traits.storage_support || surface.Image() != framebuffer->Images()[0]) {
                ++compute_rect->format_rejected;
            } else {
                compute_packet =
                    MakeComputeRectPrepared(regs, vertices,
                                    {viewport.x, viewport.y, viewport.width, viewport.height},
                                    {static_cast<s32>(rect.left), static_cast<s32>(rect.bottom),
                                     static_cast<s32>(rect.right), static_cast<s32>(rect.top)},
                                    compute_state);
                if (!compute_packet) {
                    ++compute_rect->geometry_rejected;
                } else if (compute_rect->Choose(*compute_packet)) {
                    // CodexAstraUlt-2 TEST-ONLY LOG: Classify the existing compute
                    // boundary without adding one; remove after pass qualification.
                    renderpass_cache.EndRendering(PassEndReason::Compute);
                    timing_slot = compute_rect->ReserveSample(true, compute_packet->PixelCount());
                    compute_rect->BeginSample(timing_slot);
                    compute_rect->Draw(surface, *compute_packet);
                    // CodexAstraUlt-2 TEST-ONLY LOG: The rectangle dispatch has
                    // been queued; remove this counter after pass qualification.
                    renderpass_cache.RecordComputeDispatch(PassCounters::ComputeKind::Rectangle);
                    compute_rect->EndSample(timing_slot);
                    RecordWorkloadDraw(fb_helper, false, static_cast<u32>(vertices.size()),
                        VideoCore::FrameWorkloadCensus::Route::ComputeRectangle);
                    vertex_batch.clear();
                    return true;
                }
            }
        }
        ++compute_rect->native_draws;
    }
    // CodexAstraLocal: Compute eligibility and geometry inspection above retain
    // their original input. Only the proven ordinary trivial-VS/no-GS path may
    // compact already assembled/packed triangles before any upload reservation.
    // Guest shader execution, assembler state and deferred/capture bytes are untouched.
    if (cpu_clip_reject) {
        ++clip_attempts;
        const VideoCore::CpuClipReject::Guard guard{
            true, true, !accelerate && pipeline_cache.UsesTrivialVertexPipeline(),
            regs.pipeline.use_gs == Pica::PipelineRegs::UseGS::No,
            pipeline_info.state.rasterization.topology.Value() == Pica::PipelineRegs::TriangleTopology::List,
            !compute_packet, !vertex_capture && !ready_vertex_attempt, !deferred, !cpu_bridge.ready};
        if (guard.Eligible()) {
            const bool sample = (++clip_eligible & 63U) == 1;
            const auto start = sample ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            const auto result = VideoCore::CpuClipReject::Compact(std::span<HardwareVertex>{vertex_batch}, guard,
                [](const HardwareVertex& vertex) noexcept {
                    return VideoCore::CpuClipReject::Position{vertex.position[0], vertex.position[1],
                                                             vertex.position[2], vertex.position[3]};
                });
            vertex_batch.resize(result.output_vertices);
            if (sample) {
                const auto ns = static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now() - start).count());
                ++clip_samples; clip_sample_ns += ns; clip_max_ns = std::max(clip_max_ns, ns);
            }
            clip_triangles += result.inspected_triangles;
            clip_rejected += result.rejected_triangles;
            clip_bytes += result.avoided_upload_bytes;
            clip_malformed += result.malformed;
            for (std::size_t i = 0; i < clip_decisions.size(); ++i) clip_decisions[i] += result.decisions[i];
            if (result.rejected_triangles && vertex_batch.empty()) {
                ++clip_empty_batches;
                // CodexAstraLocal: No fragment/compute draw authored this surface.
                // Preserve existing alias contents instead of publishing false writes.
                fb_helper.CancelInvalidation();
                return true; // Never request a zero-byte Map for an empty batch.
            }
        } else ++clip_ineligible; // Draw admission is separate from per-triangle decisions.
    }

    // Update scissor uniforms
    const auto [scissor_x1, scissor_y2, scissor_x2, scissor_y1] = fb_helper.Scissor();
    if (fs_data.scissor_x1 != scissor_x1 || fs_data.scissor_x2 != scissor_x2 ||
        fs_data.scissor_y1 != scissor_y1 || fs_data.scissor_y2 != scissor_y2) {

        fs_data.scissor_x1 = scissor_x1;
        fs_data.scissor_x2 = scissor_x2;
        fs_data.scissor_y1 = scissor_y1;
        fs_data.scissor_y2 = scissor_y2;
        fs_data_dirty = true;
    }

    // Sync and bind the texture surfaces
    SyncTextureUnits(framebuffer);
    SyncUtilityTextures(framebuffer);

    // Sync and bind the shader
    pipeline_cache.UseFragmentShader(regs, user_config, ready_vertex_attempt,
        pica.changed_state_only ? pica.fragment_config_generation : 0);

    if (ready_vertex_attempt) {
        ready_vertex_pipeline = pipeline_cache.PrepareReadyGpuVertex(pipeline_info);
        if (!ready_vertex_pipeline) {
            // AstraPro: Preparation did not write pixels. Do not publish a false
            // framebuffer owner before CPU recovery re-enters the normal path.
            fb_helper.CancelInvalidation();
            return false;
        }
    }

    if (accelerate && !ready_vertex_attempt) {
        // AstraEH: No draw, index binding, uniforms or render pass has been submitted
        // for this batch yet. Returning false invokes PicaCore's existing CPU path.
        cpu_bridge = pipeline_cache.PrepareCpuFallback(pipeline_info, software_layout,
                                                       regs.pipeline.num_vertices);
        if (cpu_bridge.ready) {
            cpu_bridge_start = std::chrono::steady_clock::now();
            return false;
        }
    }

    // Sync the LUTs within the texture buffer
    SyncAndUploadLUTs();
    SyncAndUploadLUTsLF();
    UploadUniforms(accelerate);

    // CodexAstraLocal: Map may submit the current tick while waiting for ring reuse.
    // Reserve CPU storage before query/pass/pipeline setup, then commit below at
    // the final draw tick; no other geometry Map intervenes on this CPU path.
    const u32 vertex_count = accelerate ? 0 : deferred ? deferred->VertexCount()
                                                       : static_cast<u32>(vertex_batch.size());
    const u32 vertex_size = vertex_count * sizeof(HardwareVertex);
    u8* vertex_data{};
    u32 vertex_offset{};
    // CodexAstraLocal: Deferred reservation carries no worker-visible mutable
    // stream fields. Map may flush; sealing remains after final pass/binding.
    std::optional<StreamBuffer::DeferredMapping> deferred_mapping;
    std::optional<StreamBuffer::DeferredMapping> ordinary_worker_mapping;
    if (deferred) {
        deferred_mapping = stream_buffer.MapDeferredUpload(vertex_size, sizeof(HardwareVertex));
        if (!deferred_mapping)
            throw VideoCore::ShaderRecoveryError{};
    } else if (!accelerate) {
        const auto [buffer, offset, _] = stream_buffer.Map(vertex_size, sizeof(HardwareVertex));
        vertex_data = buffer;
        vertex_offset = offset;
        // CodexAstraLocal: Reuse the existing recorder, coherent allocation lease
        // and single Map. Small draws, indexed-output comparison, borrowed/capture
        // routes and geometry-dependent compute consumers stay synchronous.
        if (worker_cpu_upload_enabled && !indexed_cpu_output_enabled && vertex_size >= 65536 &&
            scheduler.HasWorkerThread() && !cpu_bridge.ready && !compute_packet && !vertex_capture &&
            !ready_vertex_attempt && regs.pipeline.use_gs == Pica::PipelineRegs::UseGS::No &&
            regs.pipeline.triangle_topology == TriangleTopology::List && vertex_count % 3 == 0)
            ordinary_worker_mapping = stream_buffer.SnapshotDeferredMapping(vertex_size);
    }

    const auto draw_rect = fb_helper.DrawRect();
    // Configure viewport and scissor
    const auto viewport = fb_helper.Viewport();
    pipeline_info.dynamic_info.viewport = Common::Rectangle<s32>{
        viewport.x,
        viewport.y,
        viewport.x + viewport.width,
        viewport.y + viewport.height,
    };
    pipeline_info.dynamic_info.scissor = draw_rect;
    // CodexAstraLocal: Include clipping uses the same transformed bounds as the
    // fragment shader (+1 endpoints, flip and subrect origin). Keep shader clipping
    // and original pass area. Exclude mode cannot be expressed by one rectangle.
    if (include_scissor &&
        regs.rasterizer.scissor_test.mode == Pica::RasterizerRegs::ScissorMode::Include) {
        const s32 left = std::clamp<s32>(scissor_x1, draw_rect.left, draw_rect.right);
        const s32 right = std::clamp<s32>(scissor_x2, left, draw_rect.right);
        const s32 bottom = std::clamp<s32>(scissor_y1, draw_rect.bottom, draw_rect.top);
        const s32 top = std::clamp<s32>(scissor_y2, bottom, draw_rect.top);
        // CodexAstraLocal TEST-ONLY LOG: Count actual bound reduction rather
        // than treating entry to this branch as saved pixel work. Remove these
        // aggregate counters after scissor benefit is hardware-qualified.
        const u64 before = u64{draw_rect.GetWidth()} * draw_rect.GetHeight();
        const u64 after = u64{static_cast<u32>(right - left)} * static_cast<u32>(top - bottom);
        scissor_area_before += before;
        scissor_area_after += after;
        if (before == after) {
            ++scissor_no_change;
        } else {
            pipeline_info.dynamic_info.scissor = {static_cast<u32>(left), static_cast<u32>(top),
                                                 static_cast<u32>(right), static_cast<u32>(bottom)};
            ++narrowed_scissors;
            if (!after) ++scissor_empty;
        }
    }

    // AstraEH: Prepare/bind the native pipeline before recording its timestamp.
    // This prevents an initial compilation stall being mistaken for slow GPU math.
    // Queries must be reset outside a render pass; only measured test routes split it.
    if (compute_rect && compute_packet)
        timing_slot = compute_rect->ReserveSample(false, compute_packet->PixelCount());
    // CodexAstraLocal: Carry the selected optional owner through to its actual
    // post-draw stamp; selecting a handle does not establish a queued draw.
    PipelineCache::CpuFragmentToken cpu_fragment_use{};
    const bool prebound = timing_slot >= 0;
    if (prebound) {
        // CodexAstraUlt-2 TEST-ONLY LOG: Separate selector query-reset breaks
        // from real compute dispatches; remove after pass qualification.
        renderpass_cache.EndRendering(PassEndReason::ComputeProbe);
        // CodexAstraLocal: Only an actual CPU draw carries this software ABI token;
        // hardware prebinding cannot request the independent CPU-fragment bank.
        pipeline_cache.BindPipeline(pipeline_info, true, cpu_bridge.ready, true, nullptr,
                                    accelerate ? nullptr : &software_layout, &cpu_fragment_use);
        compute_rect->BeginSample(timing_slot);
    }
    // CodexAstraLocal: Source shadow/storage hazards revoke containment even
    // when the destination itself is an ordinary color attachment.
    const auto texture_type = regs.texturing.texture0.type.Value();
    const bool reads_storage = regs.lighting.config0.enable_shadow ||
        texture_type == Pica::TexturingRegs::TextureConfig::Shadow2D ||
        texture_type == Pica::TexturingRegs::TextureConfig::ShadowCube;
    renderpass_cache.BeginRendering(framebuffer, draw_rect, reads_storage);

    // AstraPro: Sample synchronized state, not a preflight's stale dynamic info.
    // Only every 4096th completed preparation reads a clock, with a five-second
    // ceiling. No queue flush, GPU readback, render-pass split or per-draw text.
    if (((++diagnostic_draws) & 4095U) == 0) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= next_draw_snapshot) {
            next_draw_snapshot = now + std::chrono::seconds{5};
            // AstraPro Log Line: Sparse state evidence, not a GPU timing/sample
            // of a confirmed bad frame. Guest addresses identify render targets.
            LOG_INFO(Render_Vulkan,
                     "Uberhar draw snapshot: schema=1 title={:016X} ordinal={} "
                     "accelerated={} ready_attempt={} pipeline={:016X} stages={} "
                     "topology={} vertices={} lighting={} shadow={} clip={} flip={} "
                     "viewport=[{},{},{},{}] scissor=[{},{},{},{}] "
                     "color_addr={:08X} depth_addr={:08X} output_mask={:04X} "
                     "input_count={} fixed_max_bytes={} ordinary_gpu_draws={} "
                     "ordinary_gpu_vertices={} depth_exit_invalidated={} depth_exit_read_only={} "
                     "sample=host_state_not_gpu_output",
                     pipeline_cache.GetProgramID(), diagnostic_draws, accelerate,
                     ready_vertex_attempt, ready_vertex_pipeline ? ready_vertex_pipeline->Key() : 0,
                     ready_vertex_pipeline ? ready_vertex_pipeline->ShaderStageMask() : 0,
                     static_cast<u32>(regs.pipeline.triangle_topology.Value()),
                     regs.pipeline.num_vertices, !regs.lighting.disable, shadow_rendering,
                     vs_data.enable_clip1, vs_data.flip_viewport,
                     viewport.x, viewport.y, viewport.width, viewport.height,
                     scissor_x1, scissor_y1, scissor_x2, scissor_y2,
                     regs.framebuffer.framebuffer.GetColorBufferPhysicalAddress(),
                     regs.framebuffer.framebuffer.GetDepthBufferPhysicalAddress(),
                     regs.vs.output_mask.Value(), regs.vs.max_input_attribute_index.Value() + 1,
                     fixed_attribute_max_bytes, ordinary_gpu_draws, ordinary_gpu_vertices,
                     res_cache.GetFramebufferDepthInvalidationStats().invalidated,
                     res_cache.GetFramebufferDepthInvalidationStats().read_only);
        }
    }

    // Draw the vertex batch
    bool succeeded = true;
    bool indexed_cpu_draw = false;
    if (accelerate) {
        succeeded = AccelerateDrawBatchInternal(is_indexed);
    } else {
        // AstraEH: A ready bridge bypasses creation of an unnecessary CPU-specialized PSO.
        if (!prebound)
            // CodexAstraLocal: CPU assembly has already produced HardwareVertex;
            // optional ready fragment selection keeps this exact upload/layout.
            pipeline_cache.BindPipeline(pipeline_info, true, cpu_bridge.ready, true, nullptr,
                                        &software_layout, &cpu_fragment_use);

        // CodexAstraLocal: A pass change may have submitted since reservation.
        // Keep the original bytes and stamp their allocation after final binding.
        if (deferred) {
            // CodexAstraLocal: Producer stamps the actual draw tick. The ordered
            // recorder waits only independently published CPU work, copies exact
            // coherent bytes, then records its draw before eventual QueueSubmit.
            auto upload = stream_buffer.CommitDeferredUpload(*deferred_mapping);
            if (!upload)
                throw VideoCore::ShaderRecoveryError{};
            scheduler.Record([upload = std::move(*upload), deferred, vertex_count]
                             (vk::CommandBuffer cmdbuf) {
                // CodexAstraLocal: HardwareBytes performs the single completion
                // wait and typed failure check; do not lock the ticket twice.
                if (!upload.Publish(deferred->HardwareBytes()))
                    throw VideoCore::ShaderRecoveryError{};
                cmdbuf.bindVertexBuffers(0, upload.Handle(), upload.Offset());
                cmdbuf.draw(vertex_count, 1, 0, 0);
            });
        } else {
            // CodexAstraLocal: Preserve all expanded consumers. Only ordinary
            // complete-list CPU output with the trivial VS/no GS can use exact
            // packed-record reuse; a ready CPU-fragment token is known only now.
            // The earlier single Map reserved the expanded upper bound. Unique
            // vertices and aligned indices share it and commit at this final tick.
            bool queued_worker_upload = false;
            if (ordinary_worker_mapping) {
                // CodexAstraLocal: Swapping transfers the already packed bytes;
                // no ownership memcpy or unbounded replacement allocation occurs.
                // A busy/full optional pool falls through without changing source.
                const bool sample = (++worker_upload_attempts & 63U) == 1;
                const auto owner_start = sample ? std::chrono::steady_clock::now() :
                                                 std::chrono::steady_clock::time_point{};
                auto lease = owned_vertex_upload.TryAcquire(vertex_batch);
                if (sample) {
                    ++worker_upload_owner_samples;
                    worker_upload_owner_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now() - owner_start).count();
                }
                if (lease) {
                    auto upload = stream_buffer.CommitDeferredUpload(*ordinary_worker_mapping);
                    if (!upload) throw VideoCore::ShaderRecoveryError{};
                    scheduler.Record([upload = std::move(*upload), lease = std::move(lease),
                                      vertex_count, sample](vk::CommandBuffer cmdbuf) {
                        const auto start = sample ? std::chrono::steady_clock::now() :
                                                    std::chrono::steady_clock::time_point{};
                        const bool published = upload.Publish(lease.Bytes());
                        const auto ns = sample ? static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                            std::chrono::steady_clock::now() - start).count()) : 0;
                        lease.Published(published, sample, ns);
                        if (!published) throw VideoCore::ShaderRecoveryError{};
                        cmdbuf.bindVertexBuffers(0, upload.Handle(), upload.Offset());
                        cmdbuf.draw(vertex_count, 1, 0, 0);
                    });
                    queued_worker_upload = true;
                }
            }
            if (!queued_worker_upload) {
                CpuOutputUpload upload{vertex_size, 0, false};
                if (indexed_cpu_output_enabled) {
                    // CodexAstraLocal: cpu_fragment_use owns a graphics PSO with
                    // this same trivial-VS/88-byte ABI, not a CPU pixel consumer.
                    // Its normal post-enqueue lifetime stamp remains below.
                    const bool eligible = !cpu_bridge.ready && !compute_packet &&
                        !vertex_capture && !ready_vertex_attempt &&
                        regs.pipeline.use_gs == Pica::PipelineRegs::UseGS::No &&
                        regs.pipeline.triangle_topology == TriangleTopology::List;
                    upload = UploadCpuOutput({vertex_data, vertex_size}, eligible);
                } else {
                    std::memcpy(vertex_data, vertex_batch.data(), vertex_size);
                }
                stream_buffer.Commit(upload.bytes);
                indexed_cpu_draw = upload.indexed;
                if (upload.indexed) {
                    ASSERT((vertex_offset + upload.index_offset) % sizeof(u16) == 0);
                    scheduler.Record([this, offset = vertex_offset,
                                      index_offset = vertex_offset + upload.index_offset, vertex_count]
                                     (vk::CommandBuffer cmdbuf) {
                        cmdbuf.bindVertexBuffers(0, stream_buffer.Handle(), offset);
                        cmdbuf.bindIndexBuffer(stream_buffer.Handle(), index_offset, vk::IndexType::eUint16);
                        cmdbuf.drawIndexed(vertex_count, 1, 0, 0, 0);
                    });
                } else {
                    scheduler.Record([this, offset = vertex_offset, vertex_count](vk::CommandBuffer cmdbuf) {
                        cmdbuf.bindVertexBuffers(0, stream_buffer.Handle(), offset);
                        cmdbuf.draw(vertex_count, 1, 0, 0);
                    });
                }
            }
        }
        // CodexAstraUlt-2 TEST-ONLY LOG: All CPU upload/index paths queue exactly
        // one draw here. Count before the observer; remove after qualification.
        renderpass_cache.RecordPassDraw(PassCounters::Kind::Framebuffer);
        // CodexAstraLocal TEST-ONLY LOG: Both CPU upload paths reach one actual draw;
        // remove this association after the GPU-cost comparison is complete.
        renderpass_cache.RecordDiagnosticDraw(
            pipeline_cache, regs.framebuffer.framebuffer.GetColorBufferPhysicalAddress(),
            regs.framebuffer.framebuffer.GetDepthBufferPhysicalAddress());
        // CodexAstraLocal: Ordinary and deferred CPU draws both consumed the
        // cached ranges at this final tick, after pass/bind/geometry flushes.
        MarkCachedShaderBuffersUsed();
        // CodexAstraLocal: Stamp after actual draw enqueue so optional pipeline
        // ownership covers recorded GPU use, beyond the earlier selection.
        if (cpu_fragment_use) pipeline_cache.CompleteReadyCpuDraw(cpu_fragment_use);
    }

    // AstraEH: This sample covers the native draw's GPU work, not its compilation wait.
    if (compute_rect)
        compute_rect->EndSample(timing_slot);
    // AstraPro: No draw occurred on a rejected ready-pipeline binding. Keep the
    // CPU retry's original framebuffer ownership; previously queued uploads are inert.
    if (!succeeded && ready_vertex_attempt)
        fb_helper.CancelInvalidation();
    if (succeeded) {
        using Route = VideoCore::FrameWorkloadCensus::Route;
        RecordWorkloadDraw(fb_helper, (accelerate && is_indexed) || indexed_cpu_draw,
            accelerate ? regs.pipeline.num_vertices : vertex_count,
            accelerate ? (ready_vertex_attempt ? Route::ReadyGpuVertex : Route::GpuVertex)
                       : Route::CpuVertexUnclassified);
    }
    vertex_batch.clear();
    return succeeded;
}

// CodexAstraLocal: Graphics bindings retain feedback resolution and deferred descriptor writes.
void RasterizerVulkan::SyncTextureUnits(const Framebuffer* framebuffer) {
    using TextureType = Pica::TexturingRegs::TextureConfig::TextureType;

    const auto pica_textures = regs.texturing.GetTextures();
    // CodexAstraLocal: Defer descriptor allocation until the graphics consumer; retain cache/feedback preparation.
    pipeline_cache.BeginImageBindings(DescriptorHeapType::Texture);
    const auto bind = [&](u32 index, vk::ImageView view, vk::Sampler sampler) {
        pipeline_cache.StageTexture(index, 0, view, sampler);
    };

    for (u32 texture_index = 0; texture_index < pica_textures.size(); ++texture_index) {
        const auto& texture = pica_textures[texture_index];

        // If the texture unit is disabled bind a null surface to it
        if (!texture.enabled) {
            switch (texture.config.type.Value()) {
            case TextureType::TextureCube:
            case TextureType::ShadowCube: {
                Surface& null_surface = res_cache.GetSurface(VideoCore::NULL_SURFACE_CUBE_ID);
                const Sampler& null_sampler = res_cache.GetSampler(VideoCore::NULL_SURFACE_CUBE_ID);
                bind(texture_index, null_surface.ImageView(), null_sampler.Handle());
                break;
            }
            default: {
                Surface& null_surface = res_cache.GetSurface(VideoCore::NULL_SURFACE_ID);
                const Sampler& null_sampler = res_cache.GetSampler(VideoCore::NULL_SURFACE_ID);
                bind(texture_index, null_surface.ImageView(), null_sampler.Handle());
                break;
            }
            }
            continue;
        }

        // Handle special tex0 configurations
        if (texture_index == 0) {
            switch (texture.config.type.Value()) {
            case TextureType::Shadow2D: {
                Surface& surface = res_cache.GetTextureSurface(texture);
                Sampler& sampler = res_cache.GetSampler(texture.config);
                surface.flags |= VideoCore::SurfaceFlagBits::ShadowSource;
                bind(texture_index, surface.StorageView(), sampler.Handle());
                continue;
            }
            case TextureType::ShadowCube: {
                BindShadowCube(texture);
                continue;
            }
            case TextureType::TextureCube: {
                BindTextureCube(texture);
                continue;
            }
            default:
                break;
            }
        }

        // Bind the texture provided by the rasterizer cache
        Surface& surface = res_cache.GetTextureSurface(texture);
        Sampler& sampler = res_cache.GetSampler(texture.config);
        const vk::ImageView color_view = framebuffer->ImageView(SurfaceType::Color);
        const auto sampled_view = surface.FramebufferView();
        const bool is_feedback_loop = color_view == sampled_view;
        const vk::ImageView texture_view =
            is_feedback_loop ? surface.CopyImageView() : surface.ImageView();
        bind(texture_index, texture_view, sampler.Handle());
    }
}

void RasterizerVulkan::SyncUtilityTextures(const Framebuffer* framebuffer) {
    const bool shadow_writing = regs.framebuffer.IsShadowRendering();
    bool shadow_reading = regs.lighting.config0.enable_shadow;
    // Ensure the shadow-texture slot is actually enabled
    if (shadow_reading) {
        const u32 shadow_texture_unit = regs.lighting.config0.shadow_selector.Value();
        const auto shadow_texture = regs.texturing.GetTextures()[shadow_texture_unit];
        shadow_reading &= shadow_texture.enabled;
    }

    // CodexAstraLocal: Preserve the shadow binding plus the null normal-map binding.
    pipeline_cache.BeginImageBindings(DescriptorHeapType::Utility);
    // CodexAstraLocal: Every new/reused utility set retains the declared null
    // normal-map binding; constructor initialization alone cannot cover new sets.
    auto& normal_surface = res_cache.GetSurface(VideoCore::NULL_SURFACE_ID);
    auto& normal_sampler = res_cache.GetSampler(VideoCore::NULL_SAMPLER_ID);
    pipeline_cache.StageUtilityNormal(normal_surface.ImageView(), normal_sampler.Handle());

    // Reading and writing are mutually exclusive
    assert(!(shadow_writing && shadow_reading));

    if (shadow_writing) {
        pipeline_cache.StageUtility(framebuffer->ImageView(SurfaceType::Color));
    } else if (shadow_reading) {
        const u32 shadow_texture_unit = regs.lighting.config0.shadow_selector.Value();
        const auto shadow_texture = regs.texturing.GetTextures()[shadow_texture_unit];
        Surface& shadow_surface = res_cache.GetTextureSurface(shadow_texture);
        pipeline_cache.StageUtility(shadow_surface.StorageView());
    } else {
        Surface& null_surface = res_cache.GetSurface(VideoCore::NULL_SURFACE_ID);
        pipeline_cache.StageUtility(null_surface.StorageView());
    }
}

void RasterizerVulkan::BindShadowCube(const Pica::TexturingRegs::FullTextureConfig& texture) {
    using CubeFace = Pica::TexturingRegs::CubeFace;
    auto info = Pica::Texture::TextureInfo::FromPicaRegister(texture.config, texture.format);
    constexpr std::array faces = {
        CubeFace::PositiveX, CubeFace::NegativeX, CubeFace::PositiveY,
        CubeFace::NegativeY, CubeFace::PositiveZ, CubeFace::NegativeZ,
    };

    Sampler& sampler = res_cache.GetSampler(texture.config);

    for (CubeFace face : faces) {
        const u32 binding = static_cast<u32>(face);
        info.physical_address = regs.texturing.GetCubePhysicalAddress(face);

        const VideoCore::SurfaceId surface_id = res_cache.GetTextureSurface(info);
        Surface& surface = res_cache.GetSurface(surface_id);
        surface.flags |= VideoCore::SurfaceFlagBits::ShadowSource;
        // CodexAstraLocal: Preserve each graphics shadow array element and typed view.
        pipeline_cache.StageTexture(0, binding, surface.StorageView(), sampler.Handle());
    }
}

void RasterizerVulkan::BindTextureCube(const Pica::TexturingRegs::FullTextureConfig& texture) {
    using CubeFace = Pica::TexturingRegs::CubeFace;
    const VideoCore::TextureCubeConfig config = {
        .px = regs.texturing.GetCubePhysicalAddress(CubeFace::PositiveX),
        .nx = regs.texturing.GetCubePhysicalAddress(CubeFace::NegativeX),
        .py = regs.texturing.GetCubePhysicalAddress(CubeFace::PositiveY),
        .ny = regs.texturing.GetCubePhysicalAddress(CubeFace::NegativeY),
        .pz = regs.texturing.GetCubePhysicalAddress(CubeFace::PositiveZ),
        .nz = regs.texturing.GetCubePhysicalAddress(CubeFace::NegativeZ),
        .width = texture.config.width,
        .levels = texture.config.lod.max_level + 1,
        .format = texture.format,
    };

    Surface& surface = res_cache.GetTextureCube(config);
    Sampler& sampler = res_cache.GetSampler(texture.config);
    // CodexAstraLocal: Preserve the graphics cube view and sampler.
    pipeline_cache.StageTexture(0, 0, surface.ImageView(), sampler.Handle());
}

void RasterizerVulkan::FlushAll() {
    // CodexAstraLocal: A full guest-memory materialization can expose any
    // omitted range. Report the hazard rather than silently calling it valid.
    ObserveOmittedEyeRead(0, u64{1} << 32);
    res_cache.FlushAll();
}

void RasterizerVulkan::FlushRegion(PAddr addr, u32 size) {
    ObserveOmittedEyeRead(addr, size);
    res_cache.FlushRegion(addr, size);
}

void RasterizerVulkan::InvalidateRegion(PAddr addr, u32 size) {
    res_cache.InvalidateRegion(addr, size);
}

void RasterizerVulkan::FlushAndInvalidateRegion(PAddr addr, u32 size) {
    ObserveOmittedEyeRead(addr, size);
    res_cache.FlushRegion(addr, size);
    res_cache.InvalidateRegion(addr, size);
}

void RasterizerVulkan::ClearAll(bool flush) {
    if (flush) ObserveOmittedEyeRead(0, u64{1} << 32);
    res_cache.ClearAll(flush);
}

bool RasterizerVulkan::AccelerateDisplayTransfer(const Pica::DisplayTransferConfig& config) {
    ObserveOmittedEyeRead(config.GetPhysicalInputAddress(),
                         u64{config.input_width.Value()} * config.input_height.Value() * 4);
    return res_cache.AccelerateDisplayTransfer(config);
}

bool RasterizerVulkan::AccelerateTextureCopy(const Pica::DisplayTransferConfig& config) {
    // CodexAstraLocal: Source rows may be separated by gaps. Use u64 for the
    // complete envelope so a final row beyond copy.size cannot evade detection.
    const u64 bytes = config.texture_copy.size & ~u32{15};
    const u64 width = u64{config.texture_copy.input_width.Value()} * 16;
    const u64 gap = u64{config.texture_copy.input_gap.Value()} * 16;
    const u64 rows = width ? (bytes + width - 1) / width : 0;
    ObserveOmittedEyeRead(config.GetPhysicalInputAddress(),
                         bytes + (rows > 1 ? (rows - 1) * gap : 0));
    return res_cache.AccelerateTextureCopy(config);
}

bool RasterizerVulkan::AccelerateFill(const Pica::MemoryFillConfig& config) {
    return res_cache.AccelerateFill(config);
}

bool RasterizerVulkan::AccelerateDisplay(const Pica::FramebufferConfig& config,
                                         PAddr framebuffer_addr, u32 pixel_stride,
                                         ScreenInfo& screen_info) {
    if (framebuffer_addr == 0) [[unlikely]] {
        return false;
    }

    VideoCore::SurfaceParams src_params;
    src_params.addr = framebuffer_addr;
    src_params.width = std::min(config.width.Value(), pixel_stride);
    src_params.height = config.height;
    src_params.stride = pixel_stride;
    src_params.is_tiled = false;
    src_params.pixel_format = VideoCore::PixelFormatFromGPUPixelFormat(config.color_format);
    src_params.UpdateParams();

    const auto [src_surface_id, src_rect] =
        res_cache.GetSurfaceSubRect(src_params, VideoCore::ScaleMatch::Ignore, true);

    if (!src_surface_id) {
        return false;
    }

    Surface& src_surface = res_cache.GetSurface(src_surface_id);
    const u32 scaled_width = src_surface.GetScaledWidth();
    const u32 scaled_height = src_surface.GetScaledHeight();

    screen_info.texcoords = Common::Rectangle<f32>(
        (float)src_rect.bottom / (float)scaled_height, (float)src_rect.left / (float)scaled_width,
        (float)src_rect.top / (float)scaled_height, (float)src_rect.right / (float)scaled_width);

    screen_info.image_view = src_surface.ImageView();

    return true;
}

void RasterizerVulkan::MakeSoftwareVertexLayout() {
    constexpr std::array sizes = {4, 4, 2, 2, 2, 1, 4, 3};

    software_layout = VertexLayout{
        .binding_count = 1,
        .attribute_count = 8,
    };

    for (u32 i = 0; i < software_layout.binding_count; i++) {
        VertexBinding& binding = software_layout.bindings[i];
        binding.binding.Assign(i);
        binding.fixed.Assign(0);
        binding.byte_count.Assign(sizeof(HardwareVertex));
    }

    u32 offset = 0;
    for (u32 i = 0; i < 8; i++) {
        VertexAttribute& attribute = software_layout.attributes[i];
        attribute.binding.Assign(0);
        attribute.location.Assign(i);
        attribute.offset.Assign(offset);
        attribute.type.Assign(Pica::PipelineRegs::VertexAttributeFormat::FLOAT);
        attribute.size.Assign(sizes[i]);
        offset += sizes[i] * sizeof(float);
    }
}

void RasterizerVulkan::SyncAndUploadLUTsLF() {
    constexpr std::size_t max_size =
        sizeof(Common::Vec2f) * 256 * Pica::LightingRegs::NumLightingSampler +
        sizeof(Common::Vec2f) * 128; // fog

    if (!pica.lighting.lut_dirty && !pica.fog.lut_dirty) {
        return;
    }

    std::size_t bytes_used = 0;
    auto [buffer, offset, invalidate] = texture_lf_buffer.Map(max_size, sizeof(Common::Vec4f));

    if (invalidate) {
        pica.lighting.lut_dirty = pica.lighting.LutAllDirty;
        pica.fog.lut_dirty = true;
    }

    // Sync the lighting luts
    while (pica.lighting.lut_dirty) {
        u32 index = std::countr_zero(pica.lighting.lut_dirty);
        pica.lighting.lut_dirty &= ~(1 << index);

        Common::Vec2f* new_data = reinterpret_cast<Common::Vec2f*>(buffer + bytes_used);
        const auto& source_lut = pica.lighting.luts[index];
        for (u32 i = 0; i < source_lut.size(); i++) {
            new_data[i] = {source_lut[i].ToFloat(), source_lut[i].DiffToFloat()};
        }
        fs_data.lighting_lut_offset[index / 4][index % 4] =
            static_cast<int>((offset + bytes_used) / sizeof(Common::Vec2f));
        fs_data_dirty = true;
        bytes_used += source_lut.size() * sizeof(Common::Vec2f);
    }

    // Sync the fog lut
    if (pica.fog.lut_dirty) {
        Common::Vec2f* new_data = reinterpret_cast<Common::Vec2f*>(buffer + bytes_used);
        for (u32 i = 0; i < pica.fog.lut.size(); i++) {
            new_data[i] = {pica.fog.lut[i].ToFloat(), pica.fog.lut[i].DiffToFloat()};
        }
        fs_data.fog_lut_offset = static_cast<int>((offset + bytes_used) / sizeof(Common::Vec2f));
        fs_data_dirty = true;
        bytes_used += pica.fog.lut.size() * sizeof(Common::Vec2f);
        pica.fog.lut_dirty = false;
    }

    texture_lf_buffer.Commit(static_cast<u32>(bytes_used));
}

void RasterizerVulkan::SyncAndUploadLUTs() {
    const auto& proctex = pica.proctex;
    constexpr std::size_t max_size =
        sizeof(Common::Vec2f) * 128 * 3 + // proctex: noise + color + alpha
        sizeof(Common::Vec4f) * 256 +     // proctex
        sizeof(Common::Vec4f) * 256;      // proctex diff

    if (!pica.proctex.lut_dirty) {
        return;
    }

    std::size_t bytes_used = 0;
    auto [buffer, offset, invalidate] = texture_buffer.Map(max_size, sizeof(Common::Vec4f));

    if (invalidate) {
        pica.proctex.table_dirty = pica.proctex.TableAllDirty;
    }

    // helper function for SyncProcTexNoiseLUT/ColorMap/AlphaMap
    const auto sync_proctex_value_lut =
        [&](const std::array<Pica::PicaCore::ProcTex::ValueEntry, 128>& lut, int& lut_offset) {
            Common::Vec2f* new_data = reinterpret_cast<Common::Vec2f*>(buffer + bytes_used);
            for (u32 i = 0; i < lut.size(); i++) {
                new_data[i] = {lut[i].ToFloat(), lut[i].DiffToFloat()};
            }
            lut_offset = static_cast<int>((offset + bytes_used) / sizeof(Common::Vec2f));
            fs_data_dirty = true;
            bytes_used += lut.size() * sizeof(Common::Vec2f);
        };

    // Sync the proctex noise lut
    if (pica.proctex.noise_lut_dirty) {
        sync_proctex_value_lut(proctex.noise_table, fs_data.proctex_noise_lut_offset);
    }

    // Sync the proctex color map
    if (pica.proctex.color_map_dirty) {
        sync_proctex_value_lut(proctex.color_map_table, fs_data.proctex_color_map_offset);
    }

    // Sync the proctex alpha map
    if (pica.proctex.alpha_map_dirty) {
        sync_proctex_value_lut(proctex.alpha_map_table, fs_data.proctex_alpha_map_offset);
    }

    // Sync the proctex lut
    if (pica.proctex.lut_dirty) {
        Common::Vec4f* new_data = reinterpret_cast<Common::Vec4f*>(buffer + bytes_used);
        for (u32 i = 0; i < proctex.color_table.size(); i++) {
            new_data[i] = proctex.color_table[i].ToVector() / 255.0f;
        }
        fs_data.proctex_lut_offset =
            static_cast<int>((offset + bytes_used) / sizeof(Common::Vec4f));
        fs_data_dirty = true;
        bytes_used += proctex.color_table.size() * sizeof(Common::Vec4f);
    }

    // Sync the proctex difference lut
    if (pica.proctex.diff_lut_dirty) {
        Common::Vec4f* new_data = reinterpret_cast<Common::Vec4f*>(buffer + bytes_used);
        for (u32 i = 0; i < proctex.color_diff_table.size(); i++) {
            new_data[i] = proctex.color_diff_table[i].ToVector() / 255.0f;
        }
        fs_data.proctex_diff_lut_offset =
            static_cast<int>((offset + bytes_used) / sizeof(Common::Vec4f));
        fs_data_dirty = true;
        bytes_used += proctex.color_diff_table.size() * sizeof(Common::Vec4f);
    }

    pica.proctex.table_dirty = 0;

    texture_buffer.Commit(static_cast<u32>(bytes_used));
}

void RasterizerVulkan::UploadUniforms(bool accelerate_draw) {
    const bool sync_vs_pica = accelerate_draw && pica.vs_setup.uniforms_dirty;
    if (!sync_vs_pica && !vs_data_dirty && !fs_data_dirty) {
        return;
    }

    const u32 uniform_size =
        uniform_size_aligned_vs_pica + uniform_size_aligned_vs + uniform_size_aligned_fs;
    auto [uniforms, offset, invalidate] =
        uniform_buffer.Map(uniform_size, uniform_buffer_alignment);

    u32 used_bytes = 0;

    if (vs_data_dirty || invalidate) {
        std::memcpy(uniforms + used_bytes, &vs_data, sizeof(vs_data));
        pipeline_cache.UpdateRange(1, offset + used_bytes);
        vs_data_dirty = false;
        used_bytes += uniform_size_aligned_vs;
    }

    if (fs_data_dirty || invalidate) {
        std::memcpy(uniforms + used_bytes, &fs_data, sizeof(fs_data));
        pipeline_cache.UpdateRange(2, offset + used_bytes);
        fs_data_dirty = false;
        used_bytes += uniform_size_aligned_fs;
    }

    if (sync_vs_pica || invalidate) {
        VSPicaUniformData vs_uniforms;
        vs_uniforms.SetFromRegs(pica.vs_setup);
        std::memcpy(uniforms + used_bytes, &vs_uniforms, sizeof(vs_uniforms));
        pipeline_cache.UpdateRange(0, offset + used_bytes);
        pica.vs_setup.uniforms_dirty = false;
        used_bytes += uniform_size_aligned_vs_pica;
    }

    uniform_buffer.Commit(used_bytes);
}

// CodexAstraLocal: These three rings retain clean offsets between draws. Their
// own wrap paths invalidate and refresh every cached block before its next use;
// geometry and staging buffers continue to use their existing per-upload watches.
void RasterizerVulkan::MarkCachedShaderBuffersUsed() {
    uniform_buffer.MarkDrawUse();
    texture_buffer.MarkDrawUse();
    texture_lf_buffer.MarkDrawUse();
}

void RasterizerVulkan::SwitchDiskResources(u64 title_id) {
    // CodexAstraLocal: A rights switch closes stale title identity before
    // another draw, while the initializer refuses to reread or rearm.
    InitializeVertexCapture(title_id);
    std::atomic_bool stop_loading = false;

    if (switch_disk_resources_callback) {
        switch_disk_resources_callback(VideoCore::LoadCallbackStage::Prepare, 0, 0, "");
    }

    pipeline_cache.SetAccurateMul(accurate_mul);
    pipeline_cache.SwitchCache(title_id, stop_loading, switch_disk_resources_callback);

    if (switch_disk_resources_callback) {
        switch_disk_resources_callback(VideoCore::LoadCallbackStage::Complete, 0, 0, "");
    }
}

void RasterizerVulkan::InitializeVertexCapture(u64 title) noexcept {
    // CodexAstraLocal: Disabled modes do no diagnostic filesystem work. Cold
    // load and later GSP switches cannot reread/rearm this renderer's request.
    // CodexAstraLocal: This immutable owner also guarantees the existing
    // destructor drain runs before capture publication; capture adds no wait.
    if (vertex_capture) {
        const auto activity = Common::UberharActivity::Capture();
        vertex_capture->ObserveIdentity(title, activity.run);
    }
    if (vertex_capture_initialized || !title || !compute_rect ||
        !Settings::UsesReadyGpuVertices(Settings::values.uberhar_test_mode.GetValue()))
        return;
    vertex_capture_initialized = true;
    const auto activity = Common::UberharActivity::Capture();
    vertex_capture = VertexCapture::Session::Load(title, activity.run, activity.token & 3U);
}

} // namespace Vulkan
