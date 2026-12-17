// Copyright 2023-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

#pragma once

#include <bitset>
#include <unordered_map> // AstraEH: Separate in-memory caches for experimental TEV fallbacks.
#include <unordered_set> // AstraEH: Bounded census of candidate fallback state dimensions.
#include "common/uberhar_activity.h" // AstraEH: Bounded phase-aware compilation accounting.

#include "video_core/rasterizer_interface.h"
#include "video_core/renderer_vulkan/uberhar_cache_diagnostics.h" // AstraEH: Startup inventory.
#include "video_core/renderer_vulkan/uberhar_pipeline_policy.h" // AstraEH: Admission reason counters.
#include "video_core/renderer_vulkan/uberhar_push_constants.h" // AstraEH: Exact worker-side uploads.
#include "video_core/renderer_vulkan/uberhar_tev_preparation.h" // AstraEH: Exact preparation reuse.
// CodexAstraLocal: Exact owner-side transport reuse is separate from family/PSO caching.
#include "video_core/renderer_vulkan/uberhar_dynamic_tev_preparation.h"
#include "video_core/renderer_vulkan/uberhar_wait_diagnostics.h" // AstraEH: Bounded worst waits.
#include "video_core/renderer_vulkan/vk_graphics_pipeline.h"
// CodexAstraLocal: Exact immutable image descriptors are finalized at the draw tick.
#include "video_core/renderer_vulkan/uberhar_image_descriptors.h"
#include "video_core/renderer_vulkan/uberhar_gpu_vertex_policy.h" // AstraPro: Ready-only gates.
#include "video_core/renderer_vulkan/vk_resource_pool.h"
#include "video_core/renderer_vulkan/vk_shader_disk_cache.h"
#include "video_core/shader/generator/glsl_fs_shader_gen.h" // AstraEH: Shared fallback ABI.
#include "video_core/shader/generator/pica_fs_config.h"
#include "video_core/shader/generator/profile.h"
#include "video_core/shader/generator/shader_gen.h"
// CodexAstraLocal: Fixed ownership and bounded automatic CPU PSO reuse.
#include "video_core/renderer_vulkan/uberhar_cpu_fragment_cache.h"
#include "video_core/renderer_vulkan/vk_vertex_capture.h" // CodexAstraLocal: Owned binding witness.

namespace Pica {
struct RegsInternal;
struct ShaderSetup;
} // namespace Pica

namespace Vulkan {

class Instance;
class Scheduler;
class RenderManager;
class DescriptorUpdateQueue;

enum class DescriptorHeapType : u32 {
    Buffer,
    Texture,
    Utility,
};

/**
 * Stores a collection of rasterizer pipelines used during rendering.
 */
class PipelineCache {
    static constexpr u32 NumRasterizerSets = 3;
    static constexpr u32 NumDescriptorHeaps = 3;
    static constexpr u32 NumDynamicOffsets = 3;

public:
    explicit PipelineCache(const Instance& instance, Scheduler& scheduler,
                           RenderManager& renderpass_cache, DescriptorUpdateQueue& update_queue);
    ~PipelineCache();

    // AstraEH: Startup compute preparation shares persisted driver data, not guest shader records.
    vk::PipelineCache DriverCache() const {
        return driver_pipeline_cache.get();
    }

    /// Acquires and binds a free descriptor set from the appropriate heap.
    vk::DescriptorSet Acquire(DescriptorHeapType type) {
        const u32 index = static_cast<u32>(type);
        const auto descriptor_set = descriptor_heaps[index].Commit();
        bound_descriptor_sets[index] = descriptor_set;
        return descriptor_set;
    }

    // CodexAstraLocal: Resource resolution remains in the rasterizer; these
    // pending writes do not borrow a pool slot across a possible submission.
    void BeginImageBindings(DescriptorHeapType type) {
        pending_images[static_cast<u32>(type) - 1].count = 0;
    }
    void StageTexture(u8 binding, u8 element, vk::ImageView view, vk::Sampler sampler) {
        pending_images[0].Append({sampler ? vk::DescriptorType::eCombinedImageSampler :
            vk::DescriptorType::eSampledImage, binding, element, view, sampler});
    }
    // CodexAstraLocal: Preserve the utility layout's second declared image.
    void StageUtilityNormal(vk::ImageView view, vk::Sampler sampler) {
        pending_images[1].Append({vk::DescriptorType::eCombinedImageSampler, 1, 0, view, sampler});
    }
    void StageUtility(vk::ImageView view) {
        pending_images[1].Append({vk::DescriptorType::eStorageImage, 0, 0, view, {}});
    }

