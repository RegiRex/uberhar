// Copyright 2023-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

#pragma once

#include <algorithm> // AstraEH: Bound active-layout hashing to stored arrays.
#include <chrono>    // AstraEH: Pipeline queue and driver timings.
#include <mutex>     // FableAi: Guards a vertex shader's pipeline libraries.
#include <vector>    // FableAi: Holds a vertex shader's pipeline libraries.

#include "common/async_handle.h" // AstraEH: Shared completion signal for first-ready selection.
#include "common/hash.h"
#include "common/thread_worker.h"
#include "video_core/pica/regs_pipeline.h"
#include "video_core/pica/regs_rasterizer.h"
#include "video_core/rasterizer_cache/pixel_format.h"
#include "video_core/renderer_vulkan/vk_common.h"

#define LAYOUT_HASH static_cast<u64>(sizeof(T)), static_cast<u64>(alignof(T))
#define FIELD_HASH(x) static_cast<u64>(offsetof(T, x)), static_cast<u64>(sizeof(x))

namespace Vulkan {

class Instance;
class RenderManager;

constexpr u32 MAX_SHADER_STAGES = 3;
constexpr u32 MAX_VERTEX_ATTRIBUTES = 16;
constexpr u32 MAX_VERTEX_BINDINGS = 13;

/**
 * The pipeline state is tightly packed with bitfields to reduce
 * the overhead of hashing as much as possible
 */
union RasterizationState {
    u8 value;
    BitField<0, 2, Pica::PipelineRegs::TriangleTopology> topology;
    BitField<4, 2, Pica::RasterizerRegs::CullMode> cull_mode;
    BitField<6, 1, u8> flip_viewport;

    static consteval u64 StructHash() {
        constexpr u64 STRUCT_VERSION = 0;

        using T = RasterizationState;
        return Common::HashCombine(STRUCT_VERSION,

                                   // layout
                                   LAYOUT_HASH,

                                   // fields
                                   FIELD_HASH(topology), FIELD_HASH(cull_mode),
                                   FIELD_HASH(flip_viewport));
    }
};
static_assert(std::is_trivial_v<RasterizationState>);

union DepthStencilState {
    u32 value;
    BitField<0, 1, u32> depth_test_enable;
    BitField<1, 1, u32> depth_write_enable;
    BitField<2, 1, u32> stencil_test_enable;
    BitField<3, 3, Pica::FramebufferRegs::CompareFunc> depth_compare_op;
    BitField<6, 3, Pica::FramebufferRegs::StencilAction> stencil_fail_op;
    BitField<9, 3, Pica::FramebufferRegs::StencilAction> stencil_pass_op;
    BitField<12, 3, Pica::FramebufferRegs::StencilAction> stencil_depth_fail_op;
    BitField<15, 3, Pica::FramebufferRegs::CompareFunc> stencil_compare_op;

    static consteval u64 StructHash() {
        constexpr u64 STRUCT_VERSION = 0;

        using T = DepthStencilState;
        return Common::HashCombine(STRUCT_VERSION,

                                   // layout
                                   LAYOUT_HASH,

                                   // fields
                                   FIELD_HASH(depth_test_enable), FIELD_HASH(depth_write_enable),
                                   FIELD_HASH(stencil_test_enable), FIELD_HASH(depth_compare_op),
                                   FIELD_HASH(stencil_fail_op), FIELD_HASH(stencil_pass_op),
                                   FIELD_HASH(stencil_depth_fail_op),
                                   FIELD_HASH(stencil_compare_op));
    }
};
static_assert(std::is_trivial_v<DepthStencilState>);

struct BlendingState {
    u16 blend_enable;
    u16 color_write_mask;
    Pica::FramebufferRegs::LogicOp logic_op;
    union {
        u32 value;
        BitField<0, 4, Pica::FramebufferRegs::BlendFactor> src_color_blend_factor;
        BitField<4, 4, Pica::FramebufferRegs::BlendFactor> dst_color_blend_factor;
        BitField<8, 3, Pica::FramebufferRegs::BlendEquation> color_blend_eq;
        BitField<11, 4, Pica::FramebufferRegs::BlendFactor> src_alpha_blend_factor;
        BitField<15, 4, Pica::FramebufferRegs::BlendFactor> dst_alpha_blend_factor;
        BitField<19, 3, Pica::FramebufferRegs::BlendEquation> alpha_blend_eq;
    };

