// Copyright 2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

package org.citra.citra_emu.features.updatechecker

import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonElement
import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

// CodexAstraUlt-2: Exercise publication and variant boundaries with GitHub-like
// fixtures, independently of Android UI, live network access or signing secrets.
class UberharReleasePolicyTest {
    private fun release(
        tag: String = "0.1.60",
        draft: Boolean = false,
        prerelease: Boolean = true,
        assetName: String = "uberhar-$tag-arm64.apk",
        state: String = "uploaded",
        size: Long = 1234,
        repository: String = "RegiRex/uberhar"
    ): JsonObject = buildJsonObject {
        put("tag_name", tag)
        put("draft", draft)
        put("prerelease", prerelease)
        put("published_at", "2026-11-30T12:00:00Z")
        put("html_url", "https://github.com/$repository/releases/tag/$tag")
        put(
            "assets",
            JsonArray(
                listOf(
                    buildJsonObject {
                        put("name", assetName)
                        put("state", state)
                        put("size", size)
                        put(
                            "browser_download_url",
                            "https://github.com/$repository/releases/download/$tag/$assetName"
                        )
                    }
                )
            )
        )
    }

    private fun select(vararg releases: JsonElement, current: String = "0.1.59") =
        UberharReleasePolicy.select(JsonArray(releases.toList()).toString(), current)

    private fun JsonObject.replace(name: String, value: JsonElement): JsonObject =
        JsonObject(toMutableMap().apply { put(name, value) })

    @Test
    fun alphaPrereleaseOffersExactReleasePage() {
        assertEquals(
            UberharReleasePolicy.Update(
                "0.1.60",
                "https://github.com/RegiRex/uberhar/releases/tag/0.1.60"
            ),
            select(release())
        )
    }

    @Test
    fun numericVersionOrderingIgnoresReleaseArrayOrder() {
        assertEquals(
            "0.1.100",
            select(release("0.1.10"), release("0.1.100"), release("0.1.9"), current = "0.1.8")
                ?.version
        )
        assertEquals("1.0.0", select(release("0.99.999"), release("1.0.0"))?.version)
        assertEquals("0.2.0", select(release("0.1.999"), release("0.2.0"))?.version)
    }

    @Test
    fun equalAndOlderVersionsNeverPrompt() {
        assertNull(select(release("0.1.59"), release("0.1.58")))
        assertNull(select(release("0.1.9"), current = "0.1.10"))
    }

    // CodexAstraUlt-2: Maintenance builds are newer than their numeric base,
    // but cannot outrank a later numeric release or repeat the installed revision.
    @Test
    fun maintenanceRevisionsPreserveNumericVersionOrdering() {
        assertEquals("0.1.59-a", select(release("0.1.59-a"))?.version)
        assertEquals(
            "0.1.59-b",
            select(release("0.1.59-a"), release("0.1.59-b"), current = "0.1.59-a")?.version
        )
        assertEquals(
            "0.1.60",
            select(release("0.1.59-z"), release("0.1.60"), current = "0.1.59-a")?.version
        )
        assertEquals("0.2.0-a", select(release("0.2.0-a"), current = "0.2.0")?.version)
        assertNull(select(release("0.1.59"), release("0.1.59-a"), current = "0.1.59-a"))
        assertNull(select(release("0.1.59-z"), current = "0.1.60"))
    }

    // CodexAstraUlt-2: The same guard used by notification creation and restored
    // browser intents must accept selected revisions and reject unsafe arguments.
    @Test
    fun notificationGuardAcceptsSelectedRevisionsAndRejectsMalformedArguments() {
        for (version in listOf("0.1.59-a", "0.1.59-z", "0.1.60")) {
            val offered = select(release(version))!!
            assertTrue(UberharReleasePolicy.isValidVersion(offered.version))
        }
        for (version in listOf("0.1.59-A", "0.1.59-aa", "0.1.59-a/../other", "0.1.59-a?x=1",
            "0.1.59-a#other", "00.1.59", "0.1.2147483648", "", " 0.1.59-a")) {
            assertFalse(UberharReleasePolicy.isValidVersion(version))
        }
    }

