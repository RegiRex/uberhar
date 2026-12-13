// CodexAstraLocal: Bounded CPU PSO reuse replaces an append-only bank. Reclaim only after
// caller-proved command drain, compiler release and completed GPU use; shader
// selection and complete generic fallback remain the renderer's responsibility.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span> // CodexAstraLocal: Scan only the frozen active owner capacity.
#include <type_traits>
#include <utility>
#include "video_core/renderer_vulkan/uberhar_compile_budget.h" // CodexAstraLocal: Renewable bounded work.

namespace Vulkan::AdaptiveCpu {
using u64 = std::uint64_t;
enum class State { Empty, Reserved, Building, Ready, Failed, Retired, DestroyQueued };

// CodexAstraLocal: Existing users retain one eight-owner/64-initial-credit bank.
// An explicit partition policy reserves separate capacity and startup work
// for independent optional tiers without weakening command/compiler/GPU release.
template<class Key> struct SinglePartition {
    static constexpr std::size_t Slots = 8, CpuAttempts = 64;
    static constexpr std::size_t Count = 1;
    static std::size_t Index(const Key&) { return 0; }
    static constexpr std::size_t Owners(std::size_t) { return Slots; }
    static constexpr std::size_t Attempts(std::size_t) { return CpuAttempts; }
};

template<class Key, class Owner, class Partitions = SinglePartition<Key>> class Cache {
public:
    // FableAi: Observations is the size of the probation table per tier. It was 64, and
    // two configurations whose hashes shared a bucket erased each other's history each
    // time either was drawn, so neither could reach the four-swaps rule. In Fire
    // Emblem's first mission on the Thor that happened 14,173 times while 57% of
    // observations stayed in probation. With 1024 buckets a game drawing a few hundred
    // configurations rarely collides.
    static constexpr std::size_t Slots = Partitions::Slots, Observations = 1024,
                                 CpuAttempts = Partitions::CpuAttempts;
    // FableAi: Builds this bank may start before its shared allowance has to refill.
    // It replaces CombinedLimit, a 256-pipeline ceiling this bank shared with the
    // GPU-vertex bank: each bank counted the other's pipelines against it, so a full
    // CPU bank left the GPU-vertex bank almost no room. Each bank now has only its own
    // ceiling (here Capacity()) and its own allowance.
    static constexpr std::size_t InitialWorkCredit = 512;
    // FableAi: Requests was 16: a configuration had to be drawn 16 times within 8 swaps
    // to earn a specialized pipeline. One drawn once per frame can reach 8 at most, so
    // it never qualified however long the game ran. Those are typically the large
    // draws (backgrounds, terrain, full-screen layers), the ones that cost the GPU most
    // on the generic shader. Measured on the Thor in Fire Emblem at 4x with a 72-slot
    // bank: 94% of observations stayed in probation, 10 slots stayed empty, generic
    // draws did not fall and the GPU stayed 97-99% busy. With 4, a configuration
    // qualifies once it has been seen in 4 of the last 8 swaps, whatever its draw count.
    // FableAi: Interval was 4: after one admission the next had to wait four swaps, on
    // top of the rule that only one build may be in flight. A build measured about 7 ms
    // on the Thor, so the one-in-flight rule alone already bounds the work; the extra
    // wait only kept draws on the generic shader for longer.
    static constexpr u64 Window = 8, Distinct = 4, Requests = 4, Interval = 1;
    static_assert(std::is_nothrow_copy_constructible_v<Key>);
    static_assert(std::is_nothrow_copy_assignable_v<Key>);

    struct Token {
        std::size_t slot = Slots;
        u64 generation{};
        explicit operator bool() const { return slot < Slots && generation != 0; }
    };
    struct Slot {
        std::unique_ptr<Owner> owner;
        std::optional<Key> observation;
        u64 observation_hash{}, execution_hash{}, generation{}, last_requested{}, last_use_tick{};
        std::atomic<u64> compiler_released{}, destroyed{};
        State state = State::Empty;
        std::size_t attempt{};
        bool lit{};
    };
    struct Stats {
        u64 observations{}, collisions{}, probation{}, retirements{}, destroyed{},
            failed_keys{}, queue_failures{}, exhausted{}, stale_tokens{}, max_owned{};
    } stats;
    // FableAi: Why a qualified request was not given a new pipeline this time. The log
    // reports each separately, so a full bank, an empty work budget and a build already
    // in flight can be told apart.
    enum class Refusal { None, Budget, Full, Busy };

    // CodexAstraLocal: Capacity is selected once, before any asynchronous slot
    // borrower exists. Attempt credits and compiler/command/GPU release do not
    // depend on this residency choice; reset never resizes or changes it.
    explicit Cache(Partitions selected = Partitions{}) : partitions{std::move(selected)},
        active_slots{[this] {
            std::size_t count{};
            for (std::size_t tier = 0; tier < Partitions::Count; ++tier)
                count += partitions.Owners(tier);
            return std::min(count, Slots);
        }()} {}
    Cache(const Cache&) = delete;
    Cache& operator=(const Cache&) = delete;

    // CodexAstraLocal: Ready-map lookup never exposes retired or destruction-queued
    // owners. Final full execution/owner equality is still checked by the caller.
    // FableAi: Emulation thread, once per draw. The scan reads the compact hash table
    // (8 bytes per slot) and touches a Slot, which is far larger, only on a match.
    Slot* Find(u64 execution_hash) {
        for (std::size_t i = 0; i < active_slots; ++i) {
            if (lookup[i] != execution_hash) continue;
            auto& slot = slots[i];
            if (Active(slot.state) && slot.execution_hash == execution_hash && slot.owner)
                return &slot;
        }
        return nullptr;
    }
    void Requested(Slot& slot) {
        // CodexAstraLocal: A terminal failed key cannot become useful by being
        // requested again; leave it reclaimable while the failed ledger blocks retries.
        if (slot.state != State::Failed) slot.last_requested = swap;
    }
    Token Selected(Slot& slot, u64 tick) {
        Requested(slot);
        slot.last_use_tick = std::max(slot.last_use_tick, tick);
        return {static_cast<std::size_t>(&slot - slots.data()), slot.generation};
    }
    // CodexAstraLocal: A stream-buffer wait can flush between bind and draw. The
    // caller stamps the same token after actual draw enqueue, retaining both ticks.
    void DrawQueued(Token token, u64 tick) {
        if (!token || slots[token.slot].generation != token.generation ||
            !Active(slots[token.slot].state)) {
            ++stats.stale_tokens;
            return;
        }
        auto& slot = slots[token.slot];
        slot.last_use_tick = std::max(slot.last_use_tick, tick);
    }

    // CodexAstraLocal: Exact-key fixed-table probation counts all requests in an
    // eight-swap window, with at most16 per interval. A collision only loses demand.
    bool Observe(u64 hash, const Key& key) {
        if (disabled) return false; // CodexAstraLocal: Observe demand even while work credit refills.
        ++stats.observations;
        if (Failed(hash, key)) { ++stats.failed_keys; return false; }
        auto& entry = observations[ObservationIndex(hash, key)];
        if (!entry.key || entry.hash != hash || !(*entry.key == key)) {
            stats.collisions += entry.key.has_value();
            entry.key = key;
            entry.hash = hash;
            entry.last_swap = swap;
            entry.counts = {};
        } else if (swap != entry.last_swap) {
            const u64 elapsed = swap - entry.last_swap;
            if (elapsed >= Window) entry.counts = {};
            else {
                for (std::size_t i = Window; i-- > elapsed;)
                    entry.counts[i] = entry.counts[i - elapsed];
                std::fill_n(entry.counts.begin(), elapsed, 0);
            }
            entry.last_swap = swap;
        }
        entry.counts[0] = std::min<unsigned>(Requests, entry.counts[0] + 1);
        const bool qualified = Qualified(entry);
        stats.probation += !qualified;
        return qualified;
    }

    // CodexAstraLocal: Ready lookup is independent of bounded new-work admission;
    // lifetime attempts remain observable without permanently blocking a session.
    bool AcceptingDemand(std::size_t combined_attempts) const {
        return !disabled; // CodexAstraLocal: Attempts are telemetry, not a permanent admission gate.
    }
    // CodexAstraLocal: Exhaustion of one tier stops only its new demand; ready
    // lookup and the other tier remain usable while work credit replenishes.
    bool AcceptingDemand(std::size_t combined_attempts, std::size_t partition) {
        if (disabled || partition >= Partitions::Count) return false;
        // CodexAstraLocal: Keep recurring misses observable while credits refill,
        // without copying large exact keys on every throttled draw.
        return DemandBudget(partition) || (++throttled_observations[partition] & 63) == 0;
    }

    // FableAi: Emulation thread. Names the first rule CanCreate would refuse this key
    // on, without changing any counter; None means CanCreate would accept it.
    Refusal WhyNot(bool external_pending, const Key& key) const {
        const auto partition = Partitions::Index(key);
        if (!DemandBudget(partition) || !AnyTierCredit()) return Refusal::Budget;
        if (Owned(partition) >= partitions.Owners(partition) || owned >= active_slots)
            return Refusal::Full;
        if (external_pending || Jobs() >= MaxJobs ||
            (last_admission && swap - *last_admission < Interval))
            return Refusal::Busy;
        return Refusal::None;
    }

    // FableAi: external_pending is the one link left to the GPU-vertex bank: both banks
    // build on the same single worker, and a GPU-vertex build in flight defers this one.
    bool CanCreate(std::size_t combined_attempts, bool external_pending) {
        if (disabled || !shared_credit.Available() || !AnyTierCredit()) {
            ++stats.exhausted;
            return false;
        }
        if (owned >= active_slots) {
            return false;
        }
        return !external_pending && Jobs() < MaxJobs &&
            (!last_admission || swap - *last_admission >= Interval);
    }

    // CodexAstraLocal: Count in-flight, failed and retiring owners against their
    // original partition until physical destruction publishes completion.
    bool CanCreate(std::size_t combined_attempts, bool external_pending, const Key& key) {
        const auto partition = Partitions::Index(key);
        if (!DemandBudget(partition)) { ++stats.exhausted; return false; }
        return Owned(partition) < partitions.Owners(partition) &&
               CanCreate(combined_attempts, external_pending);
    }

    // CodexAstraLocal: Reserve counts the slot and renewable work token before
    // allocation. Allocation/queue failures cannot create an unaccounted owner.
    Slot* Reserve(u64 hash, const Key& key, bool lit, std::size_t& combined_attempts,
                  bool external_pending) {
        if (!CanCreate(combined_attempts, external_pending, key) || Failed(hash, key))
            return nullptr;
        const auto& seen = observations[ObservationIndex(hash, key)];
        if (!seen.key || seen.hash != hash || !(*seen.key == key) ||
            seen.last_swap != swap || !Qualified(seen)) return nullptr;
        for (auto& slot : ActiveSlots()) {
            if (slot.state != State::Empty) continue;
            if (slot.generation == std::numeric_limits<u64>::max()) {
                disabled = true;
                return nullptr;
            }
            ++slot.generation;
            slot.observation = key;
            slot.observation_hash = hash;
            slot.execution_hash = 0;
            slot.last_requested = swap;
            slot.last_use_tick = 0;
            slot.lit = lit;
            slot.state = State::Reserved;
            slot.attempt = attempts;
            ledger[attempts % CpuAttempts] = Attempt{key, hash, false};
            // CodexAstraLocal: Owner counts stay bounded; lifetime diagnostics may grow.
            shared_credit.Spend();
            partition_credit[Partitions::Index(key)].Spend();
            ++attempts;
            ++combined_attempts;
            ++owned;
            if constexpr (Partitions::Count > 1) {
                ++partition_owned[Partitions::Index(key)];
                ++partition_attempts[Partitions::Index(key)];
            }
            stats.max_owned = std::max<u64>(stats.max_owned, owned);
            last_admission = swap;
            return &slot;
        }
        return nullptr;
    }
    void AllocationFailed(Slot& slot) noexcept {
        ledger[slot.attempt % CpuAttempts].failed = true;
        slot.state = State::Failed;
        slot.compiler_released.store(slot.generation, std::memory_order_release);
    }

    // CodexAstraLocal: The stable slot's release generation is the final access
    // after Build/failed completion, so early IsDone publication cannot free an
    // owner still read by logging/caller epilogues. No owning capture can unwind
    // on a caller after a failed enqueue.
    template<class Queue, class Build>
    bool Start(Slot& slot, std::unique_ptr<Owner> owner, u64 execution_hash,
               Queue& queue, Build build) noexcept {
        static_assert(std::is_trivially_destructible_v<Build>);
        slot.owner = std::move(owner);
        slot.execution_hash = execution_hash;
        slot.state = State::Building;
        lookup[static_cast<std::size_t>(&slot - slots.data())] = execution_hash;
        auto* stable = &slot;
        const auto generation = slot.generation;
        try {
            queue.QueueWork([stable, generation, build] {
                try {
                    if (!build(*stable->owner)) stable->owner->MarkFailed();
                } catch (...) {
                    if (!stable->owner->IsDone()) stable->owner->MarkFailed();
                }
                stable->compiler_released.store(generation, std::memory_order_release);
            });
            return true;
        } catch (...) {
            slot.owner->MarkFailed();
            ledger[slot.attempt % CpuAttempts].failed = true;
            slot.state = State::Failed;
            slot.compiler_released.store(generation, std::memory_order_release);
            ++stats.queue_failures;
            return false;
        }
    }

    // CodexAstraLocal: Caller invokes only immediately after its existing command
    // worker drain. Invalidation is at that boundary; GPU completion and compiler
    // release remain independent. At most one destroy job exists, and its owner
    // remains in the fixed slot until the worker publishes completion.
    template <class Queue, class Invalidate>
    void FrameAfterDrain(u64 known_gpu_tick, std::size_t combined_attempts, bool external_pending,
                         Queue& queue, Invalidate invalidate) {
        if (swap == std::numeric_limits<u64>::max()) { disabled = true; return; }
        ++swap;
        RefillWork(CompileBudget::NowMs());
        for (auto& slot : ActiveSlots()) {
            if (slot.state == State::DestroyQueued &&
                slot.destroyed.load(std::memory_order_acquire) == slot.generation) {
                slot.state = State::Empty;
                if constexpr (Partitions::Count > 1)
                    --partition_owned[Partitions::Index(*slot.observation)];
                slot.observation.reset();
                --owned;
                ++stats.destroyed;
            }
            if (slot.state == State::Building && Released(slot)) {
                const bool failed = slot.owner->HasFailed() || !slot.owner->Handle();
                slot.state = failed ? State::Failed : State::Ready;
                ledger[slot.attempt % CpuAttempts].failed |= failed;
            }
        }
        if (disabled) return;
        // CodexAstraLocal: Retire only to make a physically necessary replacement
        // while creation tokens remain. One in-flight retirement prevents one miss
        // from emptying the bank before its first replacement can be admitted.
        const bool pressure = owned == active_slots || PartitionPressure();
        bool retiring = false;
        for (const auto& slot : ActiveSlots())
            retiring |= slot.state == State::Retired || slot.state == State::DestroyQueued;
        if (pressure && shared_credit.Available() && AnyTierCredit() && !retiring && FreshDemand()) {
            Slot* oldest{};
            for (auto& slot : ActiveSlots()) {
                if ((slot.state != State::Ready && slot.state != State::Failed) ||
                    !Released(slot) || !ReplacementDemand(slot) ||
                    (slot.state != State::Failed && swap - slot.last_requested < Window))
                    continue;
                if (!oldest || (slot.state == State::Failed && oldest->state != State::Failed) ||
                    (slot.state == oldest->state && slot.last_requested < oldest->last_requested))
                    oldest = &slot;
            }
            if (oldest) {
                // CodexAstraLocal: Removal from lookup precedes any later queued draw.
                oldest->state = State::Retired;
                lookup[static_cast<std::size_t>(oldest - slots.data())] = 0;
                invalidate(oldest->owner.get());
                ++stats.retirements;
            }
        }
        if (external_pending || AnyJob()) return;
        for (auto& slot : ActiveSlots()) {
            if (slot.state != State::Retired || !Released(slot) ||
                known_gpu_tick < slot.last_use_tick) continue;
            slot.state = State::DestroyQueued;
            auto* stable = &slot;
            const auto generation = slot.generation;
            try {
                queue.QueueWork([stable, generation] {
                    stable->owner.reset();
                    stable->destroyed.store(generation, std::memory_order_release);
                });
            } catch (...) {
                slot.state = State::Retired;
                disabled = true;
                ++stats.queue_failures;
            }
            break;
        }
    }

    // CodexAstraLocal: Only the inherited complete title/shutdown drains permit
    // unconditional teardown. Runtime capacity reuse never calls this method.
    void ResetAfterDrain() {
        for (auto& slot : ActiveSlots()) {
            slot.owner.reset();
            slot.observation.reset();
            slot.state = State::Empty;
            slot.last_requested = slot.last_use_tick = 0;
        }
        observations = {};
        ledger = {};
        lookup = {};
        swap = attempts = owned = 0;
        partition_owned = {};
        partition_attempts = {};
        last_admission.reset();
        disabled = false;
        shared_credit.Reset();
        for (auto& credit : partition_credit) credit.Reset();
        stats = {};
    }
    // CodexAstraLocal: Final bounded census reads producer-owned attempt
    // metadata only, never the unique_ptr being destroyed on the worker.
    template<class Visitor> void VisitAttempts(Visitor visitor) const {
        for (std::size_t i = attempts > CpuAttempts ? attempts - CpuAttempts : 0; i < attempts; ++i) {
            const auto& entry = ledger[i % CpuAttempts];
            visitor(i + 1, *entry.key, entry.hash, entry.failed);
        }
    }
    // FableAi: Takes one build from the allowance shared by this bank's tiers without
    // starting a build; false when it is empty. The renderer does not call it (the
    // GPU-vertex bank used to, and now has an allowance of its own); the host checks use
    // it to empty the allowance.
    bool SpendWork() {
        return !disabled && shared_credit.Spend();
    }
    void RefillWork(u64 now_ms) {
        shared_credit.Refill(now_ms);
        for (auto& credit : partition_credit) credit.Refill(now_ms);
    }
    u64 WorkCredits() const { return shared_credit.Credits(); }
    u64 WorkRefilled() const { return shared_credit.Replenished(); }
    u64 TierCredits(std::size_t tier) const { return partition_credit[tier].Credits(); }
    std::size_t Owned() const { return owned; }
    std::size_t Capacity() const { return active_slots; }
    std::size_t Capacity(std::size_t partition) const { return partitions.Owners(partition); }
    std::size_t Attempts() const { return attempts; }
    // CodexAstraLocal: Reports and pressure checks use owner-thread counters,
    // never the unique_ptr concurrently released by the optional worker.
    std::size_t Owned(std::size_t partition) const {
        if constexpr (Partitions::Count == 1) return owned;
        else return partition_owned[partition];
    }
    std::size_t Attempts(std::size_t partition) const {
        if constexpr (Partitions::Count == 1) return attempts;
        else return partition_attempts[partition];
    }
    u64 Swap() const { return swap; }
    bool Disabled() const { return disabled; }
    auto AllSlots() const { return ActiveSlots(); }
    bool AnyJob() const { return Jobs() != 0; }
    // FableAi: Emulation thread. Counts builds and destroys queued on the optional worker
    // that it has not finished. New builds are admitted while this is below MaxJobs; the
    // worker still runs them one at a time, so only the queue is deeper. A build takes
    // about 10 ms, and with one in the queue the worker sat idle over 90% of the time
    // while qualified draws were refused.
    std::size_t Jobs() const {
        std::size_t jobs{};
        for (const auto& slot : ActiveSlots())
            jobs += slot.state == State::DestroyQueued ||
                    (slot.state == State::Building && !Released(slot));
        return jobs;
    }
    static constexpr std::size_t MaxJobs = 4;

private:
    std::span<Slot> ActiveSlots() { return {slots.data(), active_slots}; }
    std::span<const Slot> ActiveSlots() const { return {slots.data(), active_slots}; }
    struct Observation {
        std::optional<Key> key;
        u64 hash{}, last_swap{};
        std::array<std::uint8_t, Window> counts{};
    };
    struct Attempt { std::optional<Key> key; u64 hash{}; bool failed{}; };
    static bool Active(State state) {
        return state == State::Building || state == State::Ready || state == State::Failed;
    }
    static bool Released(const Slot& slot) {
        return slot.compiler_released.load(std::memory_order_acquire) == slot.generation;
    }
    static bool Qualified(const Observation& entry) {
        unsigned count{}, distinct{};
        for (auto value : entry.counts) { count += value; distinct += value != 0; }
        return count >= Requests && distinct >= Distinct;
    }
    bool Failed(u64 hash, const Key& key) const {
        for (std::size_t i = 0; i < std::min(attempts, CpuAttempts); ++i)
            if (ledger[i].failed && ledger[i].hash == hash && *ledger[i].key == key) return true;
        return false;
    }
    // CodexAstraLocal: Preserve all 64 full-tier probation slots. A stable draw
    // observes both tiers consecutively; a shared modulo bucket would otherwise
    // let their exact, different keys erase each other's history forever.
    static std::size_t ObservationIndex(u64 hash, const Key& key) {
        return Partitions::Index(key) * Observations + hash % Observations;
    }
    bool FreshDemand(std::optional<std::size_t> partition = {}) const {
        for (const auto& seen : observations) {
            if (!seen.key || seen.last_swap != swap - 1 || !Qualified(seen) ||
                (partition && Partitions::Index(*seen.key) != *partition) ||
                (Partitions::Count > 1 && !DemandBudget(Partitions::Index(*seen.key))) ||
                Failed(seen.hash, *seen.key)) continue;
            bool resident = false;
            for (const auto& slot : ActiveSlots())
                resident |= Active(slot.state) && slot.observation &&
                    slot.observation_hash == seen.hash && *slot.observation == *seen.key;
            if (!resident) return true;
        }
        return false;
    }
    // CodexAstraLocal: A ninth full owner must be able to replace an idle full
    // owner even when the partial half is empty. Conversely, partial pressure
    // cannot evict a full owner. Both demand and victim belong to the same tier.
    bool AnyTierCredit() const {
        for (const auto& credit : partition_credit) if (credit.Available()) return true;
        return false;
    }
    bool DemandBudget(std::size_t partition) const {
        return !disabled && shared_credit.Available() && partition_credit[partition].Available();
    }
    bool PartitionPressure() const {
        if constexpr (Partitions::Count == 1) return false;
        for (std::size_t i = 0; i < Partitions::Count; ++i)
            if (Owned(i) >= partitions.Owners(i) && DemandBudget(i) && FreshDemand(i))
                return true;
        return false;
    }
    bool ReplacementDemand(const Slot& slot) const {
        if constexpr (Partitions::Count == 1) return true;
        const auto partition = Partitions::Index(*slot.observation);
        return DemandBudget(partition) && FreshDemand(partition) &&
               Owned(partition) >= partitions.Owners(partition);
    }
    // CodexAstraLocal: Preserve startup burst capacity; subsequently admit at
    // most two shared builds/sec, two full PSOs/sec and one partial PSO/sec.
    // FableAi: Only this bank's tiers draw on the shared allowance. At 256 it ran out
    // before a full CPU tier and the partial tier had both spent their own startup
    // credit, hence 512.
    CompileBudget shared_credit{InitialWorkCredit, 500};
    std::array<CompileBudget, Partitions::Count> partition_credit = [] {
        if constexpr (Partitions::Count == 1)
            return std::array{CompileBudget{Partitions::Attempts(0), 500}};
        else
            return std::array{CompileBudget{Partitions::Attempts(0), 500},
                              CompileBudget{Partitions::Attempts(1), 1000}};
    }();
    const Partitions partitions;
    const std::size_t active_slots;
    std::array<Slot, Slots> slots;
    // FableAi: execution_hash of each slot that Find may return, 0 otherwise. Written
    // where a slot starts building, is retired, or the bank is reset. A slot whose real
    // hash is 0 is simply not found, which costs that one configuration its reuse.
    std::array<u64, Slots> lookup{};
    std::array<Observation, Observations * Partitions::Count> observations;
    std::array<Attempt, CpuAttempts> ledger;
    u64 swap{};
    std::size_t attempts{}, owned{};
    std::array<std::size_t, Partitions::Count> partition_owned{}, partition_attempts{}, throttled_observations{};
    std::optional<u64> last_admission;
    bool disabled{};
};
} // namespace Vulkan::AdaptiveCpu
