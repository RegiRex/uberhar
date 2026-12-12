// Copyright 2026 Uberhar contributors
// Licensed under GPLv2 or any later version; see license.txt.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include "common/common_types.h"

namespace Core {

// FableAi: Decides how much of the New 3DS's processor clock a title is given when the
// host cannot run it in real time at all of it.
//
// A title at 804 MHz gets three times the instructions per frame. One that uses them all
// whatever it is given, such as a thread that never sleeps, costs the host three times
// the work too. On a host without that to spare the whole game would run slow, where at
// the Old 3DS's clock it ran at full speed. Such a title is given what the host manages
// and gets the rest back when there is room. The clock never goes below the Old 3DS's,
// so a title that asked for nothing more is never touched.
//
// The idea and the thresholds follow the processor-clock governor in Azahar RF
// (rfandango/azahar-rf, core/heuristics/clock_governor_policy.h). This one judges load
// against real time only, keeps the Old 3DS clock as its floor, and counts idle ticks
// itself. It holds no reference to Timing or Settings, so a test can drive it directly.
class ClockGovernor {
public:
    /// A VBlank whose host work exceeds this is a pause or a load, not a measurement.
    static constexpr s64 NotAMeasureUs = 250'000;
    /// VBlanks in one measured stretch, about a sixth of a second.
    static constexpr u32 StretchVBlanks = 10;
    /// Host work per emulated time above which the clock is lowered.
    static constexpr double TooMuch = 0.93;
    /// The load a change of clock aims for.
    static constexpr double Aim = 0.85;
    /// Load below which the clock may rise again.
    static constexpr double Room = 0.80;
    /// Share of a stretch the busiest core must be running for the load to be the title's
    /// own instructions rather than a wait for the GPU or a file.
    static constexpr double AllOfIt = 0.9;
    /// Largest rise per stretch.
    static constexpr double StepUp = 1.1;
    static constexpr std::size_t MaxCores = 4;

    /// Emulation thread, once per stretch. Returns the multiplier to grant given the one
    /// in force, the one asked for, the host's work per emulated time in the stretch and
    /// the running share of the busiest core.
    static constexpr double Evaluate(double granted, double asked, double load, double busiest) {
        if (asked <= 1.0)
            return 1.0;
        granted = std::clamp(granted, 1.0, asked);
        if (load > TooMuch && busiest > AllOfIt)
            return std::clamp(granted * Aim / load, 1.0, asked);
        if (load < Room && granted < asked)
            return std::min(asked, granted * std::min(StepUp, Aim / std::max(load, 0.01)));
        return granted;
    }

    /// Emulation thread, once per VBlank, with the emulated time since the last call, the
    /// time the host worked for it (the frame limiter's sleep left out) and each core's
    /// total and idle ticks so far. Returns the multiplier to grant; it changes only at
    /// the end of a stretch.
    double StepVBlank(double granted, double asked, s64 emulated_us_in, s64 work_us_in,
                      std::size_t cores, const std::array<u64, MaxCores>& core_ticks,
                      const std::array<u64, MaxCores>& core_idle) {
        if (emulated_us_in <= 0 || work_us_in < 0 || work_us_in > NotAMeasureUs) {
            Reset();
            return granted;
        }
        emulated_us += emulated_us_in;
        work_us += work_us_in;
        if (++vblanks < StretchVBlanks)
            return granted;

        double busiest = 0.0;
        for (std::size_t core = 0; core < std::min(cores, MaxCores); ++core) {
            const u64 passed = core_ticks[core] - ticks[core];
            const u64 idled = core_idle[core] - idle[core];
            if (has_baseline && passed > 0 && idled <= passed)
                busiest = std::max(busiest, 1.0 - static_cast<double>(idled) / passed);
        }
        ticks = core_ticks;
        idle = core_idle;
        const double load = static_cast<double>(work_us) / static_cast<double>(emulated_us);
        const bool measured = has_baseline;
        vblanks = 0;
        emulated_us = work_us = 0;
        has_baseline = true;
        // The first stretch only records where the cores' counters stand.
        return measured ? Evaluate(granted, asked, load, busiest) : granted;
    }

    void Reset() {
        *this = ClockGovernor{};
    }

private:
    u32 vblanks{};
    s64 emulated_us{}, work_us{};
    bool has_baseline{};
    std::array<u64, MaxCores> ticks{}, idle{};
};

} // namespace Core
