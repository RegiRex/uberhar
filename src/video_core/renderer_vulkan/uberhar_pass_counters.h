// Copyright 2026 Uberhar contributors
// Licensed under GPLv2 or any later version; see license.txt.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace Vulkan {

// CodexAstraUlt-2 TEST-ONLY LOG: Owner-thread accounting of queued commands,
// independent of timestamp queries. Remove after pass-boundary qualification.
// Fixed storage introduces no allocation, clock read, GPU command or wait.
class PassCounters {
public:
    using Count = std::uint64_t;
    enum class Kind : std::size_t { Framebuffer, Utility, Presentation, Clear, Count };
    enum class ComputeKind : std::size_t { Rectangle, Utility, Count };
    enum class Change : std::size_t {
        PolicySubmission, Framebuffer, Renderpass, ClearState,
        AreaOnlyEligible, AreaOnlyGuarded, Other, Count
    };
    static constexpr std::size_t KindCount = static_cast<std::size_t>(Kind::Count);
    static constexpr std::size_t EndReasonCount = 10;
    static constexpr std::size_t HistogramSize = 16;

    // CodexAstraUlt-2: Cumulative totals survive optional logger omissions;
    // arrays follow the enum order and never represent GPU completion or traffic.
    struct Totals {
        std::array<Count, KindCount> starts{}, ends{}, draws{}, pixels{};
        std::array<Count, 2> compute{};
        std::array<Count, EndReasonCount> end_reasons{};
        std::array<Count, 7> changes{};
        std::array<Count, 2> reuse{}, transitions{};
        std::array<Count, 3> anomalies{};
        Count work_events{};
    };
    struct FrameStats {
        Count callbacks{}, min{}, max{};
        std::array<Count, HistogramSize> histogram{};
        void Add(Count count) noexcept {
            if (!callbacks || count < min) min = count;
            if (count > max) max = count;
            ++callbacks;
            ++histogram[Bucket(count)];
        }
    };

    // CodexAstraUlt-2: Zero and one have exact buckets; later buckets are
    // powers-of-two ranges, with the final bucket covering every value >=16384.
    static constexpr std::size_t Bucket(Count value) noexcept {
        std::size_t bucket{};
        while (value && bucket + 1 < HistogramSize) {
            ++bucket;
            value >>= 1;
        }
        return bucket;
    }

    void Begin(Kind kind, Count pixels) noexcept {
        const auto index = static_cast<std::size_t>(kind);
        if (active) ++total.anomalies[0];
        active = index + 1;
        ++total.starts[index];
        total.pixels[index] += pixels;
        if (last_work == Work::Compute) ++total.transitions[1];
        last_work = Work::Graphics;
        ++total.work_events;
    }
    void End(Kind kind, std::size_t reason) noexcept {
        const auto index = static_cast<std::size_t>(kind);
        if (active != index + 1) ++total.anomalies[1];
        active = 0;
        ++total.ends[index];
        if (reason < total.end_reasons.size()) ++total.end_reasons[reason];
        ++total.work_events;
    }
    void Draw(Kind kind) noexcept {
        const auto index = static_cast<std::size_t>(kind);
        // CodexAstraUlt-2: Identical managed passes may be reused across utility
        // and framebuffer callers. Draw kind names its origin, not the pass owner.
        if (!active) ++total.anomalies[2];
        ++total.draws[index];
        ++total.work_events;
    }
    void Compute(ComputeKind kind) noexcept {
        if (last_work == Work::Graphics) ++total.transitions[0];
        last_work = Work::Compute;
        ++total.compute[static_cast<std::size_t>(kind)];
        ++total.work_events;
    }
    void Reuse(bool contained) noexcept { ++total.reuse[contained ? 1 : 0]; }
    void Changed(Change change) noexcept { ++total.changes[static_cast<std::size_t>(change)]; }

    // CodexAstraUlt-2: The first callback bounds startup work, not a complete
    // callback-to-callback interval. A final tail never manufactures a frame.
    // An active pass may cross a callback: count starts, never forcibly end it.
    void FinishFrame() noexcept {
        if (!callback) {
            startup_starts = total.starts;
        } else {
            Count starts{};
            for (std::size_t i = 0; i < KindCount; ++i) starts += total.starts[i] - boundary_starts[i];
            frames.Add(starts);
            window.Add(starts);
        }
        ++callback;
        boundary_starts = total.starts;
        boundary_work_events = total.work_events;
    }
    void ResetWindow() noexcept { window = {}; }
    const Totals& Total() const noexcept { return total; }
    const FrameStats& Frames() const noexcept { return frames; }
    const FrameStats& Window() const noexcept { return window; }
    const std::array<Count, KindCount>& StartupStarts() const noexcept { return startup_starts; }
    std::array<Count, KindCount> TailStarts() const noexcept {
        std::array<Count, KindCount> result{};
        for (std::size_t i = 0; i < KindCount; ++i) result[i] = total.starts[i] - boundary_starts[i];
        return result;
    }
    bool TailWork() const noexcept { return total.work_events != boundary_work_events; }
    Count Callback() const noexcept { return callback; }
    Count Active() const noexcept { return active; }

private:
    enum class Work { None, Graphics, Compute };
    Totals total{};
    FrameStats frames{}, window{};
    std::array<Count, KindCount> startup_starts{}, boundary_starts{};
    Count callback{}, active{}, boundary_work_events{};
    Work last_work{Work::None};
};

} // namespace Vulkan