    static consteval u64 StructHash() {
        constexpr u64 STRUCT_VERSION = 0;

        using T = BlendingState;
        return Common::HashCombine(STRUCT_VERSION,

                                   // layout
                                   LAYOUT_HASH,

                                   // fields
                                   FIELD_HASH(blend_enable), FIELD_HASH(color_write_mask),
                                   FIELD_HASH(logic_op), FIELD_HASH(src_color_blend_factor),
                                   FIELD_HASH(dst_color_blend_factor), FIELD_HASH(color_blend_eq),
                                   FIELD_HASH(src_alpha_blend_factor),
                                   FIELD_HASH(dst_alpha_blend_factor), FIELD_HASH(alpha_blend_eq));
    }
};
static_assert(std::is_trivial_v<BlendingState>);

union VertexBinding {
    u16 value;
    BitField<0, 4, u16> binding;
    BitField<4, 1, u16> fixed;
    BitField<5, 11, u16> byte_count;

    static consteval u64 StructHash() {
        constexpr u64 STRUCT_VERSION = 0;

        using T = VertexBinding;
        return Common::HashCombine(STRUCT_VERSION,

                                   // layout
                                   LAYOUT_HASH,

                                   // fields
                                   FIELD_HASH(binding), FIELD_HASH(fixed), FIELD_HASH(byte_count));
    }
};
static_assert(std::is_trivial_v<VertexBinding>);

union VertexAttribute {
    u32 value;
    BitField<0, 4, u32> binding;
    BitField<4, 4, u32> location;
    BitField<8, 3, Pica::PipelineRegs::VertexAttributeFormat> type;
    BitField<11, 3, u32> size;
    BitField<14, 11, u32> offset;

    static consteval u64 StructHash() {
        constexpr u64 STRUCT_VERSION = 0;

        using T = VertexAttribute;
        return Common::HashCombine(STRUCT_VERSION,

                                   // layout
                                   LAYOUT_HASH,

                                   // fields
                                   FIELD_HASH(binding), FIELD_HASH(location), FIELD_HASH(type),
                                   FIELD_HASH(size), FIELD_HASH(offset));
    }
};
static_assert(std::is_trivial_v<VertexAttribute>);

struct VertexLayout {
    u8 binding_count;
    u8 attribute_count;
    std::array<VertexBinding, MAX_VERTEX_BINDINGS> bindings;
    std::array<VertexAttribute, MAX_VERTEX_ATTRIBUTES> attributes;

    static consteval u64 StructHash() {
        constexpr u64 STRUCT_VERSION = 0;

        using T = VertexLayout;
        return Common::HashCombine(STRUCT_VERSION,

                                   // layout
                                   LAYOUT_HASH,

                                   // fields
                                   FIELD_HASH(binding_count), FIELD_HASH(attribute_count),
                                   FIELD_HASH(bindings), FIELD_HASH(attributes),

                                   // nested layout
                                   VertexBinding::StructHash(), VertexAttribute::StructHash());
    }
};
static_assert(std::is_trivial_v<VertexLayout>);

struct AttachmentInfo {
    VideoCore::PixelFormat color;
    VideoCore::PixelFormat depth;

    static consteval u64 StructHash() {
        constexpr u64 STRUCT_VERSION = 0;

        using T = AttachmentInfo;
        return Common::HashCombine(STRUCT_VERSION,

                                   // layout
                                   LAYOUT_HASH,

                                   // fields
                                   FIELD_HASH(color), FIELD_HASH(depth));
    }
};
static_assert(std::is_trivial_v<AttachmentInfo>);

struct StaticPipelineInfo {
    std::array<u64, MAX_SHADER_STAGES> shader_ids;

    BlendingState blending;
    AttachmentInfo attachments;
    VertexLayout vertex_layout;

    RasterizationState rasterization;
    DepthStencilState depth_stencil;

    [[nodiscard]] u64 OptimizedHash(const Instance& instance) const;

