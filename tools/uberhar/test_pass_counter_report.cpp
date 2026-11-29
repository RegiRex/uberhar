// Copyright 2026 Uberhar contributors
// Licensed under GPLv2 or any later version. Refer to license.txt.
// CodexAstraUlt-2: Execute extracted production report lifecycle and real fmt
// formatting. Logger delivery is modeled; no driver or file durability is tested.
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include <fmt/format.h>
#include <fmt/ranges.h>
#include "video_core/renderer_vulkan/uberhar_pass_counters.h"
using u64 = std::uint64_t;
using u32 = std::uint32_t;
namespace {
std::vector<std::string> records;
bool drop_next{}, throw_next{};
unsigned checks{};
void Capture(std::string record) {
    if (throw_next) { throw_next = false; throw std::runtime_error("modeled logger failure"); }
    if (drop_next) { drop_next = false; return; }
    records.push_back(std::move(record));
}
void Require(bool okay, const char* message) {
    ++checks;
    if (!okay) { std::cerr << "FAIL " << message << '\n'; std::exit(1); }
}
std::string Field(const std::string& record, const std::string& key) {
    const auto token = " " + key + "=";
    const auto position = record.find(token);
    Require(position != std::string::npos, "complete formatted record field");
    const auto begin = position + token.size();
    return record.substr(begin, record.find(' ', begin) - begin);
}
}
#define LOG_INFO_DIAGNOSTIC(category, ...) Capture(fmt::format(__VA_ARGS__))
namespace Vulkan {
#include "counter-reasons.inc"
struct RenderManager {
#include "counter-fields.inc"
#include "counter-hooks.inc"
    void FinishPassFrame(u64, u64, u64, u64 = 0) noexcept;
    void FinalizePassCounters(u64, u64, u64, u64 = 0) noexcept;
    void UpdatePassCounterIdentity(u64, u64, u64, u64) noexcept;
    void ReportPassCounters(bool) noexcept;
};
#include "counter-report-methods.inc"
}
namespace {
using Manager = Vulkan::RenderManager;
using Kind = Vulkan::PassCounters::Kind;
using Reason = Vulkan::PassEndReason;
void Pass(Manager& m, Kind kind) {
    m.RecordPassBegin(kind, 100);
    m.RecordPassDraw(kind);
    m.RecordPassEnd(kind, Reason::Explicit);
}
void Reports() {
    records.clear();
    Manager m;
    m.counter_enabled = true;
    m.counter_stream = 17;
    Pass(m, Kind::Framebuffer);
    m.FinishPassFrame(10, 20, 3, 0x1234);
    Require(records.size() == 1 && Field(records.back(), "seq") == "1", "first callback emits startup report");
    const auto first = records.back();
    Require(Field(first, "starts") == "[1,0,0,0]" &&
            Field(first, "startup_starts") == "[1,0,0,0]" &&
            Field(first, "complete_callbacks") == "0", "startup report has no invented interval");
    Require(Field(first, "title") == "0000000000001234" && Field(first, "session") == "3" &&
            Field(first, "stream") == "17", "title session and renderer identity formatted");
    Require(Field(first, "callback_top_swaps") == "10" && Field(first, "callback_command_lists") == "20",
            "first callback freezes paired submission identity");
    Pass(m, Kind::Framebuffer);
    m.FinishPassFrame(20, 40, 3, 0x1234);
    Require(records.size() == 1, "ordinary callback does not flood log");
    drop_next = true;
    m.ReportPassCounters(false);
    Require(m.counter_sequence == 2 && records.size() == 1 && m.pass_counters.Window().callbacks == 0,
            "dropped optional record advances sequence and closes window");
    Pass(m, Kind::Utility);
    m.FinishPassFrame(30, 60, 3, 0x1234);
    throw_next = true;
    m.ReportPassCounters(false);
    Require(m.counter_sequence == 3 && records.size() == 1 && m.pass_counters.Frames().callbacks == 2,
            "logger failure cannot erase complete callback totals");
    m.ReportPassCounters(false);
    const auto recovered = records.back();
    Require(Field(recovered, "seq") == "4" && Field(recovered, "starts") == "[2,1,0,0]" &&
            Field(recovered, "complete_callbacks") == "2", "later record recovers cumulative evidence after gaps");
    Require(Field(recovered, "histogram") == "[0,2,0,0,0,0,0,0,0,0,0,0,0,0,0,0]",
            "real fmt joins full cumulative histogram");
    Pass(m, Kind::Presentation);
    m.FinalizePassCounters(40, 80, 3, 0x1234);
    const auto final = records.back();
    Require(Field(final, "final") == "1" && Field(final, "callback") == "3" &&
            Field(final, "complete_callbacks") == "2", "final report never manufactures a callback");
    Require(Field(final, "top_swaps") == "40" && Field(final, "callback_top_swaps") == "30" &&
            Field(final, "command_lists") == "80" && Field(final, "callback_command_lists") == "60",
            "final tail and completed callback denominators stay separate");
    Require(Field(final, "tail_starts") == "[0,0,1,0]" && Field(final, "tail_work") == "1" &&
            Field(final, "scope") == "queued_commands" && Field(final, "frame_scope") == "rasterizer_callback",
            "final tail and measurement scope explicit");
    const auto count = records.size();
    m.FinalizePassCounters(0, 0, 0, 0);
    m.FinishPassFrame(0, 0, 0, 0);
    Require(records.size() == count && m.counter_submissions == 40 && m.counter_finalized,
            "finalization is idempotent and freezes stream");
}
void IdentityAndDisabled() {
    Manager m;
    m.counter_enabled = true;
    m.FinishPassFrame(10, 20, 1, 7);
    m.FinishPassFrame(11, 22, 1, 7);
    Require(m.counter_discontinuities == 0, "monotonic same-session identity is continuous");
    m.FinishPassFrame(5, 23, 1, 7);
    Require(m.counter_discontinuities == 1, "swap reset is a discontinuity");
    m.FinishPassFrame(6, 24, 2, 8);
    Require(m.counter_discontinuities == 2, "changed session or title marks one discontinuity");
    Manager disabled;
    const auto count = records.size();
    Pass(disabled, Kind::Framebuffer);
    disabled.FinishPassFrame(1, 2, 3, 4);
    disabled.FinalizePassCounters(2, 3, 4, 5);
    Require(records.size() == count && disabled.pass_counters.Callback() == 0 &&
            disabled.pass_counters.Total().starts[0] == 0, "disabled instrumentation produces no state or record");
}
}
int main() {
    Reports();
    IdentityAndDisabled();
    std::cout << "PASS pass counter report checks=" << checks << '\n';
}
