// Copyright 2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

package org.citra.citra_emu.features.updatechecker

// CodexAstraUlt-2: Main-thread-owned state permits warm reopen checks without
// overlapping requests, repeated prompts or a persistent polling worker.
class UberharUpdateSchedule {
    private var lastStartedMillis: Long? = null
    private var inFlight = false
    private var lastOfferedVersion: String? = null

    fun tryStart(nowMillis: Long): Boolean {
        if (inFlight) {
            return false
        }
        val previous = lastStartedMillis
        if (previous != null && nowMillis >= previous) {
            // CodexAstraUlt-2: Null distinguishes the first check at time zero.
            // A backwards clock or overflow-sized elapsed time allows a retry.
            val elapsed = nowMillis - previous
            if (elapsed >= 0L && elapsed < CHECK_INTERVAL_MILLIS) {
                return false
            }
        }
        lastStartedMillis = nowMillis
        inFlight = true
        return true
    }

    fun complete() {
        // CodexAstraUlt-2: Completion also covers failure/cancellation; the
        // start-based cooldown and last offered version intentionally survive.
        inFlight = false
    }

    fun shouldOffer(version: String): Boolean = version != lastOfferedVersion

    fun markOffered(version: String) {
        // CodexAstraUlt-2: Mark only when the UI actually commits the prompt.
        lastOfferedVersion = version
    }

    companion object {
        private const val CHECK_INTERVAL_MILLIS = 5 * 60 * 1000L
    }
}
