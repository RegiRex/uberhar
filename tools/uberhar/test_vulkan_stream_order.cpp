// CodexAstraLocal: Execute extracted stream/scheduler/pass and CPU draw seams
// with recording endpoints. No Vulkan driver, device, shader or pixel executes.
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <span>
#include <limits>
#include <mutex>
#include <optional>
#include <queue>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>
#include "video_core/renderer_vulkan/uberhar_pass_union.h"
// CodexAstraUlt-2: New owner counters execute without altering recorded commands.
#include "video_core/renderer_vulkan/uberhar_pass_counters.h"
#include "video_core/uberhar_owned_vertex_upload.h"
#include "common/uberhar_sampled_duration.h" // CodexAstraLocal: Real sparse timer, no changed ordering.

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using s32 = std::int32_t;
using s64 = std::int64_t; // CodexAstraLocal: Production contained-area bounds use widened signed sums.
// CodexAstraLocal: Match both existing fixture failures and the production
// scheduler's typed conversion signature without executing a Vulkan driver.
namespace VideoCore {
struct ShaderRecoveryError : std::runtime_error {
    ShaderRecoveryError() : std::runtime_error("modeled typed failure") {}
    explicit ShaderRecoveryError(const char* message) : std::runtime_error(message) {}
};
}
// CodexAstraLocal: Extract the real texture-type values for the new storage-read
// pass guard; the recording fixture keeps all texture inputs at ordinary 2D.
namespace Pica {
struct PipelineRegs { enum class UseGS { No, Yes }; enum class TriangleTopology { List, Strip }; };
struct TexturingRegs { struct TextureConfig {
#include "texture-types.inc"
}; };
}
static unsigned checks{};

void Require(bool condition, const char* reason) {
    ++checks;
    if (!condition) {
        throw std::runtime_error(reason);
    }
}

#define ASSERT(c) Require(bool(c), #c)
#define ASSERT_MSG(c, ...) Require(bool(c), #c)
#define MICROPROFILE_SCOPE(...) ((void)0)
constexpr u64 VK_NULL_HANDLE = 0;
constexpr u32 VK_QUEUE_FAMILY_IGNORED = ~0U;
constexpr u32 VK_REMAINING_ARRAY_LAYERS = ~0U;

namespace Common {
template <class T, class U>
auto AlignUp(T value, U alignment) {
    return (value + alignment - 1) / alignment * alignment;
}
template <class T>
struct Rectangle {
    T left{}, top{}, right{}, bottom{};
    T GetWidth() const { return right - left; }
    T GetHeight() const { return top - bottom; }
};
} // namespace Common

// CodexAstraLocal: Command-buffer state is independent for each allocation;
// unique payload expectations detect overwrites as well as missing draw setup.
struct Observation {
    bool begun{}, ended{}, pass{}, pipeline{}, vertices{};
};
struct DrawObservation {
    unsigned cb{};
    u32 vertices{};
    bool pass{}, pipeline{}, bytes{};
};
struct Driver {
    unsigned next{};
    std::map<unsigned, Observation> states;
    std::vector<std::string> events;
    std::vector<DrawObservation> draws;
    std::vector<std::pair<u8, u32>> expected;
    std::vector<u64> draw_ticks, query_begin_ticks, query_end_ticks;
    unsigned selections{}, completions{};
    std::vector<u8>* data{};
    u64 vertex_offset{};

    void Event(unsigned cb, const std::string& label) {
        events.push_back(std::to_string(cb) + ":" + label);
    }
};

