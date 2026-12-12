// Copyright 2016 Dolphin Emulator Project / 2017 Dolphin Emulator Project
// Licensed under GPLv2+
// Refer to the license.txt file included.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <bitset>
#include <string>
#include "common/file_util.h"
#include "core/core.h"
#include "core/core_timing.h"

// Numbers are chosen randomly to make sure the correct one is given.
static constexpr std::array<u64, 5> CB_IDS{{42, 144, 93, 1026, UINT64_C(0xFFFF7FFFF7FFFF)}};
static constexpr int MAX_SLICE_LENGTH =
    BASE_CLOCK_RATE_ARM11 / 234; // Copied from CoreTiming internals

static std::bitset<CB_IDS.size()> callbacks_ran_flags;
static u64 expected_callback = 0;
static s64 lateness = 0;

template <unsigned int IDX>
void CallbackTemplate(std::uintptr_t user_data, s64 cycles_late) {
    static_assert(IDX < CB_IDS.size(), "IDX out of range");
    callbacks_ran_flags.set(IDX);
    REQUIRE(CB_IDS[IDX] == user_data);
    REQUIRE(CB_IDS[IDX] == expected_callback);
    REQUIRE(lateness == cycles_late);
}

static void AdvanceAndCheck(Core::Timing& timing, u32 idx, int downcount, int expected_lateness = 0,
                            int cpu_downcount = 0) {
    callbacks_ran_flags = 0;
    expected_callback = CB_IDS[idx];
    lateness = expected_lateness;

    timing.GetTimer(0)->AddTicks(timing.GetTimer(0)->GetDowncount() -
                                 cpu_downcount); // Pretend we executed X cycles of instructions.

    timing.GetTimer(0)->Advance();
    timing.GetTimer(0)->SetNextSlice();

    REQUIRE(decltype(callbacks_ran_flags)().set(idx) == callbacks_ran_flags);
    REQUIRE(downcount == timing.GetTimer(0)->GetDowncount());
}

TEST_CASE("CoreTiming[BasicOrder]", "[core]") {
    Core::Timing timing(1, 100);

    Core::TimingEventType* cb_a = timing.RegisterEvent("callbackA", CallbackTemplate<0>);
    Core::TimingEventType* cb_b = timing.RegisterEvent("callbackB", CallbackTemplate<1>);
    Core::TimingEventType* cb_c = timing.RegisterEvent("callbackC", CallbackTemplate<2>);
    Core::TimingEventType* cb_d = timing.RegisterEvent("callbackD", CallbackTemplate<3>);
    Core::TimingEventType* cb_e = timing.RegisterEvent("callbackE", CallbackTemplate<4>);

    // Enter slice 0
    timing.GetTimer(0)->Advance();
    timing.GetTimer(0)->SetNextSlice();

    // D -> B -> C -> A -> E
    timing.ScheduleEvent(1000, cb_a, CB_IDS[0], 0);
    REQUIRE(1000 == timing.GetTimer(0)->GetDowncount());
    timing.ScheduleEvent(500, cb_b, CB_IDS[1], 0);
    REQUIRE(500 == timing.GetTimer(0)->GetDowncount());
    timing.ScheduleEvent(800, cb_c, CB_IDS[2], 0);
    REQUIRE(500 == timing.GetTimer(0)->GetDowncount());
    timing.ScheduleEvent(100, cb_d, CB_IDS[3], 0);
    REQUIRE(100 == timing.GetTimer(0)->GetDowncount());
    timing.ScheduleEvent(1200, cb_e, CB_IDS[4], 0);
    REQUIRE(100 == timing.GetTimer(0)->GetDowncount());

    AdvanceAndCheck(timing, 3, 400);
    AdvanceAndCheck(timing, 1, 300);
    AdvanceAndCheck(timing, 2, 200);
    AdvanceAndCheck(timing, 0, 200);
    AdvanceAndCheck(timing, 4, MAX_SLICE_LENGTH);
}

namespace SharedSlotTest {
static unsigned int counter = 0;

template <unsigned int ID>
void FifoCallback(std::uintptr_t user_data, s64 cycles_late) {
    static_assert(ID < CB_IDS.size(), "ID out of range");
    callbacks_ran_flags.set(ID);
    REQUIRE(CB_IDS[ID] == user_data);
    REQUIRE(ID == counter);
    REQUIRE(lateness == cycles_late);
    ++counter;
}
} // namespace SharedSlotTest

