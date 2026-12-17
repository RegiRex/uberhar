// Copyright 2026 Uberhar contributors
// Licensed under GPLv2 or any later version; see license.txt.
#pragma once

#include <cstddef>
#include "common/alignment.h"
#include "common/common_types.h"
#include "video_core/pica/regs_pipeline.h"
#include "video_core/pica/regs_shader.h"

namespace Vulkan::ReadyVertexPolicy {
// CodexAstraUlt: Replace AstraPro's obsolete Automatic-only description: both Combo presets
// use the same existing guards. Only complete lists with an empty CPU assembler can move
// without strip/fan tail loss; small batches, uploads and speculative caches remain bounded.
constexpr u32 MinVertices = 96;
constexpr u32 MaxVertices = 65535;
constexpr u32 MaxUploadBytes = 4 * 1024 * 1024;
constexpr std::size_t MaxPrograms = 128;
// FableAi: MaxPipelines is the GPU-vertex bank's own ceiling. It used to be one figure
// shared with the CPU fragment bank: Xenoblade's CPU bank held 247 of the 256, which left
// nine GPU-vertex pipelines for a game that needs hundreds. The two banks now count only
// their own pipelines, so up to 256 of each may exist.
constexpr std::size_t MaxPipelines = 256;
// FableAi: The GPU-vertex bank's own build allowance (see CompileBudget): 256 builds at
// once, then one more every 50 ms. It used to spend the CPU fragment bank's allowance,
// and that bank refuses all new work when its allowance is empty.
// The refill was one every 500 ms, sized for builds of about 1.4 s. With the vertex
// shader linked from a library a build takes about 16 ms on Turnip, and Dark Moon's
// opening asks for up to 13 a second: it emptied the allowance after 142 s, was then
// held to two builds a second with the lanes idle, and ran at 56 to 106% for 25 s
// while 176,000 draws fell back to the CPU path. Where builds are still slow the
// lanes limit them, not this figure.
constexpr u64 InitialWorkCredit = 256;
constexpr u64 WorkRefillMs = 50;
// FableAi: How many GPU-vertex pipelines may build at once. Half the cores less one,
// between one and three: on the Thor's eight cores that is three, which leaves the
// emulation thread, the Vulkan worker and the serial optional lane a core each. There
// was one lane, shared with all other optional work.
constexpr std::size_t MaxBuildLanes = 3;
constexpr std::size_t BuildLanes(std::size_t cores) {
    const std::size_t spare = cores / 2 > 1 ? cores / 2 - 1 : 1;
    return spare < MaxBuildLanes ? spare : MaxBuildLanes;
}
static_assert(BuildLanes(8) == 3 && BuildLanes(6) == 2 && BuildLanes(4) == 1 && BuildLanes(0) == 1);
// FableAi: A GPU-vertex pipeline may be retired to make room only after this many
// frames without a request (TickFrame counts them). It was 8, which is 33 to 130 ms:
// a pipeline that was merely off screen for a moment was destroyed and then rebuilt,
// and one such build took up to 1.7 s of driver time on Turnip. 150 frames is a few
// seconds. It is not longer because a fragment module can only be reclaimed after
// every GPU-vertex pipeline using it has retired.
constexpr u64 IdleFramesBeforeRetire = 150;
// FableAi: The window when the retirement is to free a fragment module instead. A full
// module map keeps new effects on the generic shader for both banks, so a pipeline that
// pins a module gets only the few frames it had before the long window existed.
// FableAi: It is also how long a refused module-pressure request is left alone before
// the retirement looks for a module's last user again.
constexpr u64 IdleFramesBeforeModuleRetire = 8;
// AstraPro: Shader topology also assembles independent triples when no guest GS
// runs and no winding request is pending. IsEmpty alone does NOT prove winding
// is clear: an earlier GS emitter can leave a request for the next triangle.
// Keep the actual guest topology in the pipeline key; both host topologies map
// to triangle lists in pica_to_vk.h. Never admit strip/fan tails by analogy.
enum class Admission : u32 {
    List, ShaderList, Disabled, Debugger, Geometry, Assembly, Winding, Topology,
    TooSmall, TooLarge, Incomplete, Count
};
constexpr Admission Classify(bool automatic, bool debugging, bool assembler_empty, bool geometry,
                             Pica::PipelineRegs::TriangleTopology topology, u32 count,
                             bool pending_winding, bool topology_matches) {
    using Topology = Pica::PipelineRegs::TriangleTopology;
    if (!automatic) return Admission::Disabled;
    if (debugging) return Admission::Debugger;
    if (geometry) return Admission::Geometry;
    if (!assembler_empty) return Admission::Assembly;
    if (!topology_matches || (topology != Topology::List && topology != Topology::Shader))
        return Admission::Topology;
    if (topology == Topology::Shader && pending_winding) return Admission::Winding;
    if (count < MinVertices) return Admission::TooSmall;
    if (count > MaxVertices) return Admission::TooLarge;
    if (count % 3 != 0) return Admission::Incomplete;
    return topology == Topology::Shader ? Admission::ShaderList : Admission::List;
}
constexpr bool IsEligible(Admission admission) {
    return admission == Admission::List || admission == Admission::ShaderList;
}
// CodexAstraUlt: CPU triangle submission aligns opposite quaternion signs before
// interpolation; raw per-vertex quaternions are not equivalent.
// FableAi: This no longer refuses a draw. It returns true for a lit draw that the GPU
// shades with no sign correction, because the device has neither geometry shaders nor
// VK_KHR_fragment_shader_barycentric; the caller only counts those. Refusing them kept
// 1,981,302 of 2,183,928 eligible Xenoblade draws on the CPU, on drivers that offer
// neither path. Stock Azahar on Android and Claudhar shade the same draws this way and
// the owner accepts that image. Where a correction path exists the shaders still use
// it, exactly as before. Not measured on a device yet: the same draw is corrected while
// its pipeline is still being built and it runs on the CPU, and uncorrected afterwards,
// so a triangle whose vertices carry opposite-sign quaternions can change its lighting
// when the pipeline becomes ready or is retired.
constexpr bool LacksQuaternionSignCorrection(bool lighting_enabled, bool geometry_shader,
                                             bool barycentric) {
    return lighting_enabled && !geometry_shader && !barycentric;
}
// CodexAstraUlt-2: CPU input transport repeats an active zero-stride source,
// while the inherited GPU uploader omits it. Keep these draws on CPU until
// their input translation is equivalent; unused loader slots remain eligible.
inline bool HasActiveZeroStrideLoader(const Pica::PipelineRegs& pipeline) {
    for (const auto& loader : pipeline.vertex_attributes.attribute_loaders) {
        if (loader.component_count != 0 && loader.byte_count == 0)
            return true;
    }
    return false;
}
// CodexAstraUlt: Complement the CodexAstraUlt-2 zero-stride fallback with
// reproduced CPU/GPU input differences. The inherited uploader copies stride
// bytes, ignores default flags on loaded attributes, and resolves register aliases
// in loader order instead of ascending attribute order. Keep those draws on CPU;
// this classifier does not alter the inherited Custom-mode uploader.
enum class InputLayoutIssue : u32 { None, ShortStride, DefaultAttribute, RegisterAlias, Count };

constexpr const char* InputLayoutIssueName(InputLayoutIssue issue) {
    switch (issue) {
    case InputLayoutIssue::ShortStride: return "short_stride";
    case InputLayoutIssue::DefaultAttribute: return "default_attribute";
    case InputLayoutIssue::RegisterAlias: return "register_alias";
    default: return "none";
    }
}

inline InputLayoutIssue ClassifyInputLayout(const Pica::PipelineRegs& pipeline,
                                          const Pica::ShaderRegs& shader) {
    const u32 requested = shader.max_input_attribute_index + 1;
    u32 requested_registers = 0;
    for (u32 attribute = 0; attribute < requested; ++attribute) {
        const u32 bit = 1U << shader.GetRegisterForAttribute(attribute);
        if (requested_registers & bit)
            return InputLayoutIssue::RegisterAlias;
        requested_registers |= bit;
    }

    const auto& attributes = pipeline.vertex_attributes;
    for (const auto& loader : attributes.attribute_loaders) {
        if (loader.component_count == 0 || loader.byte_count == 0)
            continue; // CodexAstraUlt: Active zero strides retain their existing guard/accounting.
        u32 offset = 0;
        for (u32 component = 0; component < loader.component_count && component < 12; ++component) {
            const u32 attribute = loader.GetComponent(component);
            if (attribute >= 12) {
                offset = Common::AlignUp(offset, 4);
                offset += (attribute - 11) * 4;
                continue;
            }
            offset = Common::AlignUp(offset, attributes.GetElementSizeInBytes(attribute));
            offset += attributes.GetStride(attribute);
            if (offset > loader.byte_count)
                return InputLayoutIssue::ShortStride;
            if (attribute < requested && attributes.IsDefaultAttribute(attribute))
                return InputLayoutIssue::DefaultAttribute;
            // CodexAstraUlt: A loader outside the CPU's requested attribute range
            // can still overwrite a requested GPU register; it is also an alias.
            if (attribute >= requested &&
                (requested_registers & (1U << shader.GetRegisterForAttribute(attribute))))
                return InputLayoutIssue::RegisterAlias;
        }
    }
    return InputLayoutIssue::None;
}
// AstraPro: Only a completed, successful, exact-state pipeline can replace CPU
// execution. Pending/failed/mismatched handles always retain the original draw.
constexpr bool CanSelect(bool done, bool failed, u64 expected, u64 actual) {
    return done && !failed && expected == actual;
}
// FableAi: resident counts GPU-vertex pipelines only, including one being destroyed.
constexpr bool AtCeiling(std::size_t resident) {
    return resident >= MaxPipelines;
}
constexpr bool CanQueue(std::size_t resident, bool pending) {
    return !AtCeiling(resident) && !pending;
}
// FableAi: True when a pipeline last requested in frame last_request may be retired in
// the given frame.
constexpr bool IdleLongEnough(u64 frame, u64 last_request, bool for_module = false) {
    return frame - last_request >=
           (for_module ? IdleFramesBeforeModuleRetire : IdleFramesBeforeRetire);
}
} // namespace Vulkan::ReadyVertexPolicy