// CodexAstraLocal: These types only satisfy the extracted command signatures.
// Their checks are not a substitute for Vulkan validation or memory visibility.
namespace vk {
// CodexAstraLocal: The extracted wait/submit bodies name this error even on
// their healthy path. No modeled command raises a Vulkan error in this gate.
struct SystemError : std::runtime_error {
    using std::runtime_error::runtime_error;
    std::error_code code() const { return std::make_error_code(std::errc::io_error); }
};
using Semaphore = void*;
using Buffer = u64;
using DeviceMemory = u64;
using Framebuffer = u64;
using RenderPass = u64;
using Image = u64;
using PipelineStageFlags = u32;
using AccessFlags = u32;
using ImageAspectFlags = u32;
enum class PipelineStageFlagBits : u32 {
    eFragmentShader = 1, eColorAttachmentOutput = 2,
    eEarlyFragmentTests = 4, eLateFragmentTests = 8, eTransfer = 16
};
enum AccessFlagBits : u32 {
    eShaderWrite = 1, eColorAttachmentWrite = 2, eDepthStencilAttachmentWrite = 4,
    eShaderRead = 8, eTransferRead = 16
};
enum class ImageAspectFlagBits : u32 { eColor = 1, eDepth = 2 };
enum class ImageLayout : u32 { eGeneral };
enum class DependencyFlagBits : u32 { eByRegion };
enum class SubpassContents : u32 { eInline };
enum class PipelineBindPoint : u32 { eGraphics };
enum class IndexType : u32 { eUint16 };
enum class CommandBufferUsageFlagBits : u32 { eOneTimeSubmit = 1 };

template <class T> requires std::is_enum_v<T>
u32 operator|(T a, T b) { return u32(a) | u32(b); }
template <class T> requires std::is_enum_v<T>
u32 operator&(u32 a, T b) { return a & u32(b); }
template <class T> requires std::is_enum_v<T>
u32& operator|=(u32& a, T b) { a |= u32(b); return a; }

struct Offset2D {
    s32 x{}, y{};
    bool operator==(const Offset2D&) const = default;
};
struct Extent2D {
    u32 width{}, height{};
    bool operator==(const Extent2D&) const = default;
};
struct Rect2D {
    Offset2D offset;
    Extent2D extent;
    bool operator==(const Rect2D&) const = default;
};
struct ClearValue { std::array<u32, 4> raw{}; };
struct RenderPassBeginInfo {
    RenderPass renderPass;
    Framebuffer framebuffer;
    Rect2D renderArea;
    u32 clearValueCount;
    const ClearValue* pClearValues;
};
struct ImageSubresourceRange {
    ImageAspectFlags aspectMask;
    u32 baseMipLevel, levelCount, baseArrayLayer, layerCount;
};
struct ImageMemoryBarrier {
    AccessFlags srcAccessMask, dstAccessMask;
    ImageLayout oldLayout, newLayout;
    u32 srcQueueFamilyIndex, dstQueueFamilyIndex;
    Image image;
    ImageSubresourceRange subresourceRange;
};
struct MappedMemoryRange { DeviceMemory memory; u64 offset, size; };
struct CommandBufferBeginInfo { CommandBufferUsageFlagBits flags; };
struct Device {
    void unmapMemory(u64) const {}
    void destroyBuffer(u64) const {}
    void freeMemory(u64) const {}
    void invalidateMappedMemoryRanges(MappedMemoryRange) {}
    void flushMappedMemoryRanges(MappedMemoryRange) {}
};

struct CommandBuffer {
    Driver* d{};
    unsigned id{};
    void begin(CommandBufferBeginInfo) {
        auto& state = d->states[id];
        state = {};
        state.begun = true;
        d->Event(id, "begin-cmdbuf");
    }
    void end() {
        auto& state = d->states[id];
        Require(state.begun && !state.ended, "end live command buffer");
        Require(!state.pass, "submit must close render pass");
        state.ended = true;
        d->Event(id, "end-cmdbuf");
    }
    void beginRenderPass(RenderPassBeginInfo, SubpassContents) {
        auto& state = d->states[id];
        Require(state.begun && !state.ended && !state.pass, "begin fresh render pass");
        state.pass = true;
        d->Event(id, "begin-renderpass");
    }
    void endRenderPass() {
        auto& state = d->states[id];
        Require(state.pass && !state.ended, "end active render pass");
        state.pass = false;
        d->Event(id, "end-renderpass");
    }
    template <class... T>
    void pipelineBarrier(T&&...) { d->Event(id, "barrier"); }
    void bindPipeline(PipelineBindPoint, u64) {
        d->states[id].pipeline = true;
        d->Event(id, "bind-pipeline");
    }
    template <class... T>
    void bindDescriptorSets(T&&...) { d->Event(id, "bind-descriptors"); }
    void bindVertexBuffers(u32, Buffer, u64 offset) {
        d->states[id].vertices = true;
        d->vertex_offset = offset;
        d->Event(id, "bind-vertices");
    }
    // CodexAstraLocal: Indexed byte reconstruction has its own actual uploader
    // fixture. This ordering population keeps that control OFF explicitly.
    void bindIndexBuffer(Buffer, u64, IndexType) { Require(false, "unexpected indexed branch"); }
    void drawIndexed(u32, u32, u32, s32, u32) { Require(false, "unexpected indexed draw"); }
    void draw(u32 n, u32, u32, u32) {
        auto& state = d->states[id];
        const auto expected = d->expected.at(d->draws.size());
        bool bytes = state.vertices && d->vertex_offset + n * 88 <= d->data->size();
        if (bytes) {
            for (u64 i = d->vertex_offset; i < d->vertex_offset + n * 88; ++i) {
                bytes &= (*d->data)[i] == expected.first;
            }
        }
        Require(n == expected.second, "original vertex count");
        d->draws.push_back({id, n, state.pass, state.pipeline, bytes});
        d->Event(id, std::string("draw:") +
                     (state.pass && state.pipeline && bytes ? "valid" : "INVALID"));
    }
};
} // namespace vk

