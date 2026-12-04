// Copyright 2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

package org.citra.citra_emu.features.updatechecker

import kotlinx.serialization.SerializationException
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.longOrNull

// CodexAstraUlt-2: Only completed releases carrying this app's main ARM64 APK
// can notify its users; the repository also publishes incompatible experiments.
object UberharReleasePolicy {
    data class Update(val version: String, val pageUrl: String)

    private const val REPOSITORY_URL = "https://github.com/RegiRex/uberhar"
    private val versionPattern =
        Regex("(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)(?:-([a-z]))?")

    // CodexAstraUlt-2: Compare release/beta/alpha numerically, without subtraction
    // overflow or treating 0.1.9 as newer than 0.1.10. Unknown builds fail closed.
    // CodexAstraUlt-2: Maintenance letters follow their base build and precede
    // the next numeric version: 0.1.59 < 0.1.59-a < 0.1.60.
    private data class Version(
        val release: Int,
        val beta: Int,
        val alpha: Int,
        val revision: Int
    ) :
        Comparable<Version> {
        override fun compareTo(other: Version): Int =
            compareValuesBy(
                this, other, Version::release, Version::beta, Version::alpha, Version::revision
            )
    }

    private fun parseVersion(value: String): Version? {
        if (value.length > 32) {
            return null
        }
        val parts = versionPattern.matchEntire(value)?.groupValues ?: return null
        return Version(
            parts[1].toIntOrNull() ?: return null,
            parts[2].toIntOrNull() ?: return null,
            parts[3].toIntOrNull() ?: return null,
            parts[4].firstOrNull()?.let { it - 'a' + 1 } ?: 0
        )
    }

    // CodexAstraUlt-2: The notification dialog must accept the same maintenance
    // versions as release selection, including when Android restores its arguments.
    fun isValidVersion(value: String): Boolean = parseVersion(value) != null

    // CodexAstraUlt-2: Treat JSON types strictly; malformed individual releases
    // are skipped while malformed documents cannot produce an update prompt.
    private fun JsonObject.string(name: String): String? {
        val value = this[name] as? JsonPrimitive ?: return null
        return value.content.takeIf { value.isString }
    }

    private fun JsonObject.boolean(name: String): Boolean? {
        val value = this[name] as? JsonPrimitive ?: return null
        return value.booleanOrNull.takeUnless { value.isString }
    }

    private fun JsonObject.positiveSize(): Boolean {
        val value = this["size"] as? JsonPrimitive ?: return false
        return !value.isString && (value.longOrNull ?: 0L) > 0L
    }

    fun select(releasesJson: String, currentVersion: String): Update? {
        var newestVersion = parseVersion(currentVersion) ?: return null
        val releases = try {
            Json.parseToJsonElement(releasesJson) as? JsonArray ?: return null
        } catch (_: SerializationException) {
            return null
        }
        var update: Update? = null

        for (element in releases) {
            val release = element as? JsonObject ?: continue
            val tag = release.string("tag_name") ?: continue
            val version = parseVersion(tag) ?: continue
            if (version <= newestVersion || release.boolean("draft") != false ||
                release.string("published_at").isNullOrBlank()
            ) {
                continue
            }

            // CodexAstraUlt-2: Prereleases include Uberhar alphas. Require the
            // exact published main APK and use only the canonical release page.
            val pageUrl = "$REPOSITORY_URL/releases/tag/$tag"
            if (release.string("html_url") != pageUrl) {
                continue
            }
            val assetName = "uberhar-$tag-arm64.apk"
            val downloadUrl = "$REPOSITORY_URL/releases/download/$tag/$assetName"
            val assets = release["assets"] as? JsonArray ?: continue
            val hasReadyApk = assets.any { assetElement ->
                val asset = assetElement as? JsonObject
                asset != null && asset.string("name") == assetName &&
                    asset.string("state") == "uploaded" && asset.positiveSize() &&
                    asset.string("browser_download_url") == downloadUrl
            }
            if (hasReadyApk) {
                newestVersion = version
                update = Update(tag, pageUrl)
            }
        }
        return update
    }
}
