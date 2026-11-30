// Copyright 2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

package org.citra.citra_emu.features.updatechecker

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

// CodexAstraUlt-2: Exercise reopening, slow/failing requests and prompt delivery
// as user-observable scenarios with a supplied monotonic clock, without Android.
class UberharUpdateScheduleTest {
    @Test
    fun firstCheckAtBootTimeZeroIsAllowed() {
        val schedule = UberharUpdateSchedule()
        assertTrue(schedule.tryStart(0L))
        assertFalse(schedule.tryStart(0L))
    }

    @Test
    fun warmReopenWaitsUntilExactFiveMinuteBoundary() {
        val schedule = UberharUpdateSchedule()
        assertTrue(schedule.tryStart(17L))
        schedule.complete()
        assertFalse(schedule.tryStart(17L))
        assertFalse(schedule.tryStart(300_016L))
        assertTrue(schedule.tryStart(300_017L))
    }

    @Test
    fun slowRequestCannotOverlapEvenAfterCooldown() {
        val schedule = UberharUpdateSchedule()
        assertTrue(schedule.tryStart(0L))
        assertFalse(schedule.tryStart(300_000L))
        assertFalse(schedule.tryStart(900_000L))
        schedule.complete()
        assertTrue(schedule.tryStart(900_000L))
    }

    @Test
    fun failedRequestCompletionRetainsCooldownFromItsStart() {
        val schedule = UberharUpdateSchedule()
        assertTrue(schedule.tryStart(1_000L))
        schedule.complete()
        assertFalse(schedule.tryStart(300_999L))
        assertTrue(schedule.tryStart(301_000L))
    }

    @Test
    fun backwardsClockAllowsFreshCheckWithoutDefeatingInflightGuard() {
        val schedule = UberharUpdateSchedule()
        assertTrue(schedule.tryStart(500_000L))
        assertFalse(schedule.tryStart(0L))
        schedule.complete()
        assertTrue(schedule.tryStart(0L))
        schedule.complete()
        assertFalse(schedule.tryStart(299_999L))
        assertTrue(schedule.tryStart(300_000L))
    }

    @Test
    fun displayedVersionRemainsDeduplicatedAfterFailedCheck() {
        val schedule = UberharUpdateSchedule()
        assertTrue(schedule.shouldOffer("0.1.60"))
        schedule.markOffered("0.1.60")
        assertFalse(schedule.shouldOffer("0.1.60"))
        assertTrue(schedule.tryStart(0L))
        schedule.complete()
        assertFalse(schedule.shouldOffer("0.1.60"))
        assertTrue(schedule.shouldOffer("0.1.61"))
        schedule.markOffered("0.1.61")
        assertFalse(schedule.shouldOffer("0.1.61"))
    }

    @Test
    fun undisplayedCandidateCanStillBeOfferedAfterNavigation() {
        val schedule = UberharUpdateSchedule()
        assertTrue(schedule.shouldOffer("0.1.60"))
        assertTrue(schedule.tryStart(0L))
        schedule.complete()
        assertTrue(schedule.shouldOffer("0.1.60"))
    }

    @Test
    fun extremeTimestampsCannotOverflowIntoAnIncorrectCooldown() {
        val schedule = UberharUpdateSchedule()
        assertTrue(schedule.tryStart(Long.MIN_VALUE))
        schedule.complete()
        assertTrue(schedule.tryStart(Long.MAX_VALUE))
        schedule.complete()
        assertFalse(schedule.tryStart(Long.MAX_VALUE))
        assertTrue(schedule.tryStart(Long.MAX_VALUE - 1L))
    }
}
