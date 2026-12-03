// Copyright 2023-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

package org.citra.citra_emu.utils

import android.content.Intent
import android.net.Uri
import androidx.documentfile.provider.DocumentFile
import androidx.fragment.app.FragmentActivity
import androidx.lifecycle.ViewModelProvider
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import org.citra.citra_emu.BuildConfig
import org.citra.citra_emu.R
import org.citra.citra_emu.fragments.CitraDirectoryDialogFragment
import org.citra.citra_emu.fragments.CopyDirProgressDialogFragment
import org.citra.citra_emu.model.SetupCallback
import org.citra.citra_emu.viewmodel.HomeViewModel

/**
 * Citra directory initialization ui flow controller.
 */
class CitraDirectoryHelper(
    private val fragmentActivity: FragmentActivity,
    private val lostPermission: Boolean
) {
    fun showCitraDirectoryDialog(
        result: Uri,
        callback: SetupCallback? = null,
        buttonState: () -> Unit
    ) {
        // CodexAstraUlt-2: Older Uberhar data may predate the marker. Inspect
        // without writing anything, then explicitly offer to reuse recognizable data.
        val selection = if (BuildConfig.FLAVOR == "uberhar") {
            UberharDataDirectory.inspect(fragmentActivity, result)
        } else {
            null
        }
        if (selection == UberharDataDirectoryPolicy.Selection.UNREADABLE ||
            selection == UberharDataDirectoryPolicy.Selection.UNRECOGNIZED
        ) {
            showSelectionError(selection, buttonState)
            return
        }
        showDirectoryConfirmation(
            result,
            callback,
            selection == UberharDataDirectoryPolicy.Selection.EXISTING,
            buttonState
        )
    }

    // CodexAstraUlt-2: Keep confirmation separate from activation so a folder
    // that changes while the dialog is open is checked again before any writes.
    private fun showDirectoryConfirmation(
        result: Uri,
        callback: SetupCallback?,
        reuseExistingData: Boolean,
        buttonState: () -> Unit
    ) {
        val citraDirectoryDialog = CitraDirectoryDialogFragment.newInstance(
            fragmentActivity,
            result.toString(),
            CitraDirectoryDialogFragment.Listener { moveData: Boolean, path: Uri ->
                val previous = PermissionsHandler.citraDirectory
                // CodexAstraUlt-2: Finish the picker even when selecting its current folder.
                if (path == previous && !lostPermission) {
                    finishSelection(buttonState)
                    return@Listener
                }

                val takeFlags = Intent.FLAG_GRANT_WRITE_URI_PERMISSION or
                    Intent.FLAG_GRANT_READ_URI_PERMISSION
                // CodexAstraUlt-2: A revoked or unsupported persistent grant must
                // leave the currently selected folder and its configuration intact.
                try {
                    fragmentActivity.contentResolver.takePersistableUriPermission(path, takeFlags)
                } catch (_: Exception) {
                    showSelectionError(UberharDataDirectoryPolicy.Selection.UNREADABLE, buttonState)
                    return@Listener
                }

                var copyToEmpty = moveData && previous.toString().isNotEmpty()
                if (BuildConfig.FLAVOR == "uberhar") {
                    val selection = UberharDataDirectory.inspect(fragmentActivity, path)
                    val action = UberharDataDirectoryPolicy.action(
                        selection,
                        reuseExistingData,
                        moveData,
                        previous.toString().isNotEmpty()
                    )
                    when (action) {
                        UberharDataDirectoryPolicy.Action.REJECT -> {
                            showSelectionError(selection, buttonState)
                            return@Listener
                        }
                        UberharDataDirectoryPolicy.Action.CONFIRM_EXISTING -> {
                            showDirectoryConfirmation(path, callback, true, buttonState)
                            return@Listener
                        }
                        UberharDataDirectoryPolicy.Action.INITIALIZE -> copyToEmpty = false
                        UberharDataDirectoryPolicy.Action.COPY_TO_EMPTY -> copyToEmpty = true
                    }

                    // CodexAstraUlt-2: Only genuinely new folders need a marker.
                    // Adopting legacy data never rewrites or adds one, and never copies.
                    if (selection == UberharDataDirectoryPolicy.Selection.EMPTY) {
                        val marked = try {
                            DocumentFile.fromTreeUri(fragmentActivity, path)?.createFile(
                                "text/plain",
                                UberharDataDirectoryPolicy.MARKER
                            ) != null
                        } catch (_: Exception) {
                            false
                        }
                        if (!marked) {
                            showSelectionError(
                                UberharDataDirectoryPolicy.Selection.UNREADABLE,
                                buttonState
                            )
                            return@Listener
                        }
                    }
                }

                if (!copyToEmpty) {
                    // CodexAstraUlt-2: Do not report a successful switch or load
                    // defaults into the UI if directory initialization fails.
                    val initialized = try {
                        initializeCitraDirectory(path)
                        DirectoryInitialization.areCitraDirectoriesReady()
                    } catch (_: Exception) {
                        false
                    }
                    if (!initialized) {
                        runCatching { initializeCitraDirectory(previous) }
                        showSelectionError(
                            UberharDataDirectoryPolicy.Selection.UNREADABLE,
                            buttonState
                        )
                        return@Listener
                    }
                    val viewModel = ViewModelProvider(fragmentActivity)[HomeViewModel::class.java]
                    viewModel.setUserDir(fragmentActivity, path.path.orEmpty())
                    finishSelection(buttonState)
                    return@Listener
                }

                // If user check move data, show copy progress dialog.
                CopyDirProgressDialogFragment.newInstance(
                    fragmentActivity,
                    previous,
                    path,
                    callback
                )
                    ?.show(
                        fragmentActivity.supportFragmentManager,
                        CopyDirProgressDialogFragment.TAG
                    )
            },
            reuseExistingData
        )
        citraDirectoryDialog.show(
            fragmentActivity.supportFragmentManager,
            CitraDirectoryDialogFragment.TAG
        )
    }

    // CodexAstraUlt-2: Failed reads and unrelated populated folders must not
    // fall through to initialization, where a missing configuration creates defaults.
    private fun showSelectionError(
        selection: UberharDataDirectoryPolicy.Selection,
        buttonState: () -> Unit
    ) {
        val message = when (selection) {
            UberharDataDirectoryPolicy.Selection.UNREADABLE -> R.string.uberhar_data_folder_unreadable
            UberharDataDirectoryPolicy.Selection.UNRECOGNIZED ->
                R.string.uberhar_data_folder_unrecognized
            else -> R.string.uberhar_data_folder_changed
        }
        MaterialAlertDialogBuilder(fragmentActivity)
            .setTitle(R.string.invalid_selection)
            .setMessage(message)
            .setPositiveButton(android.R.string.ok, null)
            .show()
        finishSelection(buttonState)
    }

    // CodexAstraUlt-2: Clear picker state before consumers reevaluate setup or updates.
    private fun finishSelection(buttonState: () -> Unit) {
        ViewModelProvider(fragmentActivity)[HomeViewModel::class.java].setPickingUserDir(false)
        buttonState()
    }

    companion object {
        fun initializeCitraDirectory(path: Uri) {
            PermissionsHandler.setCitraDirectory(path.toString())
            DirectoryInitialization.resetCitraDirectoryState()
            DirectoryInitialization.start()
        }
    }
}