namespace Vulkan {
enum class StateFlags { AllDirty = 0, Pipeline = 1, DescriptorSets = 2, FragmentConstants = 4 };
StateFlags operator|(StateFlags a, StateFlags b) { return StateFlags(int(a) | int(b)); }
StateFlags operator&(StateFlags a, StateFlags b) { return StateFlags(int(a) & int(b)); }
StateFlags& operator|=(StateFlags& a, StateFlags b) { return a = a | b; }
bool False(StateFlags flags) { return int(flags) == 0; }
struct Instance {
    bool should_flush{};
    u64 NonCoherentAtomSize() const { return 64; }
    bool ShouldFlush() const { return should_flush; }
    void RecordRawStreamFree(u64) const {}
};

// CodexAstraLocal: Retain production stream-order checks without retired packet adapters.
// CodexAstraLocal: Submission and completion are explicit deterministic events.
// Real scheduler method bodies run, while queue draining and OS waiting do not.
struct Master {
    u64 current = 1, gpu{}, submitted{};
    u64 CurrentTick() const { return current; }
    u64 KnownGpuTick() const { return gpu; }
    bool IsFree(u64 tick) const { return gpu >= tick; }
    u64 NextTick() { return current++; }
    void Refresh() {}
    void Wait(u64 tick) {
        Require(submitted >= tick, "cannot wait an unsubmitted tick");
        gpu = std::max(gpu, tick);
    }
    void SubmitWork(vk::CommandBuffer cb, vk::Semaphore, vk::Semaphore, u64 tick) {
        cb.end();
        submitted = std::max(submitted, tick);
    }
};
struct Failure {
    Master* master{};
    std::function<void()> drain;
    bool Failed() const { return false; }
    void Check() const {}
    bool WaitSubmitted(u64 tick) {
        drain();
        Require(master->submitted >= tick, "queued submit precedes completion");
        return true;
    }
    void Submitted(u64 tick) {
        Require(master->submitted >= tick, "submission acknowledged");
    }
};
struct Chunk {
    std::deque<std::function<void(vk::CommandBuffer)>> commands;
    bool submit{};
    bool Empty() const { return commands.empty(); }
    void Discard() { commands.clear(); }
    void MarkSubmit() { submit = true; }
    // CodexAstraLocal: Queue timestamp does not enqueue GPU commands.
    void MarkQueued(bool) {}
};
class Scheduler {
public:
    // CodexAstraLocal: Preserve complete extracted submission/wait bodies while
    // modeling only their diagnostic counters, never suppressing an actual wait.
    bool diagnostics_enabled{};
    Common::Uberhar::SampledDuration submission_wait, gpu_wait;
    u64 diagnostic_dispatches{}, diagnostic_submits{}, diagnostic_queue_peak{};
    Driver& driver;
    std::unique_ptr<Master> master_semaphore = std::make_unique<Master>();
    Failure shader_failure;
    bool use_worker_thread = true;
    std::unique_ptr<Chunk> chunk = std::make_unique<Chunk>();
    std::queue<std::unique_ptr<Chunk>> work_queue;
    std::mutex queue_mutex, submit_mutex;
    std::condition_variable event_cv;
    std::function<void()> on_submit = [] {};
    std::function<void()> on_dispatch = [] {};
    StateFlags state = StateFlags::AllDirty;
    struct CommandPool {
        Driver& d;
        vk::CommandBuffer Commit() { return {&d, ++d.next}; }
    } command_pool;
    vk::CommandBuffer current_cmdbuf;

