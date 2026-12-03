// Copyright 2026 Uberhar contributors
// Licensed under GPLv2 or any later version. Refer to license.txt.

package org.citra.citra_emu.utils

import org.citra.citra_emu.utils.UberharDataDirectoryPolicy.Action
import org.citra.citra_emu.utils.UberharDataDirectoryPolicy.Entry
import org.citra.citra_emu.utils.UberharDataDirectoryPolicy.Kind
import org.citra.citra_emu.utils.UberharDataDirectoryPolicy.Selection
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Test

// CodexAstraUlt-2: Exercise reinstall recovery and copy safety without Android,
// a device, or a writable handle to the owner's settings and saves.
class UberharDataDirectoryPolicyTest {
    private class Folder(root: List<Entry> = emptyList()) : UberharDataDirectoryPolicy.Reader {
        val directories = mutableMapOf("" to root)
        val files = mutableMapOf<String, ByteArray>()
        val unreadableFiles = mutableSetOf<String>()

        override fun entries(path: List<String>): List<Entry>? =
            directories[path.joinToString("/")]

        override fun readableNonEmptyFile(path: List<String>): Boolean {
            val name = path.joinToString("/")
            return name !in unreadableFiles && files[name]?.isNotEmpty() == true
        }
    }

    private fun directory(name: String) = Entry(name, Kind.DIRECTORY)
    private fun file(name: String) = Entry(name, Kind.FILE)
    private fun inspect(folder: Folder) = UberharDataDirectoryPolicy.inspect(folder)

    private fun legacyFolder(marked: Boolean = false): Folder = Folder(
        listOf(directory("config"), directory("sdmc")) +
            if (marked) listOf(file(UberharDataDirectoryPolicy.MARKER)) else emptyList()
    ).apply {
        directories["config"] = listOf(file("config.ini"))
        files["config/config.ini"] = "[Renderer]\nresolution_factor=4\n".toByteArray()
    }

    @Test
    fun legacyConfigurationIsRecognizedWithoutMarker() {
        val folder = legacyFolder()
        assertEquals(Selection.EXISTING, inspect(folder))
        assertFalse(folder.directories.getValue("").any {
            it.name == UberharDataDirectoryPolicy.MARKER
        })
    }

    @Test
    fun recognitionPreservesGlobalTitleAndSaveContents() {
        val folder = legacyFolder().apply {
            // CodexAstraUlt-2: Title overrides live beside config in GameSettings.
            directories[""] = directories.getValue("") + directory("GameSettings")
            directories["GameSettings"] = listOf(file("0004000000055D00.ini"))
            files["GameSettings/0004000000055D00.ini"] =
                "[Renderer]\nresolution_factor=2\n".toByteArray()
            files["sdmc/save.bin"] = byteArrayOf(0, 1, 127, -128, -1)
        }
        val directorySnapshot = folder.directories.mapValues { it.value.toList() }
        val fileSnapshot = folder.files.mapValues { it.value.copyOf() }

        assertEquals(Selection.EXISTING, inspect(folder))

        assertEquals(directorySnapshot, folder.directories)
        assertEquals(fileSnapshot.keys, folder.files.keys)
        fileSnapshot.forEach { (name, bytes) -> assertArrayEquals(bytes, folder.files[name]) }
    }

    @Test
    fun existingMarkerStillIdentifiesUberharData() {
        assertEquals(
            Selection.EXISTING,
            inspect(Folder(listOf(file(UberharDataDirectoryPolicy.MARKER), directory("log"))))
        )
    }

    @Test
    fun markerCannotBypassUnreadableOrEmptyExistingConfiguration() {
        val empty = legacyFolder(marked = true).apply {
            files["config/config.ini"] = byteArrayOf()
        }
        val unreadable = legacyFolder(marked = true).apply {
            unreadableFiles.add("config/config.ini")
        }
        assertEquals(Selection.UNREADABLE, inspect(empty))
        assertEquals(Selection.UNREADABLE, inspect(unreadable))
    }

    @Test
    fun emptyOrUnreadableUnmarkedConfigurationFailsSafely() {
        val empty = legacyFolder().apply { files["config/config.ini"] = byteArrayOf() }
        val unreadable = legacyFolder().apply { unreadableFiles.add("config/config.ini") }
        assertEquals(Selection.UNREADABLE, inspect(empty))
        assertEquals(Selection.UNREADABLE, inspect(unreadable))
    }

    @Test
    fun sdmcSaveBackupIsRecognizedWithoutConfiguration() {
        val folder = Folder(listOf(directory("sdmc"))).apply {
            directories["sdmc"] = listOf(directory("Nintendo 3DS"))
        }
        assertEquals(Selection.EXISTING, inspect(folder))
    }

