// Copyright 2026 Uberhar contributors
// Licensed under GPLv2 or any later version; see license.txt.
#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include "common/common_types.h"
#include "video_core/renderer_vulkan/uberhar_gpu_vertex_policy.h"

namespace Vulkan::ReadyFragmentPolicy {
// AstraPro: Bound optional specialization independently of mandatory recovery.
// Repeated draw demand, not FPS, controls admission. A miss always retains a CPU
// draw; this gate cannot select a shader or infer that specialization is faster.
// FableAi: Full specialized pipelines the CPU fragment bank holds, each of which may use
// a module of its own. CpuFragmentPartitions::FullOwners is defined from this figure; it
// lives here so that MaxModules can be sized from it without the bank's Vulkan headers.
constexpr std::size_t CpuFullOwners = 248;
// FableAi: Room for a distinct module per full CPU-bank pipeline and per GPU-vertex
// pipeline, sized so that a full CPU bank cannot pin every module. A map of CpuFullOwners
// modules alone sat at 248 of 248 in Dark Moon's opening on the Thor while GPU-vertex
// retirements rose from 184 to 240 in 20 s and only 54 pipelines could be built.
constexpr std::size_t MaxModules = CpuFullOwners + ReadyVertexPolicy::MaxPipelines;
constexpr u32 WarmupDraws = 16;
constexpr bool PreferSpecialized(bool force_generic, bool cacheable) {
    return !force_generic && cacheable;
}
// AstraPro: Only an optional GPU specialization can omit generic transport.
// Any failed promotion re-enters the CPU draw with ready_gpu=false.
constexpr bool NeedsDynamicTransport(bool covered, bool ready_gpu, bool prefer_specialized) {
    return covered && !(ready_gpu && prefer_specialized);
}
constexpr bool CanAdmit(std::size_t resident, bool pending) {
    return resident < MaxModules && !pending;
}

// FableAi: The table is direct-mapped, and two configurations that share an entry reset
// each other's count. At 64 entries Fire Emblem Awakening's ~130 configurations replaced
// one another 5,190 times in one mission, so the table is sized well above MaxModules.
constexpr std::size_t DemandEntries = 1024;
static_assert(DemandEntries >= 2 * MaxModules);
template <typename Key, std::size_t Capacity = DemandEntries, u32 Threshold = WarmupDraws>
class DemandGate {
    static_assert(Capacity > 0 && Threshold > 0);
    struct Entry {
        std::optional<Key> key;
        u64 hash{};
        u32 count{};
    };
public:
    // AstraPro: A hash collision can defer work, never alias two shader configs.
    // Saturate counts to avoid wrap and retain no guest pointers or vertex data.
    bool Observe(u64 hash, const Key& key) {
        auto& entry = entries[hash % Capacity];
        if (!entry.key || entry.hash != hash || !(*entry.key == key)) {
            replacements += entry.key.has_value();
            entry = Entry{key, hash, 1};
        } else if (entry.count < Threshold) {
            ++entry.count;
        }
        return entry.count >= Threshold;
    }
    u64 Replacements() const { return replacements; }
private:
    std::array<Entry, Capacity> entries{};
    u64 replacements{};
};
} // namespace Vulkan::ReadyFragmentPolicy
