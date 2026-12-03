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
        val citraDirectoryDialog = CitraDirectoryDialogFragment.newInstance(
            fragmentActivity,
            result.toString(),
            CitraDirectoryDialogFragment.Listener { moveData: Boolean, path: Uri ->
                val previous = PermissionsHandler.citraDirectory
                // Do noting if user select the previous path.
                if (path == previous && !lostPermission) {
                    return@Listener
                }

                val takeFlags = Intent.FLAG_GRANT_WRITE_URI_PERMISSION or
                    Intent.FLAG_GRANT_READ_URI_PERMISSION
                fragmentActivity.contentResolver.takePersistableUriPermission(
                    path,
                    takeFlags
                )
                // FableAi: Applies the chosen folder. Runs on the UI thread, either directly
                // or after the user confirms the shared-folder warning below.
                val applyFolder = {
                    if (!moveData || previous.toString().isEmpty()) {
                        initializeCitraDirectory(path)
                        buttonState()
                        val viewModel =
                            ViewModelProvider(fragmentActivity)[HomeViewModel::class.java]
                        viewModel.setUserDir(fragmentActivity, path.path!!)
                        viewModel.setPickingUserDir(false)
                    } else {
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
                    }
                }
                // FableAi: A folder that already holds data (for example an Azahar or
                // older Uberhar user folder) used to be refused outright, which made
                // existing saves unusable. It is now allowed after one confirmation that
                // explains the risk of two emulators sharing a folder. An empty folder,
                // or one Uberhar has already marked with uberhar-data.txt, needs no prompt.
                val directory = DocumentFile.fromTreeUri(fragmentActivity, path)
                val marked = directory?.findFile("uberhar-data.txt") != null
                val isEmpty = directory?.listFiles()?.isEmpty() == true
                if (path == previous || directory == null || marked || isEmpty) {
                    if (directory != null && !marked) {
                        directory.createFile("text/plain", "uberhar-data.txt")
                    }
                    applyFolder()
                    return@Listener
                }
                MaterialAlertDialogBuilder(fragmentActivity)
                    .setTitle(R.string.uberhar_separate_folder_title)
                    .setMessage(R.string.uberhar_separate_folder_description)
                    .setPositiveButton(R.string.uberhar_separate_folder_use) { _, _ ->
                        directory.createFile("text/plain", "uberhar-data.txt")
                        applyFolder()
                    }
                    .setNegativeButton(android.R.string.cancel) { _, _ ->
                        // Give back the access taken above; Android limits how many
                        // persisted grants an app may hold.
                        runCatching {
                            fragmentActivity.contentResolver
                                .releasePersistableUriPermission(path, takeFlags)
                        }
                        ViewModelProvider(fragmentActivity)[HomeViewModel::class.java]
                            .setPickingUserDir(false)
                        buttonState()
                    }
                    .setCancelable(false)
                    .show()
            }
        )
        citraDirectoryDialog.show(
            fragmentActivity.supportFragmentManager,
            CitraDirectoryDialogFragment.TAG
        )
    }

    companion object {
        fun initializeCitraDirectory(path: Uri) {
            PermissionsHandler.setCitraDirectory(path.toString())
            DirectoryInitialization.resetCitraDirectoryState()
            DirectoryInitialization.start()
        }
    }
}
