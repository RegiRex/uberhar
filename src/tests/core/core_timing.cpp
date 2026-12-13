// Copyright 2016 Dolphin Emulator Project / 2017 Dolphin Emulator Project
// Licensed under GPLv2+
// Refer to the license.txt file included.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <bitset>
#include <chrono>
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

// FableAi: Runs the budget the recompiler is given at many downcounts and carried
// fractions and checks it is exact: charging it ends the slice, charging one instruction
// less does not. The fractions come from AddTicks itself, in runs of 1, 2 and 7 ticks.
static void CheckInstructionTicksLeft(Core::Timing& timing) {
    auto timer = timing.GetTimer(0);
    u32 checked = 0, one_left = 0;
    for (const s64 slice : {s64{1}, s64{2}, s64{3}, s64{7}, s64{100}, s64{4'999}, s64{65'537},
                            s64{MAX_SLICE_LENGTH}}) {
        for (u64 warm_up = 0; warm_up < 40; ++warm_up) {
            // A new slice, then a few short runs so that a fraction of a tick is carried.
            timer->Advance();
            timer->SetNextSlice(slice);
            for (u64 i = 0; i < warm_up && timer->GetDowncount() > 1; ++i) {
                timer->AddTicks(1 + (i * warm_up) % 3 * 3 % 7);
            }
            const s64 downcount = timer->GetDowncount();
            if (downcount <= 0) {
                REQUIRE(0 == timer->GetInstructionTicksLeft());
                continue;
            }
            const u64 left = timer->GetInstructionTicksLeft();
            REQUIRE(left >= 1);
            // Asking is free: the same answer again and the downcount where it was.
            REQUIRE(left == timer->GetInstructionTicksLeft());
            REQUIRE(downcount == timer->GetDowncount());
            // One instruction short of the budget leaves the slice unfinished, and that
            // last instruction finishes it.
            timer->AddTicks(left - 1);
            REQUIRE(timer->GetDowncount() > 0);
            one_left += timer->GetInstructionTicksLeft() == 1;
            timer->AddTicks(1);
            REQUIRE(timer->GetDowncount() <= 0);
            REQUIRE(0 == timer->GetInstructionTicksLeft());
            ++checked;
        }
    }
    // Above 1:1 the short slices are used up by the warm-up runs and are not counted.
    REQUIRE(checked > 100);
    REQUIRE(one_left == checked);
}

// FableAi: At the Old 3DS's clock the budget is the downcount, as it always was.
TEST_CASE("CoreTiming[InstructionTicksLeft 1:1]", "[core]") {
    Core::Timing timing(1, 100);
    auto timer = timing.GetTimer(0);
    timer->Advance();
    timer->SetNextSlice();
    REQUIRE(static_cast<u64>(MAX_SLICE_LENGTH) == timer->GetInstructionTicksLeft());
    timer->AddTicks(1'000);
    REQUIRE(static_cast<u64>(MAX_SLICE_LENGTH - 1'000) == timer->GetInstructionTicksLeft());
    CheckInstructionTicksLeft(timing);
    // Back at 1:1 with a fraction left over from three times the clock.
    timing.SetProcessorClockMultiplier(3);
    timer->Advance();
    timer->SetNextSlice();
    timer->AddTicks(2);
    timing.SetProcessorClockMultiplier(1);
    REQUIRE(static_cast<u64>(timer->GetDowncount()) == timer->GetInstructionTicksLeft());
    CheckInstructionTicksLeft(timing);
}

// FableAi: At the New 3DS's 804 MHz three instruction ticks make one system tick, so a
// whole slice takes three times the downcount. Handing out the downcount itself, as
// before, ended each run with two thirds of the slice left.
TEST_CASE("CoreTiming[InstructionTicksLeft 804 MHz]", "[core]") {
    Core::Timing timing(1, 100);
    auto timer = timing.GetTimer(0);
    timing.SetProcessorClockMultiplier(3);
    timer->Advance();
    timer->SetNextSlice(1'000);
    const u64 left = timer->GetInstructionTicksLeft();
    REQUIRE(left >= 2'999);
    REQUIRE(left <= 3'001);
    // The old budget: a third of the slice is charged and the rest is still to run.
    timer->AddTicks(1'000);
    REQUIRE(timer->GetDowncount() >= 666);
    CheckInstructionTicksLeft(timing);
}

// FableAi: The governor grants any clock between the Old 3DS's and the one asked for, so
// the scale is not a round fraction. This drives the real governor to such a grant.
TEST_CASE("CoreTiming[InstructionTicksLeft governed clock]", "[core]") {
    using G = Core::ClockGovernor;
    Core::Timing timing(1, 100);
    auto timer = timing.GetTimer(0);
    timing.SetProcessorClockMultiplier(3);
    const auto charged = [&](u64 ticks) {
        timer->Advance();
        timer->SetNextSlice();
        const s64 before = timer->GetDowncount();
        timer->AddTicks(ticks);
        return before - timer->GetDowncount();
    };
    REQUIRE(charged(300'000) >= 99'999);
    REQUIRE(charged(300'000) <= 100'000);
    // Two stretches of VBlanks that took the host 30 ms each for 16.7 ms emulated, with
    // the core never idle: the clock is lowered to 3 * Aim * 16715 / 30000, about 1.42.
    for (u32 i = 0; i < 2 * G::StretchVBlanks; ++i) {
        timer->Advance();
        timer->SetNextSlice();
        timer->AddTicks(timer->GetInstructionTicksLeft());
        timing.GovernProcessorClock(std::chrono::microseconds{16'715},
                                    std::chrono::microseconds{30'000});
    }
    const double granted = 3.0 * G::Aim * 16'715 / 30'000;
    REQUIRE(static_cast<double>(charged(300'000)) == Catch::Approx(300'000 / granted).margin(1));
    CheckInstructionTicksLeft(timing);
}

// FableAi: The user's clock percentage multiplies with the title's clock. Under 100% an
// instruction costs more than one system tick (the budget is smaller than the downcount),
// and odd percentages give scales that no power of two divides.
TEST_CASE("CoreTiming[InstructionTicksLeft clock percentage]", "[core]") {
    Core::Timing timing(1, 100);
    auto timer = timing.GetTimer(0);
    // 40%: 2.5 system ticks per instruction.
    timing.UpdateClockSpeed(40);
    timer->Advance();
    timer->SetNextSlice(1'000);
    REQUIRE(400 == timer->GetInstructionTicksLeft());
    timer->SetNextSlice(1'001);
    REQUIRE(401 == timer->GetInstructionTicksLeft());
    CheckInstructionTicksLeft(timing);
    for (const u32 percentage : {5u, 25u, 37u, 73u, 99u, 101u, 173u, 400u}) {
        for (const u32 multiplier : {1u, 3u}) {
            timing.SetProcessorClockMultiplier(multiplier);
            timing.UpdateClockSpeed(percentage);
            CheckInstructionTicksLeft(timing);
        }
    }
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
