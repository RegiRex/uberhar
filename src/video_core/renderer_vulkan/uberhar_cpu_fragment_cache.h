// CodexAstraLocal: Automatic bounded CPU PSO reuse keeps an exact
// observation key controls probation only, never replaces execution-owner checks.
#pragma once
#include "video_core/renderer_vulkan/vk_graphics_pipeline.h"
#include "video_core/shader/generator/pica_fs_config.h"
#include "video_core/shader/generator/profile.h"
#include "video_core/renderer_vulkan/uberhar_adaptive_cpu_policy.h"
#include "video_core/renderer_vulkan/uberhar_fragment_policy.h"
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
    // FableAi: Storage for the largest bank (see Large). The active prefix is still
    // chosen once at construction, so a small bank behaves as before. FullOwners plus
    // the partial tier is this bank's own ceiling of 256 pipelines; the GPU-vertex bank
    // has a separate ceiling and is not counted here.
    // FableAi: The figure is ReadyFragmentPolicy::CpuFullOwners, which also sizes the
    // fragment-module map, so the two cannot drift apart.
    static constexpr std::size_t FullOwners = ReadyFragmentPolicy::CpuFullOwners;
    static constexpr std::size_t Slots = FullOwners + StaticTevPolicy::MaxPsoOwners,
                                 CpuAttempts = 64 + StaticTevPolicy::MaxPsoAttempts, Count = 2;
    explicit constexpr CpuFragmentPartitions(bool expanded = false) : full_owners{expanded ? 16U : 8U} {}
    // FableAi: The bank the renderer uses holds 248 full specialized pipelines, instead
    // of 8 or 16. Measured on the Thor in
    // Fire Emblem at 4x (Combo, cold): a 16-slot bank, then 64, then 128 each filled
    // during the first mission, and about 56,000 draws went to the generic shader each
    // time, most of them in the combat scene where the GPU was 98-99% busy. A
    // specialized pipeline cost about 7 ms to build there, so room, not build time, is
    // the constraint; a game that needs fewer simply leaves slots empty. The "expanded"
    // setting no longer selects a size. The small sizes stay available through the
    // constructor above for the host checks.
    static constexpr CpuFragmentPartitions Large(bool expanded) {
        CpuFragmentPartitions partitions{expanded};
        partitions.full_owners = FullOwners;
        return partitions;
    }
    static std::size_t Index(const CpuFragmentObservation& key) { return key.static_plan ? 1 : 0; }
    constexpr std::size_t Owners(std::size_t partition) const {
        return partition ? StaticTevPolicy::MaxPsoOwners : full_owners;
    }
    // FableAi: The full tier's starting work credit matches its capacity. It was 64,
    // after which new pipelines were admitted at two a second: Fire Emblem's bank took
    // 55 seconds to reach 134 entries on the Thor for that reason alone.
    static constexpr std::size_t Attempts(std::size_t partition) {
        return partition ? StaticTevPolicy::MaxPsoAttempts : FullOwners;
    }
private:
    std::size_t full_owners; // FableAi: Set once, before the bank is constructed.
};
using ReadyCpuBank = Vulkan::AdaptiveCpu::Cache<CpuFragmentObservation, GraphicsPipeline,
                                               CpuFragmentPartitions>;
} // namespace Vulkan
