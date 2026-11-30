// Copyright 2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

package org.citra.citra_emu.fragments

import android.app.Dialog
import android.content.ActivityNotFoundException
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.widget.Toast
import androidx.fragment.app.DialogFragment
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import org.citra.citra_emu.R

// CodexAstraUlt-2: Bundle arguments survive Android recreation. A browser handoff
// uses the exact validated release; downloading/installing remains owner controlled.
class UberharUpdateNotificationFragment : DialogFragment() {
    val offeredVersion: String get() = arguments?.getString(ARG_VERSION).orEmpty()

    override fun onCreateDialog(savedInstanceState: Bundle?): Dialog {
        val version = requireArguments().getString(ARG_VERSION).orEmpty()
        val releasePage = "https://github.com/RegiRex/uberhar/releases/tag/$version"
        return MaterialAlertDialogBuilder(requireContext())
            .setTitle(R.string.uberhar_update_available)
            .setMessage(getString(R.string.uberhar_update_available_description, version))
            .setPositiveButton(R.string.uberhar_download_update) { _, _ ->
                // CodexAstraUlt-2: Revalidate restored arguments before a browser
                // intent and tolerate stripped-down Android without a URL handler.
                if (VERSION_PATTERN.matches(version)) {
                    try {
                        startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(releasePage)))
                    } catch (_: ActivityNotFoundException) {
                        showBrowserUnavailable()
                    } catch (_: SecurityException) {
                        showBrowserUnavailable()
                    }
                }
            }
            .setNegativeButton(R.string.uberhar_update_later, null)
            .create()
    }

    private fun showBrowserUnavailable() {
        Toast.makeText(
            requireContext(),
            R.string.uberhar_update_browser_unavailable,
            Toast.LENGTH_LONG
        ).show()
    }

    companion object {
        const val TAG = "UberharUpdateNotificationFragment"
        private const val ARG_VERSION = "version"
        private val VERSION_PATTERN =
            Regex("(?:0|[1-9][0-9]*)\\.(?:0|[1-9][0-9]*)\\.(?:0|[1-9][0-9]*)")

        // CodexAstraUlt-2: Only numeric release tags enter this dialog; no server
        // supplied URL is persisted or accepted by the external intent.
        fun newInstance(version: String): UberharUpdateNotificationFragment {
            require(VERSION_PATTERN.matches(version))
            return UberharUpdateNotificationFragment().apply {
                arguments = Bundle().apply { putString(ARG_VERSION, version) }
            }
        }
    }
}
