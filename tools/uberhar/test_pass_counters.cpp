// Copyright 2026 Uberhar contributors
// Licensed under GPLv2 or any later version. Refer to license.txt.
// CodexAstraUlt-2: Exercise the production counter's conservation and frame
// boundaries without a Vulkan device. Remove only with the pass diagnostics.
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include "video_core/renderer_vulkan/uberhar_pass_counters.h"

namespace {
using Counter = Vulkan::PassCounters;
using Kind = Counter::Kind;
using Compute = Counter::ComputeKind;
using Change = Counter::Change;
using U64 = std::uint64_t;
unsigned checks{};
void Require(bool condition, const char* message) {
    ++checks;
    if (!condition) {
        std::cerr << "FAIL " << message << '\n';
        std::exit(1);
    }
}
template <class Array>
U64 Sum(const Array& values) {
    U64 total{};
    for (const auto value : values) total += value;
    return total;
}
void Passes(Counter& counters, U64 count, Kind kind = Kind::Framebuffer) {
    for (U64 i = 0; i < count; ++i) {
        counters.Begin(kind, 100);
        counters.Draw(kind);
        counters.End(kind, 0);
    }
}
void Categories() {
    Counter c;
    c.FinishFrame();
    for (std::size_t k = 0; k < static_cast<std::size_t>(Kind::Count); ++k) {
        const auto kind = static_cast<Kind>(k);
        c.Begin(kind, 10 + k);
        c.Draw(kind);
        c.Draw(kind);
        c.End(kind, k);
    }
    c.Compute(Compute::Rectangle);
    c.Compute(Compute::Utility);
    c.Reuse(false);
    c.Reuse(true);
    for (std::size_t i = 0; i < static_cast<std::size_t>(Change::Count); ++i)
        c.Changed(static_cast<Change>(i));
    const auto& total = c.Total();
    Require(Sum(total.starts) == 4 && Sum(total.ends) == 4, "all four pass classes conserved");
    Require(Sum(total.draws) == 8 && Sum(total.pixels) == 46, "draws and requested area kept separate");
    for (std::size_t k = 0; k < 4; ++k) {
        Require(total.starts[k] == 1 && total.ends[k] == 1 && total.draws[k] == 2,
                "pass class attribution");
        Require(total.end_reasons[k] == 1, "end reason attribution");
    }
    Require(total.compute == std::array<U64, 2>{1, 1}, "rectangle and utility dispatches separate");
    Require(total.reuse == std::array<U64, 2>{1, 1}, "exact and containment reuse separate");
    Require(Sum(total.changes) == static_cast<U64>(Change::Count), "all change causes counted");
    Require(c.Active() == 0 && Sum(total.anomalies) == 0, "balanced commands have no active pass or anomaly");
    Require(Sum(c.TailStarts()) == 4 && c.TailWork(), "unclosed callback work explicitly retained");
    c.FinishFrame();
    Require(c.Callback() == 2 && c.Frames().callbacks == 1, "startup excluded from full callback denominator");
    Require(c.Frames().min == 4 && c.Frames().max == 4, "one complete callback extrema");
    Require(Sum(c.Frames().histogram) == 1 && Sum(c.TailStarts()) == 0 && !c.TailWork(),
            "frame closure consumes tail once");
}
void StartupAndSpanningPass() {
    Counter c;
    c.Begin(Kind::Framebuffer, 100);
    c.Draw(Kind::Framebuffer);
    c.FinishFrame();
    Require(c.Callback() == 1 && c.Frames().callbacks == 0 && Sum(c.Frames().histogram) == 0,
            "first callback is startup rather than a manufactured frame");
    Require(c.StartupStarts()[0] == 1 && c.Active() == 1, "startup starts and active pass survive boundary");
    c.Draw(Kind::Framebuffer);
    c.End(Kind::Framebuffer, 2);
    c.FinishFrame();
    Require(c.Total().starts[0] == 1 && c.Total().ends[0] == 1 && c.Total().draws[0] == 2,
            "cross-callback pass counted once");
    Require(c.Frames().callbacks == 1 && c.Frames().min == 0 && c.Frames().max == 0 &&
            c.Frames().histogram[0] == 1, "pass end does not invent a second start");
    Require(c.Active() == 0 && Sum(c.Total().anomalies) == 0, "cross-callback lifecycle remains balanced");
}
void HistogramAndWindow() {
    Counter c;
    c.FinishFrame();
    // CodexAstraUlt-2: Distinct boundary values prove the bins' documented range;
    // these counts cannot be advertised as exact percentile values within a bin.
    constexpr std::array<U64, 12> counts{0, 1, 2, 3, 4, 7, 8, 15, 16, 8192, 16383, 16384};
    constexpr std::array<std::size_t, 12> buckets{0, 1, 2, 2, 3, 3, 4, 4, 5, 14, 14, 15};
    std::array<U64, 16> expected{};
    U64 expected_total{};
    for (std::size_t i = 0; i < counts.size(); ++i) {
        Passes(c, counts[i]);
        c.FinishFrame();
        ++expected[buckets[i]];
        expected_total += counts[i];
        Require(c.Frames().histogram == expected, "histogram boundary classification");
        Require(Sum(c.Frames().histogram) == c.Frames().callbacks, "histogram mass equals callback population");
    }
    Require(c.Total().starts[0] == expected_total && c.Frames().min == 0 &&
            c.Frames().max == 16384, "cumulative starts and exact extrema");
    Require(c.Window().callbacks == counts.size() && c.Window().histogram == expected,
            "first report window matches cumulative population");
    c.ResetWindow();
    Require(c.Window().callbacks == 0 && Sum(c.Window().histogram) == 0,
            "report reset clears only window population");
    Require(c.Frames().callbacks == counts.size() && c.Frames().histogram == expected &&
            c.Total().starts[0] == expected_total, "dropped report cannot erase cumulative evidence");
    Passes(c, 3, Kind::Utility);
    c.FinishFrame();
    Require(c.Window().callbacks == 1 && c.Window().min == 3 && c.Window().max == 3 &&
            c.Window().histogram[2] == 1, "fresh window extrema are independent");
    Require(c.Frames().callbacks == counts.size() + 1 && c.Total().starts[1] == 3,
            "window reset retains stream totals");
}
void ComputeAndTail() {
    Counter c;
    c.FinishFrame();
    Passes(c, 1);
    c.Compute(Compute::Rectangle);
    c.Compute(Compute::Utility);
    Passes(c, 1, Kind::Presentation);
    Require(c.Total().transitions == std::array<U64, 2>{1, 1},
            "consecutive compute dispatches do not create extra domain transitions");
    c.FinishFrame();
    c.ResetWindow();
    c.Compute(Compute::Rectangle);
    Require(c.Total().transitions[0] == 2, "frame and report boundaries retain prior domain");
    Require(Sum(c.TailStarts()) == 0 && c.TailWork(), "compute-only tail is not lost");
    const auto before = c.Frames().callbacks;
    c.Begin(Kind::Clear, 7);
    c.End(Kind::Clear, 8);
    Require(c.TailStarts()[3] == 1 && c.Frames().callbacks == before,
            "teardown tail never manufactures a complete callback");
    Counter unframed;
    Passes(unframed, 1, Kind::Presentation);
    Require(unframed.Callback() == 0 && unframed.Frames().callbacks == 0 &&
            Sum(unframed.StartupStarts()) == 0 && unframed.TailStarts()[2] == 1,
            "run without callback preserves only an unframed tail");
}
void Anomalies() {
    // CodexAstraUlt-2: Invalid hook lifecycles remain visible in the log; the
    // diagnostic must neither repair commands nor silently discard their totals.
    Counter c;
    c.Draw(Kind::Utility);
    c.End(Kind::Framebuffer, 0);
    c.Begin(Kind::Framebuffer, 1);
    c.Begin(Kind::Presentation, 2);
    c.End(Kind::Presentation, 7);
    Require(c.Total().anomalies == std::array<U64, 3>{1, 1, 1}, "all lifecycle anomalies observable");
    Require(Sum(c.Total().starts) == 2 && Sum(c.Total().ends) == 2 && Sum(c.Total().draws) == 1,
            "anomalies do not rewrite recorded work");
    // CodexAstraUlt-2: Exact pass reuse may mix utility and guest graphics.
    // Draw categories identify their origin; they do not require a new pass.
    Counter mixed;
    mixed.Begin(Kind::Utility, 1);
    mixed.Draw(Kind::Framebuffer);
    mixed.End(Kind::Utility, 0);
    Require(Sum(mixed.Total().anomalies) == 0 && mixed.Total().draws[0] == 1,
            "legal mixed draw origin does not invent a lifecycle error");
}
}
int main() {
    Categories();
    StartupAndSpanningPass();
    HistogramAndWindow();
    ComputeAndTail();
    Anomalies();
    std::cout << "PASS pass counters checks=" << checks << '\n';
}