    explicit Scheduler(Driver& d) : driver(d), command_pool{d} {
        shader_failure.master = master_semaphore.get();
        shader_failure.drain = [this] { Drain(); };
        AllocateWorkerCommandBuffers();
    }
    template <class F>
    void Record(F&& f) {
        auto owned=std::make_shared<std::decay_t<F>>(std::forward<F>(f));
        chunk->commands.emplace_back([owned](vk::CommandBuffer cb){(*owned)(cb);});
    }
    void AcquireNewChunk() { chunk = std::make_unique<Chunk>(); }
    void Drain() {
        while (!work_queue.empty()) {
            auto queued = std::move(work_queue.front());
            work_queue.pop();
            for (auto& command : queued->commands) command(current_cmdbuf);
            if (queued->submit) AllocateWorkerCommandBuffers();
        }
    }
    bool HasWorkerThread() const { return use_worker_thread; }
    void Flush(vk::Semaphore signal = nullptr, vk::Semaphore wait = nullptr);
    void Wait(u64);
    void DispatchWork();
    void SubmitExecution(vk::Semaphore, vk::Semaphore);
    void AllocateWorkerCommandBuffers();
    u64 CurrentTick() const { return master_semaphore->CurrentTick(); }
    // FableAi: The extracted Map asks this on its two-half path, which this fixture's
    // whole-ring geometry buffer never takes.
    bool IsFree(u64 tick) const { return master_semaphore->IsFree(tick); }
    void MarkStateNonDirty(StateFlags flag) noexcept { state |= flag; }
    bool IsStateDirty(StateFlags flag) const noexcept { return False(state & flag); }
};

#include "renderpass.inc"
struct Framebuffer {
    bool shadow_rendering{};
    u64 handle{1};
    u64 Handle() const { return handle; }
    u64 RenderPass() const { return 2; }
    vk::Extent2D Extent() const { return {32,32}; }
    std::array<u64, 2> Images() const { return {1, 2}; }
    std::array<u32, 2> Aspects() const { return {1, 2}; }
};
constexpr u32 MinDrawsToFlush = 20;
class RenderManager {
public:
    // CodexAstraLocal: Diagnostic fields must not change fixture construction.
    RenderManager(const Instance& instance_, Scheduler& scheduler_)
        : instance{instance_}, scheduler{scheduler_} {}
    // CodexAstraLocal: Optional timing adds no synthetic barrier/pass/flush in
    // this ordering fixture; real Vulkan query validity has separate checks.
    bool diagnostics_enabled{};
    // CodexAstraUlt-2: This is the timestamp-OFF/counter-ON production combination.
    bool counter_enabled{true};
    PassCounters pass_counters;
    PassCounters::Kind counter_managed_kind{PassCounters::Kind::Framebuffer};
#include "pass-counter-hooks.inc"
    u64 diagnostic_reuses{}, diagnostic_flushes{};
    // CodexAstraLocal: This order fixture disables sampling; keep its new
    // observer/reason endpoints inert instead of omitting production calls.
    u64 diagnostic_feedback_requests{};
    std::array<u64, static_cast<std::size_t>(PassEndReason::Count)> diagnostic_end_reasons{};
    struct Sample { PassEndReason end_reason{}; };
    std::array<Sample, 16> diagnostic_samples{};
    int diagnostic_active{-1};
    template <typename T> void RecordDiagnosticDraw(const T&, u32, u32) {}
    void BeginDiagnosticPass(const RenderPass&, bool) {}
    void EndDiagnosticPass() {}
    bool ShouldFlushPass() const { return instance.ShouldFlush(); }
    const Instance& instance;
    Scheduler& scheduler;
    std::array<vk::Image, 2> images{};
    std::array<vk::ImageAspectFlags, 2> aspects{};
    bool shadow_rendering{};
    // CodexAstraLocal: Keep containment OFF in the pre-existing stream-order
    // oracle. Its actual guards remain compiled; test_work_reduction covers ON.
    bool containment_eligible{}, reuse_contained_pass{};
    u64 contained_pass_reuses{}, containment_refusals{}, containment_submission_boundaries{};
    RenderPass pass{}, last_requested_pass{};
    vk::Extent2D pass_extent{};
    u64 union_candidates{}, union_incompatible{}, union_submission_refusals{},
        union_requested_pixels{}, union_started_pixels{};
    std::array<u64, static_cast<std::size_t>(PassUnionPolicy::Decision::Count)> union_decisions{};
    u32 num_draws{};
    void BeginRendering(const Framebuffer*, Common::Rectangle<u32>, bool reads_storage = false);
    void BeginRendering(const RenderPass&, bool framebuffer_pass = false,
                        bool allow_containment = false, vk::Extent2D framebuffer_extent = {});
    void EndRendering(PassEndReason reason = PassEndReason::Explicit);
};
enum class BufferType : u32 { Upload, Download, Stream };
constexpr u64 WATCHES_RESERVE_CHUNK = 0x1000;
class StreamBuffer {
public:
    class Allocation;
#include "stream-deferred-types.inc"