    /// Sets the dynamic offset for the uniform buffer at binding
    void UpdateRange(u8 binding, u32 offset) {
        offsets[binding] = offset;
    }

    /// Loads the driver pipeline cache and the disk shader cache
    void LoadCache(const std::atomic_bool& stop_loading = std::atomic_bool{false},
                   const VideoCore::DiskResourceLoadCallback& callback = {});

    /// Switches the driver pipeline cache and the shader disk cache to the specified title
    void SwitchCache(u64 title_id, const std::atomic_bool& stop_loading = std::atomic_bool{false},
                     const VideoCore::DiskResourceLoadCallback& callback = {});

    // CodexAstraLocal: A draw-local generation token carries selection lifetime
    // through actual enqueue; the post-draw stamp covers recorded GPU use.
    using CpuFragmentToken = ReadyCpuBank::Token;
    void CompleteReadyCpuDraw(CpuFragmentToken token);
    // CodexAstraLocal: Stamp actual optional GPU draw enqueue, including a flush
    // between selection and draw, before allowing completed-tick retirement.
    void CompleteReadyGpuDraw(GraphicsPipeline* pipeline);
    void RetireReadyCpuAfterWorkerDrain();

    // CodexAstraLocal TEST-ONLY LOG: Command-worker-only view after a real draw;
    // selected fallback arbitration has already updated this actual binding.
    // Copy its immutable IDs before optional owners retire; remove with pass timing.
    const GraphicsPipeline* GetBoundDiagnosticPipeline() const noexcept { return bound_pipeline; }

    /// Binds a pipeline using the provided information
    // AstraEH: A ready CPU bridge may bind its generic pipeline directly; admitting
    // another GPU-vertex fallback is optional while the shared CPU route warms.
    // CodexAstraLocal: Only the explicit software-layout argument may request
    // the independent ready CPU-fragment route; other callers retain old routing.
    bool BindPipeline(PipelineInfo& info, bool wait_built = false,
                      GraphicsPipeline* ready_cpu_fallback = nullptr, bool allow_tev_build = true,
                      GraphicsPipeline* ready_gpu_vertex = nullptr,
                      const VertexLayout* cpu_vertex_layout = nullptr,
                      CpuFragmentToken* cpu_use = nullptr);

    // AstraPro: A conservative fragment preflight avoids speculative vertex
    // uploads while optional specialization is cold/pending. It cannot authorize
    // drawing: PrepareReadyGpuVertex rechecks the final synchronized draw state.
    bool ReadyGpuFragmentPreflight(const Pica::RegsInternal& regs,
                                   const Pica::Shader::UserConfig& user);
    // AstraPro: Nonblocking GPU promotion; a null result requires the full CPU
    // draw. Mandatory CPU-generic first-use handling remains independent.
    bool ReadyVertexShaders() const;
    GraphicsPipeline* PrepareReadyGpuVertex(const PipelineInfo& info);

    struct CpuBridgePreparation {
        GraphicsPipeline* ready{};
        bool preferred{};
    };
    // AstraEH: Called before any draw submission. A non-null result authorizes
    // the existing PICA CPU vertex path, with a compatible completed GPU pipeline.
    CpuBridgePreparation PrepareCpuFallback(const PipelineInfo& info,
                                            const VertexLayout& software_layout, u32 vertices);
    void RecordCpuBridgeVertices(u64 elapsed_ns, u32 vertices);

    Pica::Shader::Generator::ExtraVSConfig CalcExtraConfig(
        const Pica::Shader::Generator::PicaVSConfig& config);

    /// Binds a PICA decompiled vertex shader
    bool UseProgrammableVertexShader(const Pica::RegsInternal& regs, Pica::ShaderSetup& setup,
                                     const VertexLayout& layout);

    /// Binds a passthrough vertex shader
    void UseTrivialVertexShader();
    // CodexAstraLocal: Positive owner identity for exact CPU-output clipping;
    // requested mode alone cannot authorize removing a host triangle.
    bool UsesTrivialVertexPipeline() const;

