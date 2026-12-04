// Copyright 2026 Uberhar contributors
// Licensed under GPLv2 or any later version; see license.txt.
// AstraEH: Small shared policies for bounded CPU routing and failure-aware waits.
#pragma once
#include "common/async_handle.h"
#include "video_core/pica/regs_pipeline.h"
#include "video_core/shader_recovery_error.h" // CodexAstraUlt-2: Terminal selection.

namespace Vulkan {

// AstraEH: Bound both CPU input work and expanded triangle output. The PICA core
// isolates admitted batches from persistent assembly state before loading vertices.
enum class CpuBridgeAdmission : u32 {
    Eligible,
    TooSmall,
    InputLimit,
    IncompleteList,
    OutputLimit,
    UnsupportedTopology,
    Count,
};

// FableAi: The largest batch the CPU bridge accepts, as input vertices and as vertices
// after strips and fans are expanded to triangles. These were 4,096. On the Thor,
// Fire Emblem's first mission issued about 10,000 larger draws in 37 seconds, and each
// one whose pipeline was still compiling had to wait for it (frames of 350-950 ms)
// because the bridge refused it. Shading a batch on the CPU measured about 0.2 us per
// vertex there, so even the new maximum costs a few milliseconds against a wait of
// hundreds. The output bound keeps one expanded strip or fan near 7 MiB of vertex data.
inline constexpr u32 CpuBridgeMaxInputVertices = 32768;
inline constexpr u32 CpuBridgeMaxOutputVertices = 65536;

constexpr CpuBridgeAdmission CheckCpuBridgeAdmission(Pica::PipelineRegs::TriangleTopology topology,
                                                     u32 vertices) {
    using Topology = Pica::PipelineRegs::TriangleTopology;
    if (vertices < 3)
        return CpuBridgeAdmission::TooSmall;
    if (vertices > CpuBridgeMaxInputVertices)
        return CpuBridgeAdmission::InputLimit;
    switch (topology) {
    case Topology::List:
    case Topology::Shader:
        return vertices % 3 == 0 ? CpuBridgeAdmission::Eligible
                                 : CpuBridgeAdmission::IncompleteList;
    case Topology::Strip:
    case Topology::Fan:
        return (vertices - 2) * 3 <= CpuBridgeMaxOutputVertices ? CpuBridgeAdmission::Eligible
                                          : CpuBridgeAdmission::OutputLimit;
    default:
        return CpuBridgeAdmission::UnsupportedTopology;
    }
}

constexpr bool CpuBridgeEligible(Pica::PipelineRegs::TriangleTopology topology, u32 vertices) {
    return CheckCpuBridgeAdmission(topology, vertices) == CpuBridgeAdmission::Eligible;
}

template <typename Pipeline>
bool PipelineWaitRequired(const Pipeline& preferred, const Pipeline* alternative, bool force) {
    if (force && alternative) {
        return !alternative->IsDone() || (alternative->HasFailed() && !preferred.IsDone());
    }
    return (!preferred.IsDone() || preferred.HasFailed()) &&
           (!alternative || !alternative->IsDone() || alternative->HasFailed());
}

// AstraEH: Completion is distinct from usability. A failed experiment must wake
// waiters and select the accurate preferred pipeline, never a null Vulkan handle.
// The preferred path is the established specialized renderer (or a verified ready bridge).
template <typename Pipeline>
Pipeline* SelectUsablePipeline(Common::AsyncCompletion& completion, Pipeline& preferred,
                               Pipeline* alternative, bool force) {
    if (alternative) {
        if (force) {
            if (!alternative->IsDone())
                alternative->WaitDone();
        } else if (!preferred.IsDone() && !alternative->IsDone()) {
            completion.WaitAny(preferred, *alternative);
        }
        // CodexAstraUlt-2: Failed mandatory work may still use an exact fallback.
        if (preferred.IsDone() && preferred.HasFailed() && !alternative->IsDone())
            alternative->WaitDone();
        if (alternative->IsDone() && !alternative->HasFailed() &&
            (force || !preferred.IsDone() || preferred.HasFailed())) {
            return alternative;
        }
    }
    if (!preferred.IsDone())
        preferred.WaitDone();
    // CodexAstraUlt-2: Both routes failed; callers must terminate this stream.
    if (preferred.HasFailed())
        throw VideoCore::ShaderRecoveryError{};
    return &preferred;
}

} // namespace Vulkan