    @Test
    fun maintenanceRevisionRequiresItsOwnExactUploadedApk() {
        assertNull(select(release("0.1.59-a", assetName = "uberhar-0.1.59-arm64.apk")))
        assertEquals(
            "https://github.com/RegiRex/uberhar/releases/tag/0.1.59-a",
            select(release("0.1.59-a"))?.pageUrl
        )
    }

    @Test
    fun ordinaryStableReleaseAlsoQualifies() {
        assertEquals("0.2.0", select(release("0.2.0", prerelease = false))?.version)
    }

    @Test
    fun draftsAndUnpublishedRecordsDoNotPrompt() {
        assertNull(select(release(draft = true)))
        assertNull(select(release().replace("published_at", JsonNull)))
        assertNull(select(release().replace("published_at", JsonPrimitive(" "))))
        assertNull(select(release().replace("draft", JsonPrimitive("false"))))
        assertNull(select(JsonObject(release().filterKeys { it != "draft" })))
    }

    @Test
    fun mainApkMustBeUploadedAndNonempty() {
        assertNull(select(release(state = "starter")))
        assertNull(select(release(size = 0)))
        assertNull(select(release(size = -1)))
        assertNull(select(release().replace("assets", JsonArray(emptyList()))))
        assertNull(select(release().replace("assets", JsonNull)))
        val normal = release()
        val asset = (normal["assets"] as JsonArray)[0] as JsonObject
        val quotedSize = asset.replace("size", JsonPrimitive("1234"))
        assertNull(select(normal.replace("assets", JsonArray(listOf(quotedSize)))))
    }

    @Test
    fun experimentalTagsAndDifferentPackageAssetsAreExcluded() {
        assertNull(select(release("0.1.60-precompiled")))
        assertNull(select(release("0.1.60-cpu-only-comparison")))
        assertNull(select(release(assetName = "uberhar-precompiled-0.1.60-arm64.apk")))
        assertNull(select(release(assetName = "uberhar-0.1.60-cpu-only-comparison-arm64.apk")))
        assertNull(select(release(assetName = "uberhar-0.1.60-arm64.apk.sha256")))
    }

    @Test
    fun foreignAndNoncanonicalLinksAreExcluded() {
        assertNull(select(release(repository = "someone/uberhar")))
        assertNull(
            select(release().replace("html_url", JsonPrimitive("https://github.com.evil.invalid/")))
        )
        val normal = release()
        val asset = (normal["assets"] as JsonArray)[0] as JsonObject
        val foreignAsset = asset.replace(
            "browser_download_url",
            JsonPrimitive("https://github.com/RegiRex/other/releases/download/0.1.60/file.apk")
        )
        assertNull(select(normal.replace("assets", JsonArray(listOf(foreignAsset)))))
    }

    @Test
    fun invalidVersionFormsAndOverflowFailClosed() {
        val invalidVersions = listOf(
            "", "0.1", "0.1.60-r1", "v0.1.60", "0.01.60", "-1.0.0",
            "0.1.2147483648", "9".repeat(100), "0.1.60-A", "0.1.60-aa",
            "0.1.60-", "0.1.60-a-extra", "0.1.2147483648-a"
        )
        for (version in invalidVersions) {
            assertNull(version, select(release(version)))
            assertNull(version, select(release(), current = version))
        }
    }

    @Test
    fun malformedDocumentsFailClosedAndBadEntriesDoNotHideValidRelease() {
        for (document in listOf("", "not json", "{", "{}", "null", "[{}]")) {
            assertNull(document, UberharReleasePolicy.select(document, "0.1.59"))
        }
        val badTag = release().replace("tag_name", JsonPrimitive(61))
        assertEquals("0.1.60", select(JsonNull, JsonPrimitive(7), badTag, release())?.version)
    }

    @Test
    fun aNewerIncompleteReleaseDoesNotHideTheNewestInstallableRelease() {
        assertEquals(
            "0.1.61",
            select(release("0.1.62", draft = true), release("0.1.61"), release())?.version
        )
    }
}
