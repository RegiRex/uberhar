// Copyright 2026 Uberhar contributors
// Licensed under GPLv2 or any later version; see license.txt.
// AstraEH: Exercise production selection with successful/failed completions and
// the CPU admission boundaries. Timeout this test in CI to detect stranded waits.
#include <cstdio>
#include <future>
#include <stdexcept>
#include <thread>
#include "video_core/renderer_vulkan/uberhar_pipeline_policy.h"

struct Pipeline : Common::AsyncHandle {
    explicit Pipeline(Common::AsyncCompletion& completion) : AsyncHandle{false, &completion} {}
    std::atomic_bool failed{};
    bool HasFailed() const {
        return failed.load(std::memory_order_acquire);
    }
    void Fail() {
        failed.store(true, std::memory_order_release);
        MarkDone();
    }
};

void Check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

int main() {
    using namespace Vulkan;
    using Topology = Pica::PipelineRegs::TriangleTopology;
    // FableAi: The limits are named constants now (see uberhar_pipeline_policy.h), so the
    // cases are written against them instead of the old literal 4,096.
    constexpr u32 in_max = CpuBridgeMaxInputVertices;
    constexpr u32 out_max = CpuBridgeMaxOutputVertices;
    static_assert(in_max % 3 == 2 && out_max / 3 + 3 < in_max);
    for (u32 n : {0U, 1U, 2U, in_max, in_max + 1, in_max + 2, 0xffffffffU})
        Check(!CpuBridgeEligible(Topology::List, n), "Unsafe CPU batch admitted");
    for (u32 n : {3U, 6U, 4095U, 4098U, in_max - 2})
        Check(CpuBridgeEligible(Topology::List, n), "Eligible CPU list batch rejected");
    // AstraEH: Every admitted topology must bound expanded output as well as input.
    for (auto topology : {Topology::List, Topology::Shader}) {
        Check(CpuBridgeEligible(topology, 4095), "Complete list incorrectly rejected");
        Check(CpuBridgeEligible(topology, in_max - 2), "Largest complete list rejected");
        Check(CheckCpuBridgeAdmission(topology, 4) == CpuBridgeAdmission::IncompleteList,
              "Incomplete list was not identified");
    }
    for (auto topology : {Topology::Strip, Topology::Fan}) {
        for (u32 n : {3U, 4U, 6U, 1367U, 1368U, 4097U, out_max / 3 + 2})
            Check(CpuBridgeEligible(topology, n), "Isolated strip/fan incorrectly rejected");
        Check(CheckCpuBridgeAdmission(topology, out_max / 3 + 3) == CpuBridgeAdmission::OutputLimit,
              "Expanded output cap was not enforced");
        Check(CheckCpuBridgeAdmission(topology, in_max + 1) == CpuBridgeAdmission::InputLimit,
              "Input cap was not enforced");
        Check(CheckCpuBridgeAdmission(topology, 2) == CpuBridgeAdmission::TooSmall,
              "Incomplete triangle admitted");
    }
    Check(CheckCpuBridgeAdmission(static_cast<Topology>(4), 6) ==
              CpuBridgeAdmission::UnsupportedTopology,
          "Unknown topology admitted");

    // AstraEH: All precompleted combinations, including forced mode, preserve the
    // preference policy while excluding an already-failed experimental handle.
    for (bool force : {false, true}) {
        Common::AsyncCompletion completion;
        Pipeline preferred{completion}, fallback{completion};
        preferred.MarkDone();
        fallback.MarkDone();
        Check(!PipelineWaitRequired(preferred, &fallback, force), "Ready pair would wait");
        Check(SelectUsablePipeline(completion, preferred, &fallback, force) ==
                  (force ? &fallback : &preferred),
              "Wrong ready-pair winner");
        fallback.Fail();
        Check(SelectUsablePipeline(completion, preferred, &fallback, force) == &preferred,
              "Failed fallback selected");
    }
    {
        Common::AsyncCompletion completion;
        Pipeline preferred{completion}, fallback{completion};
        fallback.MarkDone();
        Check(!PipelineWaitRequired(preferred, &fallback, false), "Ready fallback would wait");
        Check(SelectUsablePipeline(completion, preferred, &fallback, false) == &fallback,
              "Ready fallback not selected");
    }

    // AstraEH: A failed fallback is completed, but callers still wait for the
    // accurate pending pipeline. This is the error case the original waiter lacked.
    for (bool force : {false, true}) {
        Common::AsyncCompletion completion;
        Pipeline preferred{completion}, fallback{completion};
        fallback.Fail();
        Check(PipelineWaitRequired(preferred, &fallback, force), "Failure hid a required wait");
        auto selection = std::async(std::launch::async, [&] {
            return SelectUsablePipeline(completion, preferred, &fallback, force);
        });
        Check(selection.wait_for(std::chrono::milliseconds{2}) == std::future_status::timeout,
              "Returned before a usable pipeline existed");
        preferred.MarkDone();
        Check(selection.get() == &preferred, "Did not recover after fallback failure");
    }
    {
        Common::AsyncCompletion completion;
        Pipeline preferred{completion}, fallback{completion};
        preferred.MarkDone();
        auto selection = std::async(std::launch::async, [&] {
            return SelectUsablePipeline(completion, preferred, &fallback, true);
        });
        Check(selection.wait_for(std::chrono::milliseconds{2}) == std::future_status::timeout,
              "Forced fallback did not wait");
        fallback.Fail();
        Check(selection.get() == &preferred, "Forced fallback failure stranded a waiter");
    }
    // CodexAstraUlt-2: Mandatory failure can retain a matching fallback, but
    // failure of both routes is terminal and must release the command worker.
    for (bool force : {false, true}) {
        Common::AsyncCompletion completion;
        Pipeline preferred{completion}, fallback{completion};
        preferred.Fail();
        auto selection = std::async(std::launch::async, [&] {
            return SelectUsablePipeline(completion, preferred, &fallback, force);
        });
        Check(selection.wait_for(std::chrono::milliseconds{2}) == std::future_status::timeout,
              "Failed primary prevented waiting for a usable fallback");
        fallback.MarkDone();
        Check(selection.get() == &fallback, "Failed primary masked a working fallback");
        fallback.Fail();
        bool terminal = false;
        try {
            SelectUsablePipeline(completion, preferred, &fallback, force);
        } catch (const VideoCore::ShaderRecoveryError&) {
            terminal = true;
        }
        Check(terminal, "Two failed pipelines were treated as a usable draw");
    }
    {
        Common::AsyncCompletion completion;
        Pipeline preferred{completion};
        auto selection = std::async(std::launch::async, [&] {
            try {
                SelectUsablePipeline(completion, preferred, static_cast<Pipeline*>(nullptr), false);
                return false;
            } catch (const VideoCore::ShaderRecoveryError&) {
                return true;
            }
        });
        preferred.Fail();
        Check(selection.get(), "Mandatory failure without fallback did not release its waiter");
    }
    std::puts("PASS: CPU admission boundaries and normal/forced failure-aware pipeline selection");
}