    struct Watch { u64 tick{}, upper_bound{}; };
    const Instance& instance;
    Scheduler& scheduler;
    vk::Device device{};
    u64 memory{}, buffer = 1;
    std::vector<u8> data;
    u8* mapped;
    u64 stream_buffer_size;
    BufferType type = BufferType::Stream;
    u32 offset{}, mapped_size{};
    bool is_coherent = true;
    std::vector<Watch> current_watches = std::vector<Watch>(64);
    std::vector<Watch> previous_watches = std::vector<Watch>(64);
    std::size_t current_watch_cursor{}, wait_cursor{};
    std::optional<std::size_t> invalidation_mark;
    u64 wait_bound{};
    u64 mapping_generation{};
    // CodexAstraLocal: Actual Map now has an opt-in cached-range fence;
    // this geometry-only fixture leaves it unmarked, preserving its old scope.
    u64 last_draw_use_tick{};
    // FableAi: Mirrors the production wrap-wait counters that the extracted Map updates.
    u64 wrap_waits{};
    u64 wrap_wait_ns{};
    // FableAi: Mirrors the production two-half state. It stays off: this is the geometry
    // ring, which reuses the whole ring as before.
    bool two_halves{};
    u32 active_half{};
    std::array<u64, 2> half_fence{};
    u64 half_switches{};
    std::shared_ptr<Allocation> allocation;