    /// Binds a PICA decompiled geometry shader
    bool UseFixedGeometryShader(const Pica::RegsInternal& regs);

    /// Binds a passthrough geometry shader
    void UseTrivialGeometryShader();

    /// Binds a fragment shader generated from PICA state
    void UseFragmentShader(const Pica::RegsInternal& regs, const Pica::Shader::UserConfig& user,
                           bool preparing_ready_gpu = false, u64 register_generation = 0);

    // CodexAstraLocal TEST-ONLY LOG: Remove after pure preparation reuse is qualified.
    u64 fragment_config_builds{}, fragment_config_reuses{};

    /// Gets the current program ID
    u64 GetProgramID() const {
        return current_program_id;
    }

    void SetProgramID(u64 program_id) {
        current_program_id = program_id;
    }

    void SetAccurateMul(bool accurate_mul);

    // CodexAstraLocal: Explicit scratch diagnostics copy the same immutable
    // shader capabilities/options used by this owner, without changing preparation.
    const Pica::Shader::Profile& ShaderProfile() const {
        return profile;
    }

    // CodexAstraLocal: Called only after a successful optional-ready bind.
    std::optional<VertexCapture::BindingState> CaptureVertexBinding(const Pica::RegsInternal& regs,
        Pica::ShaderSetup& setup, const PipelineInfo& info, u64 pipeline_key) noexcept;

private:
    // CodexAstraLocal: Materialize only for a live generic/static consumer; a
    // ready full fragment must not pay for controls it cannot read.
    void EnsureDynamicTevState();
    // CodexAstraLocal: Last potentially flushing preparation precedes this resolve.
    void ResolveImageBindings();
    // CodexAstraUlt: One gate covers optional fragment warming, binding and transport;
    // mandatory unsupported-state recovery continues through UseFragmentShader independently.
    bool PreferReadySpecializedFragment(const Pica::Shader::UserConfig& user) const;

    // CodexAstraLocal: Optional CPU-fragment selection requires a completed generic
    // draw and the caller's real software layout. Failure changes no draw state.
    GraphicsPipeline* PrepareReadyCpuFragment(PipelineInfo& info, GraphicsPipeline* generic,
                                              const VertexLayout& software_layout, CpuFragmentToken* cpu_use, bool* partial_use) noexcept;

    // AstraEH: Only the serial TEV worker reads/writes generic modules; reports use atomics.
    // AstraEH: Compiler workers receive the exact options/path captured with their profile.
    std::vector<u32> LoadOrCompileTevModule(std::string_view source, bool disable_optimizer,
                                            bool persistent, const std::string& directory);
    std::atomic<u64> generic_module_hits{}, generic_module_misses{}, generic_module_rejected{},
        generic_module_write_failures{};
    friend ShaderDiskCache;

    /// Loads the driver pipeline cache
    void LoadDriverPipelineDiskCache(const std::atomic_bool& stop_loading = std::atomic_bool{false},
                                     const VideoCore::DiskResourceLoadCallback& callback = {});

    /// Stores the generated pipeline cache
    void SaveDriverPipelineDiskCache();
    // CodexAstraLocal: A driver switch retains independent UUID-compatible blobs.
    std::string DriverCachePath(u64 title) const;
    // FableAi: Generic modules and the driver's compiled generic pipelines are kept once
    // for all games under this name instead of a title ID (see the .cpp for why).
    static constexpr std::string_view SharedCacheName = "shared";
    std::string GenericDriverCachePath() const;
    void LoadGenericDriverCache();
    void WriteDriverCache(vk::PipelineCache cache, const std::string& path);
    bool OptionalShaderReferenced(const Shader* shader) const;
    bool OptionalGpuAdmissionAvailable();
    void RetireReadyGpuAfterWorkerDrain();

    /// Loads the shader disk cache
    void LoadDiskCache(const std::atomic_bool& stop_loading = std::atomic_bool{false},
                       const VideoCore::DiskResourceLoadCallback& callback = {});

    /// Switches the disk cache at runtime to use a different title ID
    void SwitchDiskCache(u64 title_id, const std::atomic_bool& stop_loading,
                         const VideoCore::DiskResourceLoadCallback& callback);

    /// Builds the rasterizer pipeline layout
    void BuildLayout();

    /// Returns true when the disk data can be used by the current driver
    bool IsCacheValid(std::span<const u8> cache_data) const;

