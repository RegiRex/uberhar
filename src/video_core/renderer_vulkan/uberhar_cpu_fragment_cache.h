// CodexAstraLocal: Automatic bounded CPU PSO reuse keeps an exact
// observation key controls probation only, never replaces execution-owner checks.
#pragma once
#include "video_core/renderer_vulkan/vk_graphics_pipeline.h"
#include "video_core/shader/generator/pica_fs_config.h"
#include "video_core/shader/generator/profile.h"
#include "video_core/renderer_vulkan/uberhar_adaptive_cpu_policy.h"
#include "video_core/renderer_vulkan/uberhar_static_tev_policy.h"
namespace Vulkan {
struct CpuFragmentObservation {
    StaticPipelineInfo state;
    Pica::Shader::FSConfig fs;
    Pica::Shader::Profile profile;
    bool dynamic;
    // CodexAstraLocal: Partial probation uses the same canonical family/plan as
    // the module; runtime-only lighting/material changes cannot alias a different
    // program or create independent PSO demand for identical executable state.
    std::optional<Pica::Shader::Generator::GLSL::StaticTevPlan> static_plan{};
    bool operator==(const CpuFragmentObservation& other) const noexcept {
        return dynamic == other.dynamic && state.ExecutionEquals(other.state, dynamic) &&
            fs == other.fs && profile == other.profile && static_plan == other.static_plan;
    }
    u64 Hash() const noexcept {
        // CodexAstraLocal: Profile collisions defer probation through exact equality; this hash
        // deliberately does not read padding or copy the full profile twice.
        return Common::HashCombine(state.ExecutionHash(dynamic, {}), fs.Hash(), dynamic,
            static_plan ? Common::ComputeStructHash64(*static_plan) : 0);
    }
};
// CodexAstraLocal: Preserve the inherited full-specialization allowance by default while
// the additional partial tier has its own smaller renewable work budget. Retirement,
// probation and admission use this same partition, including failed owners.
struct CpuFragmentPartitions {
    // CodexAstraLocal: Storage never moves after a compiler captures a Slot*.
    // Only the construction-frozen active prefix is scanned or admitted.
    // FableAi: Storage for the largest bank (see the constructor). The active prefix
    // is still chosen once at construction, so a small bank behaves as before.
    static constexpr std::size_t Slots = 128 + StaticTevPolicy::MaxPsoOwners,
                                 CpuAttempts = 64 + StaticTevPolicy::MaxPsoAttempts, Count = 2;
    explicit constexpr CpuFragmentPartitions(bool expanded = false) : full_owners{expanded ? 16U : 8U} {}
    // FableAi: The bank the renderer uses: 128 full specialized pipelines, instead of
    // 8 or 16. Measured on the Thor in Fire Emblem at 4x (Combo, cold): the 16-slot bank
    // was full all session, turned away 56,890 draws to the generic shader and destroyed
    // 89 pipelines to make room. A 64-slot bank still filled (70 of 72 with the partial
    // tier) and turned away 55,940 draws in the first mission, so the "expanded" setting
    // no longer selects a smaller size: both values give 128. A specialized pipeline
    // cost about 7 ms to build there, so room, not build time, is the constraint.
    // The small sizes stay available through the constructor above for the host checks.
    static constexpr CpuFragmentPartitions Large(bool expanded) {
        CpuFragmentPartitions partitions{expanded};
        partitions.full_owners = 128U;
        return partitions;
    }
    static std::size_t Index(const CpuFragmentObservation& key) { return key.static_plan ? 1 : 0; }
    constexpr std::size_t Owners(std::size_t partition) const {
        return partition ? StaticTevPolicy::MaxPsoOwners : full_owners;
    }
    static constexpr std::size_t Attempts(std::size_t partition) {
        return partition ? StaticTevPolicy::MaxPsoAttempts : 64;
    }
private:
    std::size_t full_owners; // FableAi: Set once, before the bank is constructed.
};
using ReadyCpuBank = Vulkan::AdaptiveCpu::Cache<CpuFragmentObservation, GraphicsPipeline,
                                               CpuFragmentPartitions>;
} // namespace Vulkan