    StreamBuffer(const Instance&, Scheduler&, u32);
    std::tuple<u8*, u32, bool> Map(u32, u64);
    void Commit(u32);
    bool CanDeferUpload() const noexcept;
    std::optional<DeferredMapping> MapDeferredUpload(u32,u64);
    std::optional<DeferredMapping> SnapshotDeferredMapping(u32) const noexcept;
    std::optional<DeferredUpload> CommitDeferredUpload(const DeferredMapping&);
    void ReserveWatches(std::vector<Watch>&, std::size_t);
    void WaitPendingOperations(u64);
    u64 Handle() const { return buffer; }
};
#include "production.inc"
// CodexAstraLocal: Controlled backing bytes replace only device allocation;
// source-derived leases and final watches are shared by all modeled commands.
StreamBuffer::StreamBuffer(const Instance& i,Scheduler& s,u32 bytes)
    :instance(i),scheduler(s),data(bytes),mapped(data.data()),stream_buffer_size(bytes) {
    s.driver.data=&data;
    allocation=std::make_shared<Allocation>(i,device,buffer,memory,mapped,bytes);
}


// CodexAstraLocal: Selection/token bookkeeping is a counter model; only the
// selected pipeline/descriptor recording statements are production extracts.
struct SelectedPipeline { u64 Handle() const { return 3; } };
struct PipelineCache {
    struct CpuFragmentToken {
        u64 tick{};
        explicit operator bool() const { return tick != 0; }
    };
    bool optional{};
    Scheduler& scheduler;
    SelectedPipeline owner;
    SelectedPipeline* bound_pipeline{};
    std::unique_ptr<u64> pipeline_layout = std::make_unique<u64>(1);
    bool BindPipeline(u32&, bool, void*, bool, void*, u32*, CpuFragmentToken* token) {
        ++scheduler.driver.selections;
        if (token) {
            *token = optional ? CpuFragmentToken{scheduler.CurrentTick()} : CpuFragmentToken{};
        }
        const bool is_dirty = scheduler.IsStateDirty(StateFlags::Pipeline);
        auto* selected = &owner;
        std::array<u64, 3> descriptor_sets{};
        std::array<u32, 3> offsets{};
        scheduler.Record([this, is_dirty, selected, descriptor_sets, offsets](vk::CommandBuffer cmdbuf) {
#include "bind-commands.inc"
        });
        scheduler.MarkStateNonDirty(StateFlags::Pipeline | StateFlags::DescriptorSets |
                                    StateFlags::FragmentConstants);
        return true;
    }
    void CompleteReadyCpuDraw(CpuFragmentToken token) {
        Require(token.tick == scheduler.CurrentTick(), "selected owner tick matches final CPU draw");
        ++scheduler.driver.completions;
    }
};

// CodexAstraLocal: Synthetic records witness byte preservation only, not the
// actual HardwareVertex arithmetic/ABI already covered by other gates.
struct HardwareVertex { std::array<u8, 88> bytes; };
static_assert(sizeof(HardwareVertex) == 88);
struct Packet {
    std::vector<u8> bytes; u32 count{};
    u32 VertexCount() const { return count; }
    void Wait() const {}
    std::span<const u8> HardwareBytes() const { return bytes; }
};
using TriangleTopology = Pica::PipelineRegs::TriangleTopology;
struct Raster {
    Scheduler& scheduler;
    RenderManager& renderpass_cache;
    StreamBuffer& stream_buffer;
    PipelineCache pipeline_cache;
    std::vector<HardwareVertex> vertex_batch;
    // CodexAstraLocal: These independent optimization controls remain OFF in
    // the inherited36-case ordering oracle; their complete production branches
    // still compile. Dedicated indexed/owned fixtures exercise ON byte lifetime.
    bool indexed_cpu_output_enabled{}, worker_cpu_upload_enabled{};
    VideoCore::OwnedVertexUpload<HardwareVertex> owned_vertex_upload;
    u64 worker_upload_attempts{}, worker_upload_owner_samples{}, worker_upload_owner_ns{};
    struct CpuOutputUpload { u32 bytes{}, index_offset{}; bool indexed{}; };
    CpuOutputUpload UploadCpuOutput(std::span<u8>, bool) {
        Require(false, "unexpected indexed preparation"); return {};
    }
    bool vertex_capture{}, ready_vertex_attempt{};
    std::optional<int> compute_packet;
    Framebuffer framebuffer;
    Common::Rectangle<u32> draw_rect{0, 32, 32, 0};
    u32 pipeline_info{}, software_layout{};
    // CodexAstraLocal: Diagnostic guest-target endpoints are inert in this
    // unsampled fixture; preserve the production post-enqueue call unchanged.
    struct DiagnosticTarget {
        u32 GetColorBufferPhysicalAddress() const { return 0x1000; }
        u32 GetDepthBufferPhysicalAddress() const { return 0x2000; }
    };
    struct {
        struct { DiagnosticTarget framebuffer; } framebuffer;
        struct { Pica::PipelineRegs::UseGS use_gs{Pica::PipelineRegs::UseGS::No};
            TriangleTopology triangle_topology{TriangleTopology::List}; } pipeline;
        // CodexAstraLocal: Explicit ordinary-texture/no-shadow inputs let the
        // unchanged production setup compute its real pass hazard argument.
        struct { struct { struct {
            auto Value() const { return Pica::TexturingRegs::TextureConfig::Texture2D; }
        } type; } texture0; } texturing;
        struct { struct { bool enable_shadow{}; } config0; } lighting;
    } regs;
    struct { void* ready{}; } cpu_bridge;
    // CodexAstraLocal: Witness the real CPU-tail hook at its final tick. The
    // separate cached-buffer gate executes the three actual ring stamps/reads.
    u64 cached_use_tick{};
    void MarkCachedShaderBuffersUsed() { cached_use_tick = scheduler.CurrentTick(); }

