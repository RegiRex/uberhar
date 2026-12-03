// Copyright 2026 Uberhar contributors
// Licensed under GPLv2 or any later version. Refer to license.txt.

package org.citra.citra_emu.utils

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import androidx.documentfile.provider.DocumentFile

// CodexAstraUlt-2: SAF listings report failures explicitly; DocumentFile.listFiles
// can collapse provider errors to an empty array and must not authorize a new folder.
object UberharDataDirectory {
    fun inspect(context: Context, path: Uri): UberharDataDirectoryPolicy.Selection = try {
        val root = DocumentFile.fromTreeUri(context, path)
        if (root == null || !root.isDirectory || !root.canRead() || !root.canWrite()) {
            UberharDataDirectoryPolicy.Selection.UNREADABLE
        } else {
            UberharDataDirectoryPolicy.inspect(object : UberharDataDirectoryPolicy.Reader {
                private val documents = mutableMapOf(emptyList<String>() to root.uri)

                override fun entries(path: List<String>): List<UberharDataDirectoryPolicy.Entry>? {
                    val document = documents[path] ?: return null
                    val children = DocumentsContract.buildChildDocumentsUriUsingTree(
                        document,
                        DocumentsContract.getDocumentId(document)
                    )
                    val projection = arrayOf(
                        DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                        DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                        DocumentsContract.Document.COLUMN_MIME_TYPE
                    )
                    return context.contentResolver.query(children, projection, null, null, null)
                        ?.use { cursor ->
                            val entries = mutableListOf<UberharDataDirectoryPolicy.Entry>()
                            while (cursor.moveToNext()) {
                                val id = cursor.getString(0) ?: return null
                                val name = cursor.getString(1) ?: return null
                                val mime = cursor.getString(2)
                                val kind = when (mime) {
                                    DocumentsContract.Document.MIME_TYPE_DIR ->
                                        UberharDataDirectoryPolicy.Kind.DIRECTORY
                                    null, "" -> UberharDataDirectoryPolicy.Kind.OTHER
                                    else -> UberharDataDirectoryPolicy.Kind.FILE
                                }
                                entries.add(UberharDataDirectoryPolicy.Entry(name, kind))
                                documents[path + name] =
                                    DocumentsContract.buildDocumentUriUsingTree(document, id)
                            }
                            // CodexAstraUlt-2: Providers may return a partial or
                            // empty cursor while loading, or attach a read error.
                            // Neither is evidence of an empty destination.
                            if (cursor.extras.getBoolean(DocumentsContract.EXTRA_LOADING, false) ||
                                cursor.extras.containsKey(DocumentsContract.EXTRA_ERROR)
                            ) {
                                return null
                            }
                            entries
                        }
                }

                override fun readableNonEmptyFile(path: List<String>): Boolean {
                    val document = documents[path] ?: return false
                    return context.contentResolver.openInputStream(document)?.use { input ->
                        // CodexAstraUlt-2: Read the complete small INI before adopting;
                        // unreadable, empty or unreasonably large settings fail safely.
                        val buffer = ByteArray(8192)
                        var total = 0L
                        while (true) {
                            val read = input.read(buffer)
                            if (read < 0) break
                            total += read
                            if (total > 8L * 1024 * 1024) return false
                        }
                        total > 0
                    } ?: false
                }
            })
        }
    } catch (_: Exception) {
        UberharDataDirectoryPolicy.Selection.UNREADABLE
    }
}
