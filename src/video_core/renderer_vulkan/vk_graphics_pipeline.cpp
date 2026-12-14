// Copyright 2023-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

#include <boost/container/static_vector.hpp>

#include "common/alignment.h"
#include "common/hash.h"
#include "common/microprofile.h"
#include "video_core/renderer_vulkan/pica_to_vk.h"
#include "video_core/renderer_vulkan/vk_graphics_pipeline.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_render_manager.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/shader_recovery_error.h" // CodexAstraUlt-2: Typed dependency failure.

namespace Vulkan {

MICROPROFILE_DEFINE(Vulkan_Pipeline, "Vulkan", "Pipeline Building", MP_RGB(0, 192, 32));

vk::ShaderStageFlagBits MakeShaderStage(std::size_t index) {
    switch (index) {
    case 0:
        return vk::ShaderStageFlagBits::eVertex;
    case 1:
        return vk::ShaderStageFlagBits::eFragment;
    case 2:
        return vk::ShaderStageFlagBits::eGeometry;
    default:
        LOG_CRITICAL(Render_Vulkan, "Invalid shader stage index!");
        UNREACHABLE();
    }
    return vk::ShaderStageFlagBits::eVertex;
}

u64 StaticPipelineInfo::OptimizedHash(const Instance& instance) const {
    // AstraEH: Preserve guest shader IDs for candidate diagnostics; runtime caches
    // supply effective host-module IDs through ExecutionHash instead.
    return ExecutionHash(instance.IsExtendedDynamicStateSupported(), shader_ids);
}

u16 PipelineInfo::GetFinalColorWriteMask(const Instance& instance) {
    u16 color_write_mask = state.blending.color_write_mask;
    const bool is_logic_op_emulated =
        instance.NeedsLogicOpEmulation() && !state.blending.blend_enable;
    const bool is_logic_op_noop = state.blending.logic_op == Pica::FramebufferRegs::LogicOp::NoOp;
    if (is_logic_op_emulated && is_logic_op_noop) {
        // Color output is disabled by logic operation. We use color write mask to skip
        // color but allow depth write.
        color_write_mask = 0;
    }
    return color_write_mask;
}

Shader::Shader(const Instance& instance) : device{instance.GetDevice()} {}

Shader::Shader(const Instance& instance, vk::ShaderStageFlagBits stage, std::string code)
    : Shader{instance} {
    module = Compile(code, stage, instance.GetDevice());
    // CodexAstraUlt-2: Publish startup failure without unwinding a partly-built
    // renderer. Its first dependent pipeline takes the normal terminal route.
    PublishModule();
}

Shader::~Shader() {
    // FableAi: Libraries compiled from this module go first. Pipelines linked from
    // them stay valid; Vulkan lets a library be destroyed once it has been linked.
    for (const VertexLibrary& library : vertex_libraries) {
        if (device && library.pipeline)
            device.destroyPipeline(library.pipeline);
    }
    if (device && module) {
        device.destroyShaderModule(module);
    }
}

GraphicsPipeline::GraphicsPipeline(const Instance& instance_, RenderManager& renderpass_cache_,
                                   const PipelineInfo& info_, vk::PipelineCache pipeline_cache_,
                                   vk::PipelineLayout layout_, std::array<Shader*, 3> stages_,
                                   Common::ThreadWorker* worker_, PipelineBuildOptions options)
    : Common::AsyncHandle{false, options.completion}, instance{instance_},
      renderpass_cache{renderpass_cache_}, worker{worker_}, pipeline_layout{layout_},
      pipeline_cache{pipeline_cache_}, info{info_}, stages{stages_}, build_options{options} {}

GraphicsPipeline::~GraphicsPipeline() = default;

bool GraphicsPipeline::TryBuild(bool wait_built, bool background_only) {
    // The pipeline is currently being compiled. We can either wait for it
    // or skip the draw.
    if (is_pending) {
        return wait_built;
    }

    // If the shaders haven't been compiled yet, we cannot proceed.
    const bool shaders_pending = std::any_of(
        stages.begin(), stages.end(), [](Shader* shader) { return shader && !shader->IsDone(); });
    if (!wait_built && shaders_pending) {
        return false;
    }

    // Ask the driver if it can give us the pipeline quickly.
    if (!background_only && !shaders_pending &&
        instance.IsPipelineCreationCacheControlSupported() && Build(true)) {
        return true;
    }
    // CodexAstraUlt-2: A failed cache probe is terminal for this object, not a retry.
    if (HasFailed())
        return true;

    // Fallback to (a)synchronous compilation
    // AstraEH: Publish queue time before the worker can read it.
    queued_at = std::chrono::steady_clock::now();
    build_phase.store(0, std::memory_order::relaxed);
    // CodexAstraLocal: Queue allocation is a terminal completion boundary too;
    // a published pipeline must never retain an unfinishable pending state.
    try {
        worker->QueueWork([this] { Build(); });
        is_pending = true;
    } catch (...) {
        MarkFailed();
        return true;
    }
    return wait_built;
}

// AstraEH: Shader pointers are immutable; readiness is published by their atomic flags.
u32 GraphicsPipeline::PendingShaderMask() const noexcept {
    u32 mask = 0;
    for (u32 i = 0; i < stages.size(); ++i) {
        if (stages[i] && !stages[i]->IsDone()) {
            mask |= 1U << i;
        }
    }
    return mask;
}

u64 GraphicsPipeline::Key() const noexcept {
    // AstraEH: Match the runtime map key, including effective shader-module identity.
    return info.state.ExecutionHash(instance.IsExtendedDynamicStateSupported(),
                                    HostShaderIds(stages));
}

// AstraPro: Module object identity is stable until the owning queues are drained.
bool GraphicsPipeline::MatchesExecution(
    const PipelineInfo& candidate, const std::array<u64, MAX_SHADER_STAGES>& shaders) const {
    return HostShaderIds(stages) == shaders &&
           info.state.ExecutionEquals(candidate.state, instance.IsExtendedDynamicStateSupported());
}

bool GraphicsPipeline::Build(bool fail_on_compile_required) {
    // CodexAstraUlt-2: Mandatory and optional jobs both release their waiters.
    // Only a cache-control miss remains pending for a later full build.
    const auto fail = [this](const char* reason) noexcept {
        MarkFailed();
        static std::atomic<u32> reported_failures{};
        if (reported_failures.fetch_add(1, std::memory_order_relaxed) < 8) {
            try {
                // CodexAstraUlt-2 Log Line: At most eight pipeline failures per process.
                LOG_ERROR(Render_Vulkan, "Uberhar pipeline failed: key={:016X} error={} limit=8",
                          Key(), reason);
            } catch (...) {
                // CodexAstraUlt-2: Logging cannot rethrow an already-contained compiler failure.
            }
        }
    };
    try {
        return BuildImpl(fail_on_compile_required);
    } catch (const std::exception& error) {
        fail(error.what());
    } catch (...) {
        fail("unknown compiler exception");
    }
    return false;
}

// FableAi: Returns this pipeline's vertex shader compiled as a pipeline library for the
// render pass and fixed rasterizer state in `whole`, compiling it the first time. Called
// on a GPU-vertex build lane; it takes the vertex shader's library lock, so lanes that
// share a vertex shader compile it once and the others wait and reuse it. Turnip spends
// about 1.4 s on one of these vertex shaders and compiled it again for every pipeline
// that paired it with another fragment shader or blend state. A null result (the driver
// refused the library) makes the caller build the whole pipeline in one piece, as before.
vk::Pipeline GraphicsPipeline::VertexLibrary(const vk::GraphicsPipelineCreateInfo& whole) {
    Shader& vertex = *stages[0];
    // FableAi: With extended dynamic state the cull mode and front face are set per
    // draw, so one library serves them all. Without it they are baked into the library.
    const auto& raster = *whole.pRasterizationState;
    const u32 raster_key = instance.IsExtendedDynamicStateSupported()
                               ? 0
                               : static_cast<u32>(raster.cullMode) |
                                     static_cast<u32>(raster.frontFace) << 8;
    auto* stats = build_options.stats;
    std::scoped_lock lock{vertex.vertex_library_mutex};
    for (const Shader::VertexLibrary& library : vertex.vertex_libraries) {
        if (library.renderpass == whole.renderPass && library.raster_key == raster_key) {
            if (stats && library.pipeline)
                stats->vertex_library_links.fetch_add(1, std::memory_order::relaxed);
            return library.pipeline;
        }
    }
    // FableAi: The pre-rasterization part of a pipeline: the vertex shader, viewport,
    // rasterizer, layout and render pass. The vertex shader is the first stage in `whole`.
    const vk::GraphicsPipelineLibraryCreateInfoEXT part = {
        .flags = vk::GraphicsPipelineLibraryFlagBitsEXT::ePreRasterizationShaders,
    };
    const vk::GraphicsPipelineCreateInfo library_info = {
        .pNext = &part,
        .flags = vk::PipelineCreateFlagBits::eLibraryKHR,
        .stageCount = 1,
        .pStages = whole.pStages,
        .pViewportState = whole.pViewportState,
        .pRasterizationState = whole.pRasterizationState,
        .pDynamicState = whole.pDynamicState,
        .layout = whole.layout,
        .renderPass = whole.renderPass,
    };
    const auto start = std::chrono::steady_clock::now();
    vk::Pipeline built{};
    const vk::Result result = instance.GetDevice().createGraphicsPipelines(
        pipeline_cache, 1, &library_info, nullptr, &built);
    if (result != vk::Result::eSuccess)
        built = nullptr;
    if (stats && built) {
        stats->vertex_libraries.fetch_add(1, std::memory_order::relaxed);
        stats->vertex_library_ns.fetch_add(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - start)
                .count(),
            std::memory_order::relaxed);
    }
    // FableAi: A refusal is recorded too, so it is not asked for again on every build.
    vertex.vertex_libraries.push_back({whole.renderPass, raster_key, built});
    return built;
}

