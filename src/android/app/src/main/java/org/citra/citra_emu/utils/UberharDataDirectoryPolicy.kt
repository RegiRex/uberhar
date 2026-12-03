// Copyright 2026 Uberhar contributors
// Licensed under GPLv2 or any later version. Refer to license.txt.

package org.citra.citra_emu.utils

// CodexAstraUlt-2: Recognize older data without requiring a marker, and keep
// adoption separate from copying the current installation into an empty folder.
object UberharDataDirectoryPolicy {
    const val MARKER = "uberhar-data.txt"

    enum class Kind { FILE, DIRECTORY, OTHER }
    data class Entry(val name: String, val kind: Kind)
    enum class Selection { EMPTY, EXISTING, UNRECOGNIZED, UNREADABLE }
    enum class Action { INITIALIZE, COPY_TO_EMPTY, CONFIRM_EXISTING, REJECT }

    // CodexAstraUlt-2: The inspection contract has no mutation operations. A
    // failed provider listing must remain distinct from an actually empty folder.
    interface Reader {
        fun entries(path: List<String>): List<Entry>?
        fun readableNonEmptyFile(path: List<String>): Boolean
    }

    fun inspect(reader: Reader): Selection {
        fun index(path: List<String>): Map<String, Entry>? {
            val entries = reader.entries(path) ?: return null
            if (entries.map { it.name }.distinct().size != entries.size) return null
            return entries.associateBy { it.name }
        }

        val root = index(emptyList()) ?: return Selection.UNREADABLE
        if (root.isEmpty()) return Selection.EMPTY
        val marker = root[MARKER]
        if (marker != null && marker.kind != Kind.FILE) return Selection.UNRECOGNIZED

        // CodexAstraUlt-2: Check an existing main configuration even in marked
        // folders so a failed read cannot make initialization replace it with defaults.
        val config = root["config"]
        var hasConfig = false
        if (config != null) {
            if (config.kind != Kind.DIRECTORY) return Selection.UNRECOGNIZED
            val children = index(listOf("config")) ?: return Selection.UNREADABLE
            val ini = children["config.ini"]
            if (ini != null) {
                if (ini.kind != Kind.FILE) return Selection.UNRECOGNIZED
                if (!reader.readableNonEmptyFile(listOf("config", "config.ini"))) {
                    return Selection.UNREADABLE
                }
                hasConfig = true
            }
        }
        if (marker != null || hasConfig) return Selection.EXISTING

        // CodexAstraUlt-2: Save-only emulator backups may lack config.ini. Use
        // specific layout evidence rather than accepting a nonempty ROM folder.
        if (root["sdmc"]?.kind == Kind.DIRECTORY) {
            val sdmc = index(listOf("sdmc")) ?: return Selection.UNREADABLE
            if (sdmc["Nintendo 3DS"]?.kind == Kind.DIRECTORY) return Selection.EXISTING
        }
        if (root["nand"]?.kind == Kind.DIRECTORY &&
            root["sysdata"]?.kind == Kind.DIRECTORY
        ) {
            return Selection.EXISTING
        }
        return Selection.UNRECOGNIZED
    }

    fun action(
        selection: Selection,
        existingConfirmed: Boolean,
        moveRequested: Boolean,
        hasPrevious: Boolean
    ): Action = when (selection) {
        // CodexAstraUlt-2: Even a stale checked move box cannot overwrite an
        // existing destination; changing contents requires a fresh confirmation.
        Selection.EXISTING -> if (existingConfirmed) Action.INITIALIZE else Action.CONFIRM_EXISTING
        Selection.EMPTY -> when {
            existingConfirmed -> Action.REJECT
            moveRequested && hasPrevious -> Action.COPY_TO_EMPTY
            else -> Action.INITIALIZE
        }
        Selection.UNRECOGNIZED, Selection.UNREADABLE -> Action.REJECT
    }
}
