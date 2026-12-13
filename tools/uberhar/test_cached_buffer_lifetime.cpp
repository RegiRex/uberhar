// CodexAstraLocal: Exercise production ring and cached-upload methods with real
// PICA data types. The scheduler deliberately holds consumers until a checked
// tick wait; this is a lifetime/control proof, not Vulkan execution or timing.
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <tuple>
#include <vector>
#include "common/alignment.h"
#include "video_core/pica/pica_core.h"
#include "video_core/shader/generator/shader_uniforms.h"
#define private public
#include "video_core/renderer_vulkan/vk_stream_buffer.h"
#undef private

// CodexAstraLocal: Named failures let the driver distinguish a sensitive
// lifetime/invalidation defect from compilation failures and unrelated crashes.
static unsigned checks{};
static void Require(bool value, const char* reason) {
    ++checks;
    if (!value) throw std::runtime_error(reason);
}
#undef ASSERT
#undef ASSERT_MSG
#define ASSERT(x) Require(bool(x), "production assertion: " #x)
#define ASSERT_MSG(x, ...) ASSERT(x)

namespace Vulkan {
constexpr u64 WATCHES_RESERVE_CHUNK = 8;
class Instance {
public:
    u64 NonCoherentAtomSize() const { return 16; }
};

// CodexAstraLocal: Execute queued readers before a successful wait returns.
// Current-tick waits model the real scheduler's submit-before-wait behavior.
class Scheduler {
public:
    u64 tick{1}, completed{};
    std::vector<u64> waits;
    std::vector<std::pair<u64, std::function<void()>>> draws;
    u64 CurrentTick() const { return tick; }
    // FableAi: The two-half ring asks this before it reads the clock for its wait counter.
    bool IsFree(u64 target) const { return target <= completed; }
    void Record(std::function<void()> work) { draws.emplace_back(tick, std::move(work)); }
    void Wait(u64 target) {
        waits.push_back(target);
        if (target <= completed) return;
        if (target >= tick) tick = target + 1;
        for (auto& [at, work] : draws) {
            if (work && at <= target) { work(); work = {}; }
        }
        completed = target;
    }
};

// CodexAstraLocal: Only allocation and Vulkan visibility endpoints are replaced;
// Map/Commit/MarkDrawUse/watches are exact extracted production definitions.
StreamBuffer::StreamBuffer(const Instance& i, Scheduler& s, vk::BufferUsageFlags u,
                           u64 n, BufferType t)
    : instance{i}, scheduler{s}, stream_buffer_size{n}, usage{u}, type{t}, is_coherent{true} {
    mapped = new u8[n]{};
    ReserveWatches(current_watches, 8);
    ReserveWatches(previous_watches, 8);
}
StreamBuffer::~StreamBuffer() { delete[] mapped; }
#include "ring.inc"

using namespace Pica::Shader::Generator;
constexpr u32 UniformAlignment = 16;
constexpr u32 UniformSize = Common::AlignUp<u32>(sizeof(VSPicaUniformData), UniformAlignment) +
                            Common::AlignUp<u32>(sizeof(VSUniformData), UniformAlignment) +
                            Common::AlignUp<u32>(sizeof(FSUniformData), UniformAlignment);
constexpr u32 ProcSize = sizeof(Common::Vec2f) * 128 * 3 + sizeof(Common::Vec4f) * 256 * 2;
constexpr u32 LightFogSize = sizeof(Common::Vec2f) * (256 * Pica::LightingRegs::NumLightingSampler + 128);

// CodexAstraLocal: Cache the actual three UBO offsets and real prepared LUT
// offsets. A wrap must refresh every block, even when only one was dirty.
struct RasterizerVulkan {
    struct State {
        Pica::PicaCore::Lighting lighting{};
        Pica::PicaCore::Fog fog{};
        Pica::PicaCore::ProcTex proctex{};
        Pica::ShaderSetup vs_setup{};
    } pica;
    struct Pipeline {
        std::array<u32, 3> offsets{};
        void UpdateRange(u32 slot, u32 offset) { offsets.at(slot) = offset; }
    } pipeline_cache;
    VSUniformData vs_data{};
    FSUniformData fs_data{};
    bool vs_data_dirty{true}, fs_data_dirty{true};
    const u32 uniform_buffer_alignment{UniformAlignment};
    const u32 uniform_size_aligned_vs_pica{Common::AlignUp<u32>(sizeof(VSPicaUniformData), UniformAlignment)};
    const u32 uniform_size_aligned_vs{Common::AlignUp<u32>(sizeof(VSUniformData), UniformAlignment)};
    const u32 uniform_size_aligned_fs{Common::AlignUp<u32>(sizeof(FSUniformData), UniformAlignment)};
    StreamBuffer uniform_buffer, texture_buffer, texture_lf_buffer;
    // FableAi: Built as production builds them, as two-half rings. Each half holds two
    // full uploads, so a stay in a half has a full upload followed by a partial one whose
    // draws still read the clean blocks of the first.
    RasterizerVulkan(const Instance& i, Scheduler& s)
        : uniform_buffer{i, s, 0, UniformSize * 4, BufferType::Stream,
                         StreamBuffer::Reuse::TwoHalves},
          texture_buffer{i, s, 0, ProcSize * 4, BufferType::Stream,
                         StreamBuffer::Reuse::TwoHalves},
          texture_lf_buffer{i, s, 0, LightFogSize * 4, BufferType::Stream,
                            StreamBuffer::Reuse::TwoHalves} {}
    void SyncAndUploadLUTs();
    void SyncAndUploadLUTsLF();
    void UploadUniforms(bool accelerate_draw);
    void MarkCachedShaderBuffersUsed();
};
#include "uploads.inc"

// CodexAstraLocal: A read list snapshots exact consumed ranges without retaining
// a second implementation of register conversion or changing production offsets.
struct Range {
    StreamBuffer* ring;
    u32 offset;
    std::vector<u8> expected;
};
static std::vector<Range> Ranges(RasterizerVulkan& r, unsigned kind) {
    std::vector<Range> out;
    auto add = [&](StreamBuffer& ring, u32 offset, u32 bytes) {
        Require(offset + bytes <= ring.stream_buffer_size, "range in ring");
        out.push_back({&ring, offset, {ring.mapped + offset, ring.mapped + offset + bytes}});
    };
    if (kind == 0) {
        add(r.uniform_buffer, r.pipeline_cache.offsets[0], sizeof(VSPicaUniformData));
        add(r.uniform_buffer, r.pipeline_cache.offsets[1], sizeof(VSUniformData));
        add(r.uniform_buffer, r.pipeline_cache.offsets[2], sizeof(FSUniformData));
    } else if (kind == 1) {
        for (int offset : {r.fs_data.proctex_noise_lut_offset, r.fs_data.proctex_color_map_offset,
                           r.fs_data.proctex_alpha_map_offset})
            add(r.texture_buffer, offset * sizeof(Common::Vec2f), 128 * sizeof(Common::Vec2f));
        for (int offset : {r.fs_data.proctex_lut_offset, r.fs_data.proctex_diff_lut_offset})
            add(r.texture_buffer, offset * sizeof(Common::Vec4f), 256 * sizeof(Common::Vec4f));
    } else {
        for (unsigned i = 0; i < Pica::LightingRegs::NumLightingSampler; ++i)
            add(r.texture_lf_buffer, r.fs_data.lighting_lut_offset[i / 4][i % 4] * sizeof(Common::Vec2f),
                256 * sizeof(Common::Vec2f));
        add(r.texture_lf_buffer, r.fs_data.fog_lut_offset * sizeof(Common::Vec2f), 128 * sizeof(Common::Vec2f));
    }
    return out;
}
static void CheckRanges(const std::vector<Range>& ranges) {
    for (const auto& range : ranges)
        Require(std::memcmp(range.ring->mapped + range.offset, range.expected.data(),
                            range.expected.size()) == 0, "queued cached draw bytes overwritten");
}
static void Seed(RasterizerVulkan& r, u32 value) {
    // CodexAstraLocal: Distinct nonzero table members expose partial refreshes;
    // use real source encodings and unchanged upload conversions.
    for (unsigned t = 0; t < r.pica.lighting.luts.size(); ++t)
        for (unsigned i = 0; i < 256; ++i) r.pica.lighting.luts[t][i].raw = (value + t * 19 + i) & 0xffffff;
    for (unsigned i = 0; i < 128; ++i) {
        r.pica.fog.lut[i].raw = (value + i * 7) & 0xffffff;
        r.pica.proctex.noise_table[i].raw = value + i;
        r.pica.proctex.color_map_table[i].raw = value + i * 3;
        r.pica.proctex.alpha_map_table[i].raw = value + i * 5;
    }
    for (unsigned i = 0; i < 256; ++i) {
        r.pica.proctex.color_table[i].raw = 0x80402010 + value + i;
        r.pica.proctex.color_diff_table[i].raw = 0x03020100 + value + i;
    }
    r.vs_data.enable_clip1 = value & 1;
    r.fs_data.alphatest_ref = value & 255;
    r.pica.vs_setup.uniforms.b[0] = (value & 2) != 0;
    r.pica.vs_setup.uniforms_dirty = true;
}
static void Upload(RasterizerVulkan& r) {
    r.SyncAndUploadLUTs(); r.SyncAndUploadLUTsLF(); r.UploadUniforms(true);
}

// FableAi: Changes one cached member of one ring, so the next Upload is a partial one
// that leaves the ring's other blocks clean at the offsets they already have.
static void Dirty(RasterizerVulkan& r, unsigned kind, u32 n) {
    if (kind == 0) { r.fs_data.alphatest_ref = static_cast<int>((n * 37 + 11) & 255); r.fs_data_dirty = true; }
    if (kind == 1) { r.pica.proctex.color_table[n & 255].raw ^= 0x777 + n; r.pica.proctex.lut_dirty.Assign(1); }
    if (kind == 2) { r.pica.fog.lut[n & 127].raw ^= 0x777 + n; r.pica.fog.lut_dirty = true; }
}
static StreamBuffer& Ring(RasterizerVulkan& r, unsigned kind) {
    return kind == 0 ? r.uniform_buffer : kind == 1 ? r.texture_buffer : r.texture_lf_buffer;
}
// FableAi: True when every cached block of the ring lies in the half uploads now go to.
static bool InActiveHalf(RasterizerVulkan& r, unsigned kind) {
    auto& ring = Ring(r, kind);
    const u64 half = ring.stream_buffer_size / 2;
    const u64 low = ring.active_half ? half : 0;
    for (const auto& range : Ranges(r, kind))
        if (range.offset < low || range.offset + range.expected.size() > low + half) return false;
    return true;
}
// FableAi: Queues a draw that later checks the exact bytes every cached block of the
// ring holds now. It runs only when the scheduler is made to wait for its tick.
static void QueueReader(Scheduler& scheduler, RasterizerVulkan& r, unsigned kind, bool mark = true) {
    scheduler.Record([ranges = Ranges(r, kind)] { CheckRanges(ranges); });
    if (mark) r.MarkCachedShaderBuffersUsed();
}

// FableAi: One ring through a full lap: lower half, upper half, lower half again. Byte
// checks by queued readers come first; the bookkeeping is asserted after the last drain
// so a broken fence shows up as overwritten bytes and not as a counter mismatch.
static void Lifetime(unsigned kind, bool pass_flush, bool complete) {
    Instance instance;
    Scheduler scheduler;
    RasterizerVulkan r{instance, scheduler};
    Seed(r, 57); Upload(r);
    auto& ring = Ring(r, kind);
    Require(ring.active_half == 0 && ring.half_switches == 0, "first upload stays in the lower half");
    QueueReader(scheduler, r, kind);
    scheduler.Wait(1);
    Require(scheduler.completed == 1, "first consumer completed");
    const auto position = ring.offset;
    const auto waits = scheduler.waits.size();
    Upload(r); // Exact clean fast paths: nothing is mapped.
    Require(ring.offset == position, "clean reuse maps nothing");
    Require(scheduler.waits.size() == waits, "clean reuse does not wait");
    if (pass_flush) scheduler.tick = 4; // Final pass/index Map advanced the tick.
    const auto consume_tick = scheduler.CurrentTick();
    QueueReader(scheduler, r, kind); // Reads blocks whose upload tick is long finished.
    if (complete) scheduler.Wait(consume_tick);
    // FableAi: A partial upload fits in the lower half. Its draw reads one new block and
    // the clean blocks uploaded at the start of the stay.
    Dirty(r, kind, 1); Upload(r);
    Require(ring.active_half == 0 && ring.half_switches == 0, "partial upload stays in its half");
    QueueReader(scheduler, r, kind);
    const auto leave_tick = scheduler.CurrentTick();
    // FableAi: The next upload does not fit. It must move to the upper half, refresh every
    // cached block there, and wait for nothing: that half has never been read.
    Dirty(r, kind, 2);
    RasterizerVulkan expected{instance, scheduler};
    expected.pica = r.pica; expected.vs_data = r.vs_data; expected.fs_data = r.fs_data;
    expected.pica.lighting.lut_dirty = expected.pica.lighting.LutAllDirty;
    expected.pica.fog.lut_dirty = true; expected.pica.proctex.table_dirty = expected.pica.proctex.TableAllDirty;
    expected.pica.vs_setup.uniforms_dirty = true;
    Upload(r);
    const auto first_switches = ring.half_switches, first_waits = ring.wrap_waits;
    const auto first_fence = ring.half_fence[0];
    Require(ring.active_half == 1 && InActiveHalf(r, kind), "all cached blocks refreshed at wrap");
    Upload(expected);
    const auto actual_ranges = Ranges(r, kind), expected_ranges = Ranges(expected, kind);
    Require(actual_ranges.size() == expected_ranges.size(), "same cached block population");
    for (std::size_t i = 0; i < actual_ranges.size(); ++i)
        Require(actual_ranges[i].expected == expected_ranges[i].expected, "all cached blocks refreshed at wrap");
    QueueReader(scheduler, r, kind);
    Dirty(r, kind, 3); Upload(r);
    Require(ring.active_half == 1 && ring.half_switches == first_switches, "partial upload stays in its half");
    QueueReader(scheduler, r, kind);
    if (complete) scheduler.Wait(scheduler.CurrentTick());
    // FableAi: Back to the lower half. Unless the GPU already passed the tick at which it
    // was left, the ring must wait for that tick before it overwrites what the queued
    // readers above still read. A missing or too-early wait fails in CheckRanges below.
    Dirty(r, kind, 4); Upload(r);
    Require(ring.active_half == 0 && InActiveHalf(r, kind), "all cached blocks refreshed at wrap");
    QueueReader(scheduler, r, kind);
    scheduler.Wait(scheduler.CurrentTick());
    Require(first_switches == 1 && ring.half_switches == 2, "one switch per filled half");
    Require(first_waits == 0, "half switch waits only for the entered half");
    Require(first_fence == leave_tick, "left half fenced at its last tick");
    Require(ring.wrap_waits == (complete ? 0u : 1u), "only a fence the GPU has not passed is waited on");
}

// FableAi: Many laps with uploads, tick changes and partial GPU progress in a fixed
// pseudo-random order. Every draw is queued with the bytes it must read and all of them
// are checked when their tick is waited for, so any byte overwritten before its reader's
// tick finished fails. Unmarked runs show the fence does not depend on MarkDrawUse.
static void Soak(bool mark) {
    Instance instance;
    Scheduler scheduler;
    RasterizerVulkan r{instance, scheduler};
    Seed(r, 91);
    u32 random = 0x2545f491;
    std::array<std::array<u64, 2>, 3> upload_tick{};
    for (u32 step = 0; step < 240; ++step) {
        random = random * 1664525 + 1013904223;
        if ((random >> 8) % 9 == 0) Seed(r, step);
        Dirty(r, (random >> 16) % 3, step);
        std::array<u32, 3> before{};
        for (unsigned kind = 0; kind < 3; ++kind) before[kind] = Ring(r, kind).active_half;
        Upload(r);
        for (unsigned kind = 0; kind < 3; ++kind) {
            auto& ring = Ring(r, kind);
            if (ring.active_half != before[kind]) {
                Require(ring.half_fence[before[kind]] >= upload_tick[kind][before[kind]],
                        "half fence covers every upload tick of the half");
                Require(InActiveHalf(r, kind), "all cached blocks refreshed at wrap");
            }
            upload_tick[kind][ring.active_half] = scheduler.CurrentTick();
            QueueReader(scheduler, r, kind, mark);
        }
        if ((random >> 20) % 3 == 0) ++scheduler.tick; // A flush that the GPU has not finished.
        if ((random >> 24) % 7 == 0 && scheduler.completed + 1 < scheduler.tick)
            scheduler.Wait(scheduler.completed + 1); // The GPU finishes one more tick.
    }
    scheduler.Wait(scheduler.CurrentTick());
    for (unsigned kind = 0; kind < 3; ++kind)
        Require(Ring(r, kind).half_switches >= 8, "soak laps every ring");
    Require(r.uniform_buffer.current_watch_cursor == 0, "two-half ring records no upload watch");
}

// FableAi: Half limits, alignment and the size assertion of a two-half ring by itself.
static void HalfGeometry() {
    Instance i; Scheduler s;
    const auto two_halves = StreamBuffer::Reuse::TwoHalves;
    {
        // The limit applies to the aligned offset: 40 + 20 fits below 64, 48 + 20 does not.
        StreamBuffer ring{i, s, 0, 128, BufferType::Stream, two_halves};
        ring.Map(40, 1); ring.Commit(40);
        auto [data, offset, switched] = ring.Map(20, 16);
        Require(switched && offset == 64 && ring.active_half == 1, "half limit uses the aligned offset");
        ring.Commit(20);
        auto [more, upper, again] = ring.Map(44, 1);
        Require(!again && upper == 84, "upper half fills to the end of the ring");
        ring.Commit(44);
        auto [low, lower, back] = ring.Map(1, 1);
        Require(back && lower == 0 && ring.active_half == 0, "full upper half returns to offset 0");
        bool refused{};
        try { ring.Map(65, 1); } catch (const std::runtime_error&) { refused = true; }
        Require(refused, "a map larger than half the ring is refused");
    }
    {
        // A boundary that is not a multiple of the alignment starts the half aligned up.
        StreamBuffer ring{i, s, 0, 100, BufferType::Stream, two_halves};
        ring.Map(48, 16); ring.Commit(48);
        auto [data, offset, switched] = ring.Map(32, 16);
        Require(switched && offset == 64, "upper half starts on the caller's alignment");
    }
    {
        // Memory that needs explicit flushes: sizes and the boundary are whole atoms (16).
        StreamBuffer ring{i, s, 0, 120, BufferType::Stream, two_halves};
        ring.is_coherent = false;
        vk::Device::misaligned_flushes = 0;
        u32 switches{};
        for (unsigned n = 0; n < 12; ++n) {
            auto [data, offset, switched] = ring.Map(20, 1);
            Require(offset % 16 == 0 && offset + ring.mapped_size <= 120, "atom-aligned range in ring");
            if (switched) Require(offset == (++switches % 2 ? 48u : 0u), "half boundary is a whole atom");
            ring.Commit(20);
        }
        Require(switches >= 4 && vk::Device::misaligned_flushes == 0, "flush ranges stay atom aligned");
    }
}

// FableAi: The whole-ring wrap still waits for the last marked draw. No production ring
// marks draws on a whole ring any more, but the path is kept and stays checked here.
static void WholeRingMarked(bool pass_flush) {
    Instance i; Scheduler s; StreamBuffer ring{i, s, 0, 32};
    auto [first, first_offset, first_wrap] = ring.Map(16, 16);
    std::memset(first, 1, 16); ring.Commit(16);
    auto [fill, fill_offset, fill_wrap] = ring.Map(16, 1);
    std::memset(fill, 0xa5, 16); ring.Commit(16);
    s.Wait(1);
    if (pass_flush) s.tick = 4;
    std::vector<Range> cached{{&ring, 0, {ring.mapped, ring.mapped + 16}}};
    s.Record([cached] { CheckRanges(cached); });
    ring.MarkDrawUse();
    auto [next, offset, wrap] = ring.Map(16, 16);
    Require(wrap && offset == 0, "whole ring wrapped");
    std::memset(next, 2, 16); ring.Commit(16);
    s.Wait(s.CurrentTick());
    Require(ring.last_draw_use_tick == 0, "consumed fence retired at wrap");
}

static void NonWrap() {
    Instance i; Scheduler s; StreamBuffer ring{i, s, 0, 128};
    auto [data, position, invalidated] = ring.Map(16, 16);
    std::memset(data, 9, 16); ring.Commit(16); ring.MarkDrawUse();
    const auto cursor = ring.current_watch_cursor;
    for (unsigned n = 0; n < 100; ++n) { s.tick = n + 2; ring.MarkDrawUse(); }
    Require(ring.current_watch_cursor == cursor && s.waits.empty(), "last use has no per-draw watch/wait");
    auto [next, offset, wrap] = ring.Map(16, 16);
    Require(!wrap && s.waits.empty() && offset == 16, "nonwrap map adds no lifetime wait");
    ring.Commit(16);
    // CodexAstraLocal: Unmarked geometry/staging retain their original waits.
    StreamBuffer ordinary{i, s, 0, 32};
    ordinary.Map(32, 1); ordinary.Commit(32); const auto original_tick = s.tick;
    s.tick += 10; const auto before = s.waits.size(); ordinary.Map(1, 1);
    Require(s.waits.size() == before + 1 && s.waits.back() == original_tick,
            "unmarked ring retains original watch");
}
} // namespace Vulkan

int main() {
    try {
        unsigned cases{};
        for (unsigned kind = 0; kind < 3; ++kind)
            for (bool pass_flush : {false, true})
                for (bool complete : {false, true}) { Vulkan::Lifetime(kind, pass_flush, complete); ++cases; }
        for (bool mark : {true, false}) { Vulkan::Soak(mark); ++cases; }
        for (bool pass_flush : {false, true}) { Vulkan::WholeRingMarked(pass_flush); ++cases; }
        Vulkan::HalfGeometry(); ++cases;
        Vulkan::NonWrap(); ++cases;
        std::cout << "PASS cached lifetime cases=" << cases << " checks=" << checks << '\n';
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << '\n'; return 23;
    }
}