    /// Create pipeline cache directories. Returns true on success.
    bool EnsureDirectories() const;

    /// Returns the Vulkan shader directory
    std::string GetVulkanDir() const;

    /// Returns the pipeline cache storage dir
    std::string GetPipelineCacheDir() const;

    /// Returns the transferable shader dir
    std::string GetTransferableDir() const;

    // AstraEH: Fallback cache lifecycle and diagnostics; see the implementation for support caps.
    GraphicsPipeline* GetTevFallback(const PipelineInfo& info, bool cpu_vertex = false);
    void ClearTevFallbacks();
    void ReportUberharStats(const char* kind = "totals");
    // AstraEH: Read on the command worker, or only after the worker has drained.
    void ReportTevPushStats(const char* kind);
    PipelineBuildOptions SpecializedBuildOptions() {
        return hybrid_tev
                   ? PipelineBuildOptions{&pipeline_completion, &specialized_build_stats, false}
                   : PipelineBuildOptions{};
    }

private:
    const Instance& instance;
    Scheduler& scheduler;
    RenderManager& renderpass_cache;
    DescriptorUpdateQueue& update_queue;

    Pica::Shader::Profile profile{};
    vk::UniquePipelineCache driver_pipeline_cache;
    // FableAi: The cache generic pipelines are built into; set by a compile worker when
    // it builds one, read and cleared by the owner when it saves.
    vk::UniquePipelineCache generic_driver_cache;
    std::atomic_bool generic_driver_cache_dirty{};
    vk::UniquePipelineLayout pipeline_layout;
    std::size_t num_worker_threads;
    Common::ThreadWorker pipeline_workers;
    Common::ThreadWorker shader_workers;
    // AstraEH: Optional fallback work must not occupy workers needed by specialized draws.
    // Created only in hybrid mode; shader and driver compilation run as one serial job.
    std::unique_ptr<Common::ThreadWorker> tev_worker;
    // AstraPro: Originally Combo-only, one in-flight pipeline and a separate bounded cache.
    // CodexAstraLocal: Existing single optional lane also serves Native's full
    // and static CPU fragments; its queues contain ready-dependency work only.
    // Drain this worker before releasing ANY referenced shaders/driver cache.
    std::unique_ptr<Common::ThreadWorker> ready_vertex_worker;
    std::unordered_map<u64, std::unique_ptr<GraphicsPipeline>> ready_vertex_pipelines;
    // CodexAstraLocal: CPU fragment metadata is independent of GPU promotion.
    // Active, retired and destruction-queued owners remain charged to their
    // original tier: eight full plus eight partial, at most sixteen combined.
    std::unique_ptr<ReadyCpuBank> ready_cpu_bank;
    // CodexAstraLocal: Lifetime attempts remain diagnostics. CPU/GPU share
    // renewable bounded work credit, spent before allocation and never refunded.
    // FableAi: The count still covers both banks, but each now spends its own credit.
    std::size_t ready_optional_attempts{};
    // CodexAstraLocal: One retired GPU owner stays charged until worker deletion
    // is published; metadata is never read through its concurrently reset pointer.
    std::unique_ptr<GraphicsPipeline> retiring_ready_gpu;
    std::atomic_bool retiring_ready_gpu_done{true};
    bool retiring_ready_gpu_active{};
    bool ready_gpu_pressure{};
    // FableAi: Set by the fragment-module reclaim when every module it could evict is
    // pinned by a pipeline. Kept apart from ready_gpu_pressure so that freeing a module
    // uses the short idle window and the bank's own ceiling the long one.
    bool ready_gpu_module_pressure{};
    // FableAi: The GPU-vertex bank's own build allowance, spent in PrepareReadyGpuVertex
    // and refilled once a frame; emulation thread only. These builds used to spend the
    // CPU fragment bank's allowance, which that bank needs for its own new pipelines.
    CompileBudget ready_gpu_credit{ReadyVertexPolicy::InitialWorkCredit,
                                   ReadyVertexPolicy::WorkRefillMs};
    // CodexAstraLocal: Negative keys survive failed GPU-owner retirement without
    // retaining every failed Vulkan pipeline. Equality includes current owners.
    struct GpuFailureKey {
        StaticPipelineInfo state;
        std::array<u64, MAX_SHADER_STAGES> shaders;
        bool dynamic{};
        bool operator==(const GpuFailureKey& other) const {
            return dynamic == other.dynamic && shaders == other.shaders &&
                   state.ExecutionEquals(other.state, dynamic);
        }
    };
    OptionalFailureCache<GpuFailureKey, 64> ready_gpu_failures;
    u64 optional_frame{}, ready_gpu_retirements{};
    // FableAi: GPU-vertex retirements made to free a fragment module, and module-pressure
    // requests refused because no releasable pipeline was the last user of a module the
    // reclaim could evict; both reported on the optional admission line. After a refusal
    // the next module-pressure request is not considered before optional_frame reaches
    // ready_gpu_module_retry_frame. Emulation thread only.
    u64 ready_gpu_module_retirements{}, ready_gpu_module_refusals{}, ready_gpu_module_retry_frame{};
    std::size_t ReadyCpuOwned() const { return ready_cpu_bank ? ready_cpu_bank->Owned() : 0; }
    // FableAi: Threads that build GPU-vertex pipelines, several at once, and the
    // unfinished build each lane holds (emulation thread only; null when free). A
    // finished build stays listed until the next lane check; retirement empties its
    // slot first, so the list never names a destroyed pipeline.
    // Drain these workers before releasing ANY referenced shaders/driver cache.
    std::unique_ptr<Common::ThreadWorker> ready_gpu_build_workers;
    std::array<GraphicsPipeline*, ReadyVertexPolicy::MaxBuildLanes> ready_gpu_building{};
    std::size_t ready_gpu_lanes{};
    bool ReadyGpuLanesFull();
    PipelineBuildStats ready_cpu_build_stats;
    // CodexAstraLocal: Actual partial/full selections are disjoint draw counts;
    // neither a module hit nor a pending PSO is credited as rendered work.
    u64 ready_cpu_static_selected{}, ready_cpu_full_selected{};
    u64 ready_cpu_requests{}, ready_cpu_selected{}, ready_cpu_dependencies{},
        ready_cpu_deferred{}, ready_cpu_capped{}, ready_cpu_mismatches{},
        ready_cpu_failed_hits{}, ready_cpu_admission_failures{};
    // FableAi: ready_cpu_capped split by the bank's Refusal reason (index = enum value).
    std::array<u64, 4> ready_cpu_refusals{};
    // CodexAstraLocal: Distinguish useful lit/unlit selections when an early title
    // population fills the fixed bank; these counters are not fragment GPU time.
    std::array<u64, 2> ready_cpu_selected_lighting{};
    // CodexAstraLocal: Reporting snapshots all fixed ownership states together;
    // replacement changes the current population, so refresh it at report cadence.
    std::array<u64, 2> ready_cpu_bank_lighting{};
    PipelineBuildStats ready_vertex_build_stats;
    // AstraPro: Optimized covered fragments are distinct from correctness recovery.
    u64 virtual_specialized_gpu_draws{};
    u64 tev_transport_bypassed_gpu{};
    u64 tev_transport_bypassed_cpu{}; // CodexAstraLocal: Full-ready draw count, not GPU time saved.
    u64 ready_fragment_preflight_deferred{};
    u64 ready_vertex_requests{}, ready_vertex_selected{}, ready_vertex_dependency_misses{},
        ready_vertex_deferred{}, ready_vertex_capped{}, ready_vertex_failed{},
        ready_vertex_key_mismatches{};
    // FableAi: ready_vertex_capped split by cause: the bank's own ceiling, else an empty
    // GPU-vertex build allowance.
    u64 ready_vertex_capped_ceiling{}, ready_vertex_capped_credit{};
    PipelineInfo current_info{};
    // AstraEH: Only the scheduler accesses the actual bound pipeline. A queued draw may
    // choose a different winner from the render thread's original specialization.
    GraphicsPipeline* bound_pipeline{};
    Common::AsyncCompletion pipeline_completion;
    PipelineBuildStats specialized_build_stats;
    PipelineBuildStats fallback_build_stats;
    std::array<DescriptorHeap, NumDescriptorHeaps> descriptor_heaps;
    std::array<vk::DescriptorSet, NumRasterizerSets> bound_descriptor_sets{};
    // CodexAstraLocal: Only the last exact payload is retained; memory is bounded.
    std::array<ImageDescriptorPayload, 2> pending_images{};
    std::array<ImageDescriptorReuse, 2> image_descriptor_reuse{};
    std::array<u32, NumDynamicOffsets> offsets{};