bool GraphicsPipeline::BuildImpl(bool fail_on_compile_required) {
    MICROPROFILE_SCOPE(Vulkan_Pipeline);
    // AstraEH: Timers run once per build, not once per draw. Shader waits are distinct
    // from vkCreateGraphicsPipelines wall time, which may include internal driver locks.
    const auto build_start = std::chrono::steady_clock::now();
    const auto nanoseconds = [](auto duration) -> u64 {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count();
    };
    const u64 queue_ns = queued_at == std::chrono::steady_clock::time_point{}
                             ? 0
                             : nanoseconds(build_start - queued_at);
    std::array<u64, 3> shader_wait_ns{};

    const u32 stride_alignment = instance.GetMinVertexStrideAlignment();
    std::array<vk::VertexInputBindingDescription, MAX_VERTEX_BINDINGS> bindings;
    for (u32 i = 0; i < info.state.vertex_layout.binding_count; i++) {
        const auto& binding = info.state.vertex_layout.bindings[i];
        bindings[i] = vk::VertexInputBindingDescription{
            .binding = binding.binding,
            .stride = Common::AlignUp(binding.byte_count.Value(), stride_alignment),
            .inputRate = binding.fixed.Value() ? vk::VertexInputRate::eInstance
                                               : vk::VertexInputRate::eVertex,
        };
    }

    std::array<vk::VertexInputAttributeDescription, MAX_VERTEX_ATTRIBUTES> attributes;
    for (u32 i = 0; i < info.state.vertex_layout.attribute_count; i++) {
        const auto& attr = info.state.vertex_layout.attributes[i];
        const FormatTraits& traits = instance.GetTraits(attr.type, attr.size);
        attributes[i] = vk::VertexInputAttributeDescription{
            .location = attr.location,
            .binding = attr.binding,
            .format = traits.native,
            .offset = attr.offset,
        };

        // At the end there's always the fixed binding which takes up
        // at least 16 bytes so we should always be able to alias.
        if (traits.needs_emulation) {
            const FormatTraits& comp_four_traits = instance.GetTraits(attr.type, 4);
            attributes[i].format = comp_four_traits.native;
        }
    }

    const vk::PipelineVertexInputStateCreateInfo vertex_input_info = {
        .vertexBindingDescriptionCount = info.state.vertex_layout.binding_count,
        .pVertexBindingDescriptions = bindings.data(),
        .vertexAttributeDescriptionCount = info.state.vertex_layout.attribute_count,
        .pVertexAttributeDescriptions = attributes.data(),
    };

    const vk::PipelineInputAssemblyStateCreateInfo input_assembly = {
        .topology = PicaToVK::PrimitiveTopology(info.state.rasterization.topology),
        .primitiveRestartEnable = false,
    };

    const vk::PipelineRasterizationStateCreateInfo raster_state = {
        .depthClampEnable = false,
        .rasterizerDiscardEnable = false,
        .cullMode = PicaToVK::CullMode(info.state.rasterization.cull_mode,
                                       info.state.rasterization.flip_viewport),
        .frontFace = PicaToVK::FrontFace(info.state.rasterization.cull_mode),
        .depthBiasEnable = false,
        .lineWidth = 1.0f,
    };

    const vk::PipelineMultisampleStateCreateInfo multisampling = {
        .rasterizationSamples = vk::SampleCountFlagBits::e1,
        .sampleShadingEnable = false,
    };

    const vk::PipelineColorBlendAttachmentState colorblend_attachment = {
        .blendEnable = info.state.blending.blend_enable,
        .srcColorBlendFactor = PicaToVK::BlendFunc(info.state.blending.src_color_blend_factor),
        .dstColorBlendFactor = PicaToVK::BlendFunc(info.state.blending.dst_color_blend_factor),
        .colorBlendOp = PicaToVK::BlendEquation(info.state.blending.color_blend_eq),
        .srcAlphaBlendFactor = PicaToVK::BlendFunc(info.state.blending.src_alpha_blend_factor),
        .dstAlphaBlendFactor = PicaToVK::BlendFunc(info.state.blending.dst_alpha_blend_factor),
        .alphaBlendOp = PicaToVK::BlendEquation(info.state.blending.alpha_blend_eq),
        .colorWriteMask =
            static_cast<vk::ColorComponentFlags>(info.GetFinalColorWriteMask(instance)),
    };

    const vk::PipelineColorBlendStateCreateInfo color_blending = {
        .logicOpEnable = !info.state.blending.blend_enable && !instance.NeedsLogicOpEmulation(),
        .logicOp = PicaToVK::LogicOp(info.state.blending.logic_op),
        .attachmentCount = 1,
        .pAttachments = &colorblend_attachment,
        .blendConstants = std::array{1.0f, 1.0f, 1.0f, 1.0f},
    };

    const vk::Viewport viewport = {
        .x = 0.0f,
        .y = 0.0f,
        .width = 1.0f,
        .height = 1.0f,
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };

    const vk::Rect2D scissor = {
        .offset = {0, 0},
        .extent = {1, 1},
    };

    const vk::PipelineViewportStateCreateInfo viewport_info = {
        .viewportCount = 1,
        .pViewports = &viewport,
        .scissorCount = 1,
        .pScissors = &scissor,
    };

    boost::container::static_vector<vk::DynamicState, 14> dynamic_states = {
        vk::DynamicState::eViewport,           vk::DynamicState::eScissor,
        vk::DynamicState::eStencilCompareMask, vk::DynamicState::eStencilWriteMask,
        vk::DynamicState::eStencilReference,   vk::DynamicState::eBlendConstants,
    };

    if (instance.IsExtendedDynamicStateSupported()) {
        constexpr std::array extended = {
            vk::DynamicState::eCullModeEXT,        vk::DynamicState::eDepthCompareOpEXT,
            vk::DynamicState::eDepthTestEnableEXT, vk::DynamicState::eDepthWriteEnableEXT,
            vk::DynamicState::eFrontFaceEXT,       vk::DynamicState::ePrimitiveTopologyEXT,
            vk::DynamicState::eStencilOpEXT,       vk::DynamicState::eStencilTestEnableEXT,
        };
        dynamic_states.insert(dynamic_states.end(), extended.begin(), extended.end());
    }

    const vk::PipelineDynamicStateCreateInfo dynamic_info = {
        .dynamicStateCount = static_cast<u32>(dynamic_states.size()),
        .pDynamicStates = dynamic_states.data(),
    };

    const vk::StencilOpState stencil_op_state = {
        .failOp = PicaToVK::StencilOp(info.state.depth_stencil.stencil_fail_op),
        .passOp = PicaToVK::StencilOp(info.state.depth_stencil.stencil_pass_op),
        .depthFailOp = PicaToVK::StencilOp(info.state.depth_stencil.stencil_depth_fail_op),
        .compareOp = PicaToVK::CompareFunc(info.state.depth_stencil.stencil_compare_op),
    };

    const vk::PipelineDepthStencilStateCreateInfo depth_info = {
        .depthTestEnable = static_cast<u32>(info.state.depth_stencil.depth_test_enable.Value()),
        .depthWriteEnable = static_cast<u32>(info.state.depth_stencil.depth_write_enable.Value()),
        .depthCompareOp = PicaToVK::CompareFunc(info.state.depth_stencil.depth_compare_op),
        .depthBoundsTestEnable = false,
        .stencilTestEnable = static_cast<u32>(info.state.depth_stencil.stencil_test_enable.Value()),
        .front = stencil_op_state,
        .back = stencil_op_state,
    };

    u32 shader_count = 0;
    build_phase.store(1, std::memory_order::relaxed);
    std::array<vk::PipelineShaderStageCreateInfo, MAX_SHADER_STAGES> shader_stages;
    for (std::size_t i = 0; i < stages.size(); i++) {
        Shader* shader = stages[i];
        if (!shader) {
            continue;
        }

        if (!shader->IsDone()) {
            const auto wait_start = std::chrono::steady_clock::now();
            shader->WaitDone();
            shader_wait_ns[i] = nanoseconds(std::chrono::steady_clock::now() - wait_start);
        }
        // CodexAstraUlt-2: Completion includes failed compilation; never pass a
        // missing module to the driver or wait forever for a failed dependency.
        if (shader->HasFailed() || !shader->Handle())
            throw VideoCore::ShaderRecoveryError{};
        shader_stages[shader_count++] = vk::PipelineShaderStageCreateInfo{
            .stage = MakeShaderStage(i),
            .module = shader->Handle(),
            .pName = "main",
        };
    }

    vk::GraphicsPipelineCreateInfo pipeline_info = {
        .stageCount = shader_count,
        .pStages = shader_stages.data(),
        .pVertexInputState = &vertex_input_info,
        .pInputAssemblyState = &input_assembly,
        .pViewportState = &viewport_info,
        .pRasterizationState = &raster_state,
        .pMultisampleState = &multisampling,
        .pDepthStencilState = &depth_info,
        .pColorBlendState = &color_blending,
        .pDynamicState = &dynamic_info,
        .layout = pipeline_layout,
        .renderPass = renderpass_cache.GetRenderpass(info.state.attachments.color,
                                                     info.state.attachments.depth, false),
    };

    // FableAi: Link the vertex shader from its library and give the driver only the
    // fragment shader to compile. Only a vertex-plus-fragment pipeline takes this route,
    // so the two stages sit at indices 0 and 1 of shader_stages.
    const vk::Pipeline vertex_library =
        build_options.vertex_library && !fail_on_compile_required && stages[0] && stages[1] &&
                !stages[2]
            ? VertexLibrary(pipeline_info)
            : vk::Pipeline{};
    const vk::PipelineLibraryCreateInfoKHR linked = {
        .libraryCount = 1,
        .pLibraries = &vertex_library,
    };
    const vk::GraphicsPipelineLibraryCreateInfoEXT remaining = {
        .pNext = &linked,
        .flags = vk::GraphicsPipelineLibraryFlagBitsEXT::eVertexInputInterface |
                 vk::GraphicsPipelineLibraryFlagBitsEXT::eFragmentShader |
                 vk::GraphicsPipelineLibraryFlagBitsEXT::eFragmentOutputInterface,
    };
    if (vertex_library) {
        pipeline_info.pNext = &remaining;
        pipeline_info.stageCount = 1;
        pipeline_info.pStages = &shader_stages[1];
    }

    // AstraEH: Restore normal driver optimization for the compact fallback. The
    // 0.0.5 reduced-optimization experiment still spent seconds in driver builds
    // and disabled GPU optimizations. Loop structure now controls shader size.
    if (fail_on_compile_required) {
        pipeline_info.flags |= vk::PipelineCreateFlagBits::eFailOnPipelineCompileRequiredEXT;
    }

    build_phase.store(2, std::memory_order::relaxed);
    const auto driver_start = std::chrono::steady_clock::now();
    auto result = instance.GetDevice().createGraphicsPipelineUnique(pipeline_cache, pipeline_info);
    const u64 driver_ns = nanoseconds(std::chrono::steady_clock::now() - driver_start);
    if (result.result == vk::Result::eSuccess && result.value) {
        pipeline = std::move(result.value);
    } else if (fail_on_compile_required &&
               result.result == vk::Result::eErrorPipelineCompileRequiredEXT) {
        return false;
    } else {
        // CodexAstraUlt-2: The wrapper publishes failure for every pipeline kind.
        throw VideoCore::ShaderRecoveryError{};
    }

    if (auto* stats = build_options.stats) {
        stats->builds.fetch_add(1, std::memory_order::relaxed);
        stats->queue_ns.fetch_add(queue_ns, std::memory_order::relaxed);
        for (u32 i = 0; i < stages.size(); ++i) {
            stats->shader_wait_ns[i].fetch_add(shader_wait_ns[i], std::memory_order::relaxed);
        }
        stats->driver_ns.fetch_add(driver_ns, std::memory_order::relaxed);
        auto maximum = stats->driver_max_ns.load(std::memory_order::relaxed);
        while (maximum < driver_ns && !stats->driver_max_ns.compare_exchange_weak(
                                          maximum, driver_ns, std::memory_order::relaxed)) {
        }
        const auto total_ns = nanoseconds(std::chrono::steady_clock::now() - build_start);
        if (total_ns + queue_ns >= 50000000 &&
            stats->slow_builds.fetch_add(1, std::memory_order::relaxed) < 20) {
            // AstraEH Log Line: bounded renderer diagnostics; see docs/UBERHAR_DIAGNOSTICS.md.
            LOG_INFO(Render_Vulkan,
                     "Uberhar pipeline build: path={} key={:016X} queue_ms={:.3f} "
                     "vs_wait_ms={:.3f} fs_wait_ms={:.3f} gs_wait_ms={:.3f} driver_ms={:.3f}",
                     build_options.is_fallback ? "fallback_compact" : "specialized", Key(),
                     queue_ns / 1000000.0, shader_wait_ns[0] / 1000000.0,
                     shader_wait_ns[1] / 1000000.0, shader_wait_ns[2] / 1000000.0,
                     driver_ns / 1000000.0);
        }
    }
    driver_build_ns.store(driver_ns, std::memory_order::relaxed);
    build_phase.store(3, std::memory_order::relaxed);
    MarkDone();
    return true;
}

} // namespace Vulkan