TEST_CASE("CoreTiming[SharedSlot]", "[core]") {
    using namespace SharedSlotTest;

    Core::Timing timing(1, 100);

    Core::TimingEventType* cb_a = timing.RegisterEvent("callbackA", FifoCallback<0>);
    Core::TimingEventType* cb_b = timing.RegisterEvent("callbackB", FifoCallback<1>);
    Core::TimingEventType* cb_c = timing.RegisterEvent("callbackC", FifoCallback<2>);
    Core::TimingEventType* cb_d = timing.RegisterEvent("callbackD", FifoCallback<3>);
    Core::TimingEventType* cb_e = timing.RegisterEvent("callbackE", FifoCallback<4>);

    timing.ScheduleEvent(1000, cb_a, CB_IDS[0], 0);
    timing.ScheduleEvent(1000, cb_b, CB_IDS[1], 0);
    timing.ScheduleEvent(1000, cb_c, CB_IDS[2], 0);
    timing.ScheduleEvent(1000, cb_d, CB_IDS[3], 0);
    timing.ScheduleEvent(1000, cb_e, CB_IDS[4], 0);

    // Enter slice 0
    timing.GetTimer(0)->Advance();
    timing.GetTimer(0)->SetNextSlice();
    REQUIRE(1000 == timing.GetTimer(0)->GetDowncount());

    callbacks_ran_flags = 0;
    counter = 0;
    lateness = 0;
    timing.GetTimer(0)->AddTicks(timing.GetTimer(0)->GetDowncount());
    timing.GetTimer(0)->Advance();
    timing.GetTimer(0)->SetNextSlice();
    REQUIRE(MAX_SLICE_LENGTH == timing.GetTimer(0)->GetDowncount());
    REQUIRE(0x1FULL == callbacks_ran_flags.to_ullong());
}

TEST_CASE("CoreTiming[PredictableLateness]", "[core]") {
    Core::Timing timing(1, 100);

    Core::TimingEventType* cb_a = timing.RegisterEvent("callbackA", CallbackTemplate<0>);
    Core::TimingEventType* cb_b = timing.RegisterEvent("callbackB", CallbackTemplate<1>);

    // Enter slice 0
    timing.GetTimer(0)->Advance();
    timing.GetTimer(0)->SetNextSlice();

    timing.ScheduleEvent(100, cb_a, CB_IDS[0], 0);
    timing.ScheduleEvent(200, cb_b, CB_IDS[1], 0);

    AdvanceAndCheck(timing, 0, 90, 10, -10); // (100 - 10)
    AdvanceAndCheck(timing, 1, MAX_SLICE_LENGTH, 50, -50);
}

namespace ChainSchedulingTest {
static int reschedules = 0;

static void RescheduleCallback(Core::Timing& timing, std::uintptr_t user_data, s64 cycles_late) {
    --reschedules;
    REQUIRE(reschedules >= 0);
    REQUIRE(lateness == cycles_late);

    if (reschedules > 0)
        timing.ScheduleEvent(1000, reinterpret_cast<Core::TimingEventType*>(user_data), user_data);
}
} // namespace ChainSchedulingTest

TEST_CASE("CoreTiming[ChainScheduling]", "[core]") {
    using namespace ChainSchedulingTest;

    Core::Timing timing(1, 100);

    Core::TimingEventType* cb_a = timing.RegisterEvent("callbackA", CallbackTemplate<0>);
    Core::TimingEventType* cb_b = timing.RegisterEvent("callbackB", CallbackTemplate<1>);
    Core::TimingEventType* cb_c = timing.RegisterEvent("callbackC", CallbackTemplate<2>);
    Core::TimingEventType* cb_rs = timing.RegisterEvent(
        "callbackReschedule", [&timing](std::uintptr_t user_data, s64 cycles_late) {
            RescheduleCallback(timing, user_data, cycles_late);
        });

    // Enter slice 0
    timing.GetTimer(0)->Advance();
    timing.GetTimer(0)->SetNextSlice();

    timing.ScheduleEvent(800, cb_a, CB_IDS[0], 0);
    timing.ScheduleEvent(1000, cb_b, CB_IDS[1], 0);
    timing.ScheduleEvent(2200, cb_c, CB_IDS[2], 0);
    timing.ScheduleEvent(1000, cb_rs, reinterpret_cast<u64>(cb_rs), 0);
    REQUIRE(800 == timing.GetTimer(0)->GetDowncount());

    reschedules = 3;
    AdvanceAndCheck(timing, 0, 200);  // cb_a
    AdvanceAndCheck(timing, 1, 1000); // cb_b, cb_rs
    REQUIRE(2 == reschedules);

    timing.GetTimer(0)->AddTicks(timing.GetTimer(0)->GetDowncount());
    timing.GetTimer(0)->Advance();
    timing.GetTimer(0)->SetNextSlice(); // cb_rs
    REQUIRE(1 == reschedules);
    REQUIRE(200 == timing.GetTimer(0)->GetDowncount());

    AdvanceAndCheck(timing, 2, 800); // cb_c

    timing.GetTimer(0)->AddTicks(timing.GetTimer(0)->GetDowncount());
    timing.GetTimer(0)->Advance();
    timing.GetTimer(0)->SetNextSlice(); // cb_rs
    REQUIRE(0 == reschedules);
    REQUIRE(MAX_SLICE_LENGTH == timing.GetTimer(0)->GetDowncount());
}