    std::array<u64, MAX_SHADER_STAGES> shader_hashes;
    std::array<Shader*, MAX_SHADER_STAGES> current_shaders;

    Shader trivial_vertex_shader;

    // AstraEH: Separate maps keep experimental shaders out of the transferable cache.
    // Limit growth; after the limit we wait for the accurate specialized path.
    // AstraEH: The generator owns the versioned 128-byte transport and layout assertions.
    using TevPushConstants = Pica::Shader::Generator::GLSL::DynamicTevState;
    TevPushConstants tev_constants{};
    // CodexAstraLocal: This original-config snapshot belongs to one draw only.
    // Pure reuse below owns its key separately; queued draws own their bytes.
    std::optional<Pica::Shader::FSConfig> pending_tev_transport;
    DynamicTevPreparation dynamic_tev_preparation;
    // AstraEH: This state belongs to ordered command execution, not draw preparation.
    ExactPushConstants<TevPushConstants> tev_push_constants;
    // AstraEH: Snapshot before application-cache loading; never infer opaque driver hits.
    UberharCacheDiagnostics::Snapshot cache_start;
    const char* driver_cache_load{"not_attempted"};
    u64 cache_start_hits{}, cache_start_misses{}, cache_session{};
    std::optional<Pica::Shader::FSConfig> tev_family_config;
    // CodexAstraLocal: Cache pure register decoding only, never readiness/resources.
    std::optional<Pica::Shader::FSConfig> cached_fragment_config;
    u64 cached_fragment_generation{};
    Pica::Shader::UserConfig tev_user{};
    bool tev_supported{};
    std::unordered_map<u64, std::unique_ptr<Shader>> tev_shaders;
    std::unordered_map<u64, std::unique_ptr<GraphicsPipeline>> tev_pipelines;
    // AstraEH: Renderer-thread-only, per-title observations before admission limits.
    // Dimensions: raw/canonical FS, raw/canonical pipeline, VS, GS, vertex layout,
    // attachments, blending, rasterization, depth/stencil, pre-0.0.13 family,
    // lighting/procedural shapes, then 0.0.13/0.0.14 families. Saturated sets are lower bounds.
    std::array<std::unordered_set<u64>, 16> tev_candidate_keys;
    // AstraEH: Owned values only; reset with the title and reconfigure on profile changes.
    TevPreparationCache<> tev_preparation;
    u64 tev_prepare_hit_samples{}, tev_prepare_miss_samples{};
    u64 tev_prepare_hit_ns{}, tev_prepare_miss_ns{};
    bool tev_census_capped{};
    u32 tev_light_counts_mask{}; // AstraEH: Bits 0..8 mark counts seen on enabled-light draws.
    // AstraEH: Serial TEV worker owns this cap; reset only after draining on title change.
    u32 tev_family_details{};
    // AstraEH: Renderer-thread counters only; emit aggregates at the existing five-second cadence.
    u64 cpu_bridge_pending{};
    u64 cpu_bridge_selected{};
    u64 cpu_bridge_warming{};
    u64 cpu_bridge_limited{};
    u64 cpu_bridge_draws{};
    u64 cpu_bridge_mismatches{};
    u64 cpu_bridge_batches{};
    u64 cpu_bridge_vertices{};
    u64 cpu_bridge_cpu_ns{};
    u64 cpu_bridge_cpu_max_ns{};
    // AstraEH: Renderer-owned bounded reason/topology counts, never per-draw text.
    std::array<u64, static_cast<std::size_t>(CpuBridgeAdmission::Count)> cpu_bridge_admission{};
    std::array<u64, 5> cpu_bridge_topology{}; // list, strip, fan, shader-list, unknown.
    std::array<u64, 5> cpu_bridge_selected_topology{};
    // AstraEH: Normal hybrid mode admits one warm-up pipeline at a time. Ready entries
    // remain usable; force mode may queue more because it explicitly waits for comparison.
    GraphicsPipeline* warming_tev_pipeline{};
    // AstraEH: Profiles use generic fragments as the primary path, with explicit recovery.
    std::optional<Pica::Shader::FSConfig> virtual_fs_config;
    // CodexAstraLocal: Draw-local borrowed pure cache result. Only the owner reads
    // it between GetTevFallback and CPU admission; jobs receive owned Key copies.
    // Next fragment preparation/cache reset invalidates it before any reuse.
    const Pica::Shader::FSConfig* prepared_cpu_family{};
    u64 virtual_generic_draws{}, virtual_recovery_draws{}, virtual_waits{}, virtual_wait_ns{},
        virtual_max_wait_ns{};
    // AstraEH: Exclusive per-draw recovery reasons; indices 1..7 match support enum,
    // then failed generic, unavailable generic, and disabled/unclassified recovery.
    Pica::Shader::Generator::GLSL::DynamicTevSupport tev_support_reason{};
    static_assert(static_cast<std::size_t>(
                      Pica::Shader::Generator::GLSL::DynamicTevSupport::Count) == 8);
    std::array<u64, 11> virtual_recovery_reasons{};
    u64 tev_transport_prepared{}, tev_transport_skipped{};
    // AstraEH: Render-thread wait buckets; compiler buckets are atomic for progress snapshots.
    struct PhaseWait {
        u64 count{}, ns{}, maximum{};
    };
    std::array<PhaseWait, Common::UberharActivity::PhaseCount> phase_waits{};
    std::array<std::atomic<u64>, Common::UberharActivity::PhaseCount> phase_builds{},
        phase_build_ns{};
    u32 phase_wait_details{};
    std::array<u64, 7> tev_loop_histogram{}, tev_active_histogram{};
    const bool hybrid_tev;
    const bool force_tev;
    // CodexAstraUlt: Captured with the preset; changing this diagnostic choice requires restart.
    const bool allow_specialized_fragments;
    // CodexAstraLocal: Independent CPU fragment capability never enables GPU
    // vertex promotion. The renderer captures this policy once for its lifetime.
    const bool allow_static_cpu_tev;
    // CodexAstraLocal: Full CPU-layout fragments are independent of the GPU
    // vertex policy and of forced generic fragments on other interfaces.
    const bool allow_full_cpu_fragments;
    // CodexAstraLocal: CPU-only optional compilation cannot enable GPU vertices.
    const bool allow_ready_gpu_vertices;
    // AstraEH: A/B switch captured at startup, effective only in normal hybrid mode.
    const bool cpu_vertex_bridge;
    // CodexAstraLocal: A renderer-owned cache must not reuse a config after a
    // mutable JIT toggle changes its DP4/DPH arithmetic policy; restart applies it.
    const bool shader_jit_enabled;
    // AstraEH: Draw counters belong to the render thread; wait counters belong to the scheduler.
    u64 draw_requests{};
    u64 specialized_pending{};
    std::atomic<u64> fallback_draws{};
    u64 fallback_warming{};
    u64 fallback_unavailable{};
    u64 fallback_deferred{};
    u64 skipped_draws{};
    std::atomic<u64> pipeline_waits{};
    std::atomic<u64> pipeline_wait_ns{};
    // AstraEH: Scheduler-only updates; read after draining for shutdown diagnostics.
    std::atomic<u64> pipeline_wait_max_ns{};
    std::atomic<u64> fallback_wait_ns{};
    std::atomic<u64> slow_pipeline_waits{};
    // AstraEH: Histograms survive detail caps; final worst records are read after drain.
    PipelineWaitDiagnostics wait_diagnostics;
    const std::chrono::steady_clock::time_point diagnostics_start =
        std::chrono::steady_clock::now();
    // AstraEH: Compiler totals are atomic so progress logging never races with a build.
    std::atomic<u64> fallback_compile_jobs{};
    std::atomic<u64> fallback_shader_ns{};
    std::atomic<u64> fallback_driver_ns{};
    std::atomic<u64> fallback_job_queue_ns{};
    // AstraEH: Error output is capped independently of successful build diagnostics.
    std::atomic<u64> fallback_failures{};
    // AstraEH: Count decisions on the scheduler, including fallbacks that became ready late.
    std::atomic<u64> first_ready_waits{};
    std::atomic<u64> late_fallback_draws{};
    std::chrono::steady_clock::time_point next_progress =
        std::chrono::steady_clock::now() + std::chrono::seconds{5};

    u64 current_program_id{0};
    std::vector<std::shared_ptr<ShaderDiskCache>> disk_caches;
    std::shared_ptr<ShaderDiskCache> curr_disk_cache{};
};

} // namespace Vulkan