    // AstraEH: Execution identity is separate from transferable register identity.
    // Ignore only state Vulkan does not consume; active native state stays distinct.
    [[nodiscard]] u64 ExecutionHash(bool extended_dynamic_state,
                                    const std::array<u64, MAX_SHADER_STAGES>& host_shaders) const {
        const auto& layout = vertex_layout;
        const u64 layout_hash = Common::HashCombine(
            layout.binding_count, layout.attribute_count,
            Common::ComputeHash64(
                layout.bindings.data(),
                std::min<std::size_t>(layout.binding_count, layout.bindings.size()) *
                    sizeof(VertexBinding)),
            Common::ComputeHash64(
                layout.attributes.data(),
                std::min<std::size_t>(layout.attribute_count, layout.attributes.size()) *
                    sizeof(VertexAttribute)));
        const u64 blend_hash = Common::HashCombine(
            blending.blend_enable, blending.color_write_mask,
            static_cast<u64>(blending.blend_enable ? Pica::FramebufferRegs::LogicOp::Copy
                                                   : blending.logic_op),
            blending.blend_enable ? blending.value : 0U);
        u64 hash =
            Common::HashCombine(host_shaders[0], host_shaders[1], host_shaders[2], layout_hash,
                                Common::ComputeStructHash64(attachments), blend_hash);
        if (!extended_dynamic_state) {
            auto depth = depth_stencil;
            if (!depth.depth_test_enable) {
                depth.depth_compare_op.Assign(Pica::FramebufferRegs::CompareFunc::Always);
            }
            if (!depth.stencil_test_enable) {
                // AstraEH: Bits 6 and above describe stencil operations/comparison only.
                depth.value &= 0x3FU;
            }
            hash = Common::HashCombine(hash, rasterization.value, depth.value);
        }
        return hash;
    }

    // AstraPro: Hashes select a bucket, not proof of equality. Compare every
    // consumed field as well, normalizing exactly the inactive fields omitted by
    // ExecutionHash. This guards optional promotion even under a hash collision.
    [[nodiscard]] bool ExecutionEquals(const StaticPipelineInfo& other, bool dynamic) const {
        const auto& a = vertex_layout;
        const auto& b = other.vertex_layout;
        if (a.binding_count != b.binding_count || a.attribute_count != b.attribute_count ||
            a.binding_count > a.bindings.size() || a.attribute_count > a.attributes.size() ||
            std::memcmp(a.bindings.data(), b.bindings.data(),
                        a.binding_count * sizeof(VertexBinding)) != 0 ||
            std::memcmp(a.attributes.data(), b.attributes.data(),
                        a.attribute_count * sizeof(VertexAttribute)) != 0 ||
            attachments.color != other.attachments.color ||
            attachments.depth != other.attachments.depth ||
            blending.blend_enable != other.blending.blend_enable ||
            blending.color_write_mask != other.blending.color_write_mask)
            return false;
        if (blending.blend_enable ? blending.value != other.blending.value
                                  : blending.logic_op != other.blending.logic_op)
            return false;
        if (dynamic)
            return true;
        const auto normalized_depth = [](DepthStencilState depth) {
            if (!depth.depth_test_enable)
                depth.depth_compare_op.Assign(Pica::FramebufferRegs::CompareFunc::Always);
            if (!depth.stencil_test_enable)
                depth.value &= 0x3FU;
            return depth.value;
        };
        return rasterization.value == other.rasterization.value &&
               normalized_depth(depth_stencil) == normalized_depth(other.depth_stencil);
    }

    static consteval u64 StructHash() {
        constexpr u64 STRUCT_VERSION = 0;

        using T = StaticPipelineInfo;
        return Common::HashCombine(
            STRUCT_VERSION,

            // layout
            LAYOUT_HASH,

            // fields
            FIELD_HASH(shader_ids), FIELD_HASH(blending), FIELD_HASH(attachments),
            FIELD_HASH(vertex_layout), FIELD_HASH(rasterization), FIELD_HASH(depth_stencil),

            // nested layout
            BlendingState::StructHash(), AttachmentInfo::StructHash(), VertexLayout::StructHash(),
            RasterizationState::StructHash(), DepthStencilState::StructHash());
    }
};
static_assert(std::is_trivial_v<StaticPipelineInfo>);

struct DynamicPipelineInfo {
    u32 blend_color = 0;
    u8 stencil_reference;
    u8 stencil_compare_mask;
    u8 stencil_write_mask;

    Common::Rectangle<u32> scissor;
    Common::Rectangle<s32> viewport;

    bool operator==(const DynamicPipelineInfo& other) const noexcept {
        return std::memcmp(this, &other, sizeof(DynamicPipelineInfo)) == 0;
    }
};

/**
 * Information about a graphics pipeline
 */
struct PipelineInfo : Common::HashableStruct<StaticPipelineInfo> {
    DynamicPipelineInfo dynamic_info;

    [[nodiscard]] bool IsDepthWriteEnabled() const noexcept {
        const bool has_stencil = state.attachments.depth == VideoCore::PixelFormat::D24S8;
        const bool depth_write =
            state.depth_stencil.depth_test_enable && state.depth_stencil.depth_write_enable;
        const bool stencil_write = has_stencil && state.depth_stencil.stencil_test_enable &&
                                   dynamic_info.stencil_write_mask != 0;

        return depth_write || stencil_write;
    }