// FableAi: A title at the New 3DS's 804 MHz is charged a third of the system ticks per
// instruction, and that multiplies with the user's clock percentage and survives a change
// of it.
TEST_CASE("CoreTiming[ProcessorClockMultiplier]", "[core]") {
    Core::Timing timing(1, 100);
    auto timer = timing.GetTimer(0);
    const auto charged = [&](u64 ticks) {
        const s64 before = timer->GetDowncount();
        timer->AddTicks(ticks);
        return before - timer->GetDowncount();
    };
    REQUIRE(300 == charged(300));
    timing.SetProcessorClockMultiplier(3);
    REQUIRE(100 == charged(300));
    timing.UpdateClockSpeed(200);
    REQUIRE(50 == charged(300));
    timing.SetProcessorClockMultiplier(1);
    REQUIRE(150 == charged(300));
    timing.SetProcessorClockMultiplier(0);
    REQUIRE(150 == charged(300));
}

// FableAi: At three times the clock a short run of instructions is less than one tick.
// The part left over must count with the next runs, or a loop of single instructions
// would never let emulated time pass.
TEST_CASE("CoreTiming[TickRemainder]", "[core]") {
    Core::Timing timing(1, 100);
    auto timer = timing.GetTimer(0);
    timing.SetProcessorClockMultiplier(3);
    const s64 before = timer->GetDowncount();
    for (int i = 0; i < 3000; ++i) {
        timer->AddTicks(1);
    }
    const s64 charged = before - timer->GetDowncount();
    REQUIRE(charged >= 999);
    REQUIRE(charged <= 1000);
}

// FableAi: The governor's decision for one measured stretch.
TEST_CASE("ClockGovernor[Evaluate]", "[core]") {
    using G = Core::ClockGovernor;
    // A title at the Old 3DS's clock is never touched, whatever the load.
    REQUIRE(1.0 == G::Evaluate(1.0, 1.0, 2.0, 1.0));
    // In real time with room: all that was asked for stays.
    REQUIRE(3.0 == G::Evaluate(3.0, 3.0, 0.5, 1.0));
    // Too slow with a core that never sleeps: lowered towards the aim.
    REQUIRE(G::Evaluate(3.0, 3.0, 1.7, 1.0) == Catch::Approx(3.0 * G::Aim / 1.7));
    // Never below the Old 3DS's clock.
    REQUIRE(1.0 == G::Evaluate(1.2, 3.0, 4.0, 1.0));
    // Too slow while the cores mostly sleep: the clock is not the cause.
    REQUIRE(3.0 == G::Evaluate(3.0, 3.0, 1.7, 0.5));
    // Room again: rises by one step at most, and not past what was asked.
    REQUIRE(G::Evaluate(2.0, 3.0, 0.4, 1.0) == Catch::Approx(2.0 * G::StepUp));
    REQUIRE(3.0 == G::Evaluate(2.9, 3.0, 0.4, 1.0));
    // Between the two thresholds nothing moves.
    REQUIRE(2.0 == G::Evaluate(2.0, 3.0, 0.88, 1.0));
}

// FableAi: The governor moves the clock only at the end of a full stretch after the one
// that set its baseline, and a pause starts the measuring over.
TEST_CASE("ClockGovernor[StepVBlank]", "[core]") {
    using G = Core::ClockGovernor;
    G governor;
    std::array<u64, G::MaxCores> ticks{}, idle{};
    double granted = 3.0;
    // One VBlank of 16.7 ms emulated that took the host 30 ms, core 0 never idle.
    const auto vblank = [&](s64 work_us) {
        ticks[0] += 4'481'136;
        ticks[1] += 4'481'136;
        idle[1] += 4'481'136;
        return governor.StepVBlank(granted, 3.0, 16'715, work_us, 2, ticks, idle);
    };
    for (u32 i = 0; i < 2 * G::StretchVBlanks - 1; ++i) {
        REQUIRE(3.0 == vblank(30'000));
    }
    granted = vblank(30'000);
    REQUIRE(granted == Catch::Approx(3.0 * G::Aim * 16'715 / 30'000));
    // A pause throws away the stretch and its baseline.
    const double held = granted;
    REQUIRE(held == vblank(G::NotAMeasureUs + 1));
    for (u32 i = 0; i < 2 * G::StretchVBlanks - 1; ++i) {
        REQUIRE(held == vblank(5'000));
    }
    REQUIRE(vblank(5'000) == Catch::Approx(held * G::StepUp));
}

// TODO: Add tests for multiple timers