    // CodexAstraLocal: The original sample call sites execute below, while
    // this owner only records their ticks and does not allocate a GPU query.
    struct ComputeQueries {
        Scheduler& scheduler;
        void BeginSample(int slot) {
            if (slot >= 0) scheduler.driver.query_begin_ticks.push_back(scheduler.CurrentTick());
        }
        void EndSample(int slot) {
            if (slot >= 0) scheduler.driver.query_end_ticks.push_back(scheduler.CurrentTick());
        }
    };
    void Payload(u32 count) {
        auto& driver = scheduler.driver;
        const u8 pattern = static_cast<u8>(0x31 + driver.expected.size());
        driver.expected.emplace_back(pattern, count);
        vertex_batch.resize(count);
        std::memset(vertex_batch.data(), pattern, count * 88);
    }
    void Draw(u32 count, bool sampled, int mutant, bool use_deferred=false) {
        Payload(count);
        // CodexAstraLocal: Ordinary fixtures retain original vector upload;
        // deferred fixtures own immutable bytes before any ring/setup operation.
        std::shared_ptr<Packet> deferred;
        if(use_deferred) {
            deferred=std::make_shared<Packet>();deferred->count=count;
            const auto* first=reinterpret_cast<const u8*>(vertex_batch.data());
            deferred->bytes.assign(first,first+count*88);vertex_batch.clear();
        }
        const bool accelerate = false;
        bool indexed_cpu_draw = false;
        const auto* framebuffer = &this->framebuffer;
        const int timing_slot = sampled ? 0 : -1;
        ComputeQueries queries{scheduler};
        auto* compute_rect = &queries;
        if (mutant == 1) {
#include "late-prepare.inc"
#include "setup.inc"
#include "late-tail.inc"
        } else if (mutant == 2) {
#include "early-prepare.inc"
#include "setup.inc"
#include "early-tail.inc"
        } else {
#include "candidate-prepare.inc"
#include "setup.inc"
#include "candidate-tail.inc"
        }
        // CodexAstraLocal: Query pairing is modeled tick accounting, not query
        // execution. The storage watch must nevertheless name the final draw tick.
#include "end-sample.inc"
        scheduler.driver.draw_ticks.push_back(scheduler.CurrentTick());
        Require(stream_buffer.current_watch_cursor != 0, "draw allocation recorded");
        Require(stream_buffer.current_watches[stream_buffer.current_watch_cursor - 1].tick ==
                    scheduler.CurrentTick(), "geometry watch stamped at final draw tick");
        Require(cached_use_tick == scheduler.CurrentTick(), "cached buffers stamped at final draw tick");
        vertex_batch.clear();
    }
};
} // namespace Vulkan