    @Test
    fun pairedNandAndSystemDataIdentifyEmulatorBackup() {
        assertEquals(
            Selection.EXISTING,
            inspect(Folder(listOf(directory("nand"), directory("sysdata"))))
        )
        assertEquals(Selection.UNRECOGNIZED, inspect(Folder(listOf(directory("nand")))))
        assertEquals(Selection.UNRECOGNIZED, inspect(Folder(listOf(directory("sysdata")))))
    }

    @Test
    fun romFolderAndGenericConfigFolderAreNotAccepted() {
        assertEquals(
            Selection.UNRECOGNIZED,
            inspect(Folder(listOf(file("Luigis Mansion.3ds"), directory("games"))))
        )
        val folder = Folder(listOf(directory("config"), directory("sdmc"))).apply {
            directories["config"] = listOf(file("unrelated.ini"))
            directories["sdmc"] = emptyList()
        }
        assertEquals(Selection.UNRECOGNIZED, inspect(folder))
    }

    @Test
    fun expectedNamesWithWrongTypesDoNotIdentifyData() {
        assertEquals(
            Selection.UNRECOGNIZED,
            inspect(Folder(listOf(directory(UberharDataDirectoryPolicy.MARKER))))
        )
        assertEquals(Selection.UNRECOGNIZED, inspect(Folder(listOf(file("config")))))
        val folder = Folder(listOf(directory("config"))).apply {
            directories["config"] = listOf(directory("config.ini"))
        }
        assertEquals(Selection.UNRECOGNIZED, inspect(folder))
        assertEquals(
            Selection.UNRECOGNIZED,
            inspect(Folder(listOf(file("nand"), directory("sysdata"))))
        )
    }

    @Test
    fun failedListingsNeverBecomeEmptyFolders() {
        assertEquals(Selection.UNREADABLE, inspect(Folder().apply { directories.clear() }))
        assertEquals(Selection.UNREADABLE, inspect(Folder(listOf(directory("config")))))
        assertEquals(Selection.UNREADABLE, inspect(Folder(listOf(directory("sdmc")))))
        assertEquals(Selection.EMPTY, inspect(Folder()))
    }

    @Test
    fun duplicateProviderNamesAreRejectedBeforeReadingAmbiguousData() {
        assertEquals(
            Selection.UNREADABLE,
            inspect(Folder(listOf(directory("config"), file("config"))))
        )
        val folder = legacyFolder().apply {
            directories["config"] = listOf(file("config.ini"), file("config.ini"))
        }
        assertEquals(Selection.UNREADABLE, inspect(folder))
    }

    @Test
    fun checkedMoveCannotOverwriteConfirmedExistingDestination() {
        for (moveRequested in listOf(false, true)) {
            for (hasPrevious in listOf(false, true)) {
                assertEquals(
                    Action.INITIALIZE,
                    UberharDataDirectoryPolicy.action(
                        Selection.EXISTING, true, moveRequested, hasPrevious
                    )
                )
            }
        }
    }

    @Test
    fun newlyPopulatedDestinationAlwaysRequiresExistingDataConfirmation() {
        for (moveRequested in listOf(false, true)) {
            for (hasPrevious in listOf(false, true)) {
                assertEquals(
                    Action.CONFIRM_EXISTING,
                    UberharDataDirectoryPolicy.action(
                        Selection.EXISTING, false, moveRequested, hasPrevious
                    )
                )
            }
        }
    }

    @Test
    fun onlyEmptyDestinationWithExplicitMoveAndPreviousFolderCanCopy() {
        assertEquals(
            Action.COPY_TO_EMPTY,
            UberharDataDirectoryPolicy.action(Selection.EMPTY, false, true, true)
        )
        assertEquals(
            Action.INITIALIZE,
            UberharDataDirectoryPolicy.action(Selection.EMPTY, false, false, true)
        )
        assertEquals(
            Action.INITIALIZE,
            UberharDataDirectoryPolicy.action(Selection.EMPTY, false, true, false)
        )
        assertEquals(
            Action.INITIALIZE,
            UberharDataDirectoryPolicy.action(Selection.EMPTY, false, false, false)
        )
    }

    @Test
    fun disappearingExistingDataCannotInitializeDefaultsOrCopy() {
        for (moveRequested in listOf(false, true)) {
            for (hasPrevious in listOf(false, true)) {
                assertEquals(
                    Action.REJECT,
                    UberharDataDirectoryPolicy.action(
                        Selection.EMPTY, true, moveRequested, hasPrevious
                    )
                )
            }
        }
    }

    @Test
    fun invalidOrUnreadableDestinationCannotProceedRegardlessOfConfirmation() {
        for (selection in listOf(Selection.UNRECOGNIZED, Selection.UNREADABLE)) {
            for (existingConfirmed in listOf(false, true)) {
                for (moveRequested in listOf(false, true)) {
                    for (hasPrevious in listOf(false, true)) {
                        assertEquals(
                            Action.REJECT,
                            UberharDataDirectoryPolicy.action(
                                selection, existingConfirmed, moveRequested, hasPrevious
                            )
                        )
                    }
                }
            }
        }
    }
}