    [[nodiscard]] u16 GetFinalColorWriteMask(const Instance& instance);
};

struct Shader : public Common::AsyncHandle {
    explicit Shader(const Instance& instance);
    explicit Shader(const Instance& instance, vk::ShaderStageFlagBits stage, std::string code);
    ~Shader();

    [[nodiscard]] vk::ShaderModule Handle() const noexcept {
        return module;
    }

    // CodexAstraLocal: Producer-only selection count avoids scanning optional
    // shader maps on every draw; final/reclamation reporting occurs after drain.
    void RecordOptionalSelection() const { ++optional_selections; }
    u64 OptionalSelections() const { return optional_selections; }
    vk::ShaderModule module;
    vk::Device device;
    std::string program;

    // FableAi: A vertex shader compiled on its own as a pipeline library, for one
    // render pass and one set of fixed rasterizer state. A GPU-vertex pipeline links
    // it instead of compiling the vertex shader again. The shader owns its libraries
    // so they die with the module they were built from; ~Shader destroys them.
    struct VertexLibrary {
        vk::RenderPass renderpass;
        u32 raster_key;
        vk::Pipeline pipeline;
    };
    // FableAi: Held by a build lane while it looks up or compiles a library, so a
    // second lane that needs the same vertex shader waits for it instead of compiling
    // it twice. Lanes building other vertex shaders are not held up.
    std::mutex vertex_library_mutex;
    std::vector<VertexLibrary> vertex_libraries;
    // AstraEH: Only experimental fallback failures use this state; done publishes
    // completion so queued jobs can stop safely without treating a null module as ready.
    // CodexAstraUlt-2: Mandatory and disk-loaded failures now publish here too.
    void MarkFailed() {
        failed.store(true, std::memory_order_release);
        MarkDone();
    }
    bool HasFailed() const {
        return failed.load(std::memory_order_acquire);
    }
    // CodexAstraUlt-2: Disk-loaded modules obey the same success/null distinction.
    void PublishModule() {
        if (module)
            MarkDone();
        else
            MarkFailed();
    }

private:
    mutable u64 optional_selections{};
    std::atomic_bool failed{};
};

// CodexAstraLocal: Shared Shader objects have identical process-local stage IDs.
// No address enters disk records. Optional reclamation first retires dependent
// PSOs and clears pointer-bearing negative records before allocator reuse.
inline std::array<u64, MAX_SHADER_STAGES> HostShaderIds(
    const std::array<Shader*, MAX_SHADER_STAGES>& shaders) {
    std::array<u64, MAX_SHADER_STAGES> ids{};
    for (std::size_t i = 0; i < ids.size(); ++i) {
        ids[i] = reinterpret_cast<std::uintptr_t>(shaders[i]);
    }
    return ids;
}

// AstraEH: Atomics allow bounded progress reports while compiler workers remain active.
// Durations are wall time; parallel work overlaps and must not be summed as gameplay stalls.
struct PipelineBuildStats {
    std::atomic<u64> builds{};
    // FableAi: Vertex-shader libraries compiled, builds that linked one already
    // compiled, and the driver time the compiles took.
    std::atomic<u64> vertex_libraries{};
    std::atomic<u64> vertex_library_links{};
    std::atomic<u64> vertex_library_ns{};
    std::atomic<u64> queue_ns{};
    std::array<std::atomic<u64>, 3> shader_wait_ns{};
    std::atomic<u64> driver_ns{};
    std::atomic<u64> driver_max_ns{};
    std::atomic<u64> slow_builds{};
};

struct PipelineBuildOptions {
    Common::AsyncCompletion* completion{};
    PipelineBuildStats* stats{};
    // AstraEH: Diagnostic label only; both paths use normal driver optimization.
    bool is_fallback{};
    // AstraPro: Optional specialized pipelines also publish failure for CPU
    // recovery. Keep this distinct from the fragment-kind diagnostic label.
    bool recoverable_failure{};
    // FableAi: Compile the vertex shader once as a pipeline library and link it. Set
    // only for GPU-vertex pipelines, and only when the driver has the extension enabled.
    bool vertex_library{};
    constexpr bool CanRecoverFailure() const {
        return is_fallback || recoverable_failure;
    }
};

class GraphicsPipeline : public Common::AsyncHandle {
public:
    explicit GraphicsPipeline(const Instance& instance, RenderManager& renderpass_cache,
                              const PipelineInfo& info, vk::PipelineCache pipeline_cache,
                              vk::PipelineLayout layout, std::array<Shader*, 3> stages,
                              Common::ThreadWorker* worker, PipelineBuildOptions options = {});
    ~GraphicsPipeline();