// CodexAstraLocal: Preserve every draw in six wrap/pass situations with both
// sampled and optional-owner states; two source-derived defects must fail.
int main(int argc, char** argv) {
    try {
        using namespace Vulkan;
        const int mutant = argc > 1 ? std::stoi(argv[1]) : 0;
        // CodexAstraLocal: Execute each intended defect on both independent routes.
        const int route = argc > 2 ? std::stoi(argv[2]) : 0;
        unsigned cases{}, legacy_checks{};
        // CodexAstraLocal: Keep all prior ordinary sample/owner combinations;
        // permanent-state deferred admission has no GPU sample query.
        for (bool worker : {false,true}) for (bool deferred : {false,true}) for (bool sampled : {false,true}) {
            if (worker && (deferred || mutant)) continue;
            if((route==1 && deferred) || (route==2 && !deferred) || (deferred && sampled)) continue;
            for (bool optional : {false, true}) {
                for (const std::string name : {"no_wrap", "old_pending", "old_complete",
                                               "current_wrap", "mali_pass_change", "wrap_and_mali"}) {
                    Driver driver;
                    Instance instance;
                    Scheduler scheduler(driver);
                    RenderManager manager{instance, scheduler};
                    scheduler.on_submit = [&] { manager.EndRendering(); };
                    StreamBuffer buffer{instance, scheduler, worker ? 524288U : 8192U};
                    Raster raster{scheduler, manager, buffer, PipelineCache{optional, scheduler}};
                    raster.worker_cpu_upload_enabled = worker;
                    const bool wraps = name == "old_pending" || name == "old_complete" ||
                                       name == "current_wrap" || name == "wrap_and_mali";
                    raster.Draw(worker ? (wraps ? 5949U : 768U) : (wraps ? 90U : 3U), false, mutant, deferred);
                    raster.Draw(3, false, mutant, deferred);
                    if (name == "old_pending" || name == "old_complete") {
                        scheduler.Flush();
                        if (name == "old_complete") {
                            scheduler.Drain();
                            scheduler.master_semaphore->Wait(1);
                        }
                    }
                    if (name == "mali_pass_change" || name == "wrap_and_mali") {
                        instance.should_flush = true;
                        manager.num_draws = MinDrawsToFlush + 1;
                        raster.framebuffer.handle = 3;
                    }
                    raster.Draw(worker ? 768U : 3U, sampled, mutant, deferred);
                    Require(manager.pass.render_pass != 0 &&
                                !scheduler.IsStateDirty(StateFlags::Pipeline), "final owner state ready");
                    scheduler.DispatchWork();
                    scheduler.Drain();
                    Require(driver.draws.size() == 3 && driver.expected.size() == 3,
                            "three complete original draws retained");
                    for (const auto& draw : driver.draws) {
                        Require(draw.pass && draw.pipeline && draw.bytes,
                                "valid draw with unique original bytes");
                    }
                    Require(driver.selections == 3, "one pipeline selection per original draw");
                    Require(driver.completions == (optional ? 3U : 0U),
                            "only actual optional draws complete once");
                    Require(driver.query_begin_ticks.size() == (sampled ? 1U : 0U) &&
                                driver.query_end_ticks.size() == driver.query_begin_ticks.size(),
                            "sample begins and ends once");
                    if (sampled) {
                        Require(driver.query_begin_ticks[0] == driver.query_end_ticks[0] &&
                                    driver.query_end_ticks[0] == driver.draw_ticks.back(),
                                "sample stays on final draw tick");
                    }
                    if (worker) {
                        const auto stats = raster.owned_vertex_upload.GetStatistics();
                        Require(stats.acquired == 2 && stats.published == 2 && !stats.copy_failures,
                                "two owned uploads published once before their draws");
                    }
                    std::cout << "CASE " << name << " worker=" << worker << " deferred=" << deferred << " sampled=" << sampled << " optional=" << optional
                              << " tick=" << scheduler.CurrentTick()
                              << " bytes=exact draws=3 selects=3 watch_tick=" << driver.draw_ticks.back()
                              << " last_cb=" << driver.draws.back().cb
                              << " vertex_count=" << driver.draws.back().vertices << '\n';
                    // CodexAstraLocal: Retain the finite queue trace as evidence
                    // of command ordering; it is not runtime diagnostic output.
                    for (const auto& event : driver.events) std::cout << " EVENT " << event << '\n';
                    ++cases;
                    if (!worker) legacy_checks = checks;
                }
            }
        }
        // CodexAstraLocal: Keep the complete inherited ordering population while
        // adding actual owned-upload branches with final tick/ring-wrap witnesses.
        if (!mutant && !route) Require(legacy_checks == 1252, "original36 checks preserved");
        std::cout << "PASS cases=" << cases << " checks=" << checks
                  << " legacy_checks=" << legacy_checks << '\n';
    } catch (const std::exception& error) {
        std::cerr << "FAIL " << error.what() << '\n';
        return 1;
    }
}