    // AstraEH: Hybrid draws must not enter driver cache probes on the rendering thread.
    bool TryBuild(bool wait_built, bool background_only = false);

    bool Build(bool fail_on_compile_required = false);

    // AstraEH: Nonblocking snapshots used to identify the dependency at a slow wait's start.
    [[nodiscard]] u32 PendingShaderMask() const noexcept;
    [[nodiscard]] u32 BuildPhase() const noexcept {
        return build_phase.load(std::memory_order::relaxed);
    }
    [[nodiscard]] u64 Key() const noexcept;
    // AstraPro: Immutable stage presence for diagnostic classification only.
    // Bits follow the existing array order: vertex, fragment, geometry.
    [[nodiscard]] u32 ShaderStageMask() const noexcept {
        u32 mask = 0;
        for (u32 i = 0; i < stages.size(); ++i)
            mask |= static_cast<u32>(stages[i] != nullptr) << i;
        return mask;
    }
    // AstraPro: Collision-safe optional-promotion validation, excluding live descriptors/uniforms.
    [[nodiscard]] bool MatchesExecution(const PipelineInfo& candidate,
                                        const std::array<u64, MAX_SHADER_STAGES>& shaders) const;
    // AstraEH: Failed fallback completion releases waiters but is never bindable.
    void MarkFailed() {
        failed.store(true, std::memory_order_release);
        build_phase.store(4, std::memory_order_relaxed);
        MarkDone();
    }
    bool HasFailed() const {
        return failed.load(std::memory_order_acquire);
    }

    // CodexAstraLocal: Optional retirement reads immutable dependency identities
    // only after command drain, and waits for compiler epilogue plus GPU use.
    const StaticPipelineInfo& ExecutionState() const { return info.state; }
    auto ExecutionShaders() const { return HostShaderIds(stages); }
    bool ReferencesShader(const Shader* shader) const noexcept {
        return std::find(stages.begin(), stages.end(), shader) != stages.end();
    }
    void OptionalRequested(u64 frame) { optional_last_requested = frame; }
    void OptionalDrawQueued(u64 tick) { optional_last_tick = std::max(optional_last_tick, tick); }
    void OptionalCompilerReleased() { optional_released.store(true, std::memory_order_release); }
    bool OptionalReleased() const { return optional_released.load(std::memory_order_acquire); }
    u64 OptionalLastRequest() const { return optional_last_requested; }
    u64 OptionalLastTick() const { return optional_last_tick; }

    // AstraEH: Track whether speculative compilation ever served a draw. Atomics
    // permit progress snapshots while the command/compiler workers are active.
    void RecordFallbackUse() noexcept {
        fallback_uses.fetch_add(1, std::memory_order::relaxed);
    }
    [[nodiscard]] u64 FallbackUses() const noexcept {
        return fallback_uses.load(std::memory_order::relaxed);
    }
    [[nodiscard]] u64 DriverBuildNs() const noexcept {
        return driver_build_ns.load(std::memory_order::relaxed);
    }

    [[nodiscard]] vk::Pipeline Handle() const noexcept {
        return *pipeline;
    }

private:
    // CodexAstraLocal: Producer-owned use stamps; worker release is atomic.
    u64 optional_last_requested{}, optional_last_tick{};
    std::atomic_bool optional_released{};
    // CodexAstraUlt-2: Keep throwing Vulkan work behind completion publication.
    bool BuildImpl(bool fail_on_compile_required);
    // FableAi: Returns this pipeline's vertex shader as a compiled library, compiling
    // it on first use. Runs on a GPU-vertex build lane.
    vk::Pipeline VertexLibrary(const vk::GraphicsPipelineCreateInfo& whole);
    const Instance& instance;
    RenderManager& renderpass_cache;
    Common::ThreadWorker* worker;

    vk::UniquePipeline pipeline;
    vk::PipelineLayout pipeline_layout;
    vk::PipelineCache pipeline_cache;

    PipelineInfo info;
    std::array<Shader*, 3> stages;
    bool is_pending{};
    // AstraEH: Phase 0=queued/not started, 1=shader dependencies, 2=driver, 3=complete, 4=failed.
    const PipelineBuildOptions build_options;
    std::atomic<u32> build_phase{};
    std::atomic<u64> fallback_uses{};
    std::atomic<u64> driver_build_ns{};
    std::atomic_bool failed{};
    std::chrono::steady_clock::time_point queued_at{};
};

} // namespace Vulkan

#undef LAYOUT_HASH
#undef FIELD_HASH
