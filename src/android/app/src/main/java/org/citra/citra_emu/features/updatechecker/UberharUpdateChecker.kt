// Copyright 2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

package org.citra.citra_emu.features.updatechecker

import java.io.ByteArrayOutputStream
import java.net.HttpURLConnection
import java.net.URL
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext

// CodexAstraUlt-2: Main Uberhar releases include alphas; only the release policy
// can turn this bounded, unauthenticated metadata request into an update offer.
object UberharUpdateChecker {
    private const val RELEASES_URL =
        "https://api.github.com/repos/RegiRex/uberhar/releases?per_page=100"
    private const val MAX_RESPONSE_BYTES = 2 * 1024 * 1024
    private const val NETWORK_TIMEOUT_MS = 5000
    private val requestBudgetNanos = TimeUnit.SECONDS.toNanos(15)

    // CodexAstraUlt-2: The internal connection seam lets offline regressions
    // exercise actual response bounds and cleanup without contacting GitHub.
    internal suspend fun findUpdate(
        currentVersion: String,
        openConnection: (URL) -> HttpURLConnection = {
            it.openConnection() as HttpURLConnection
        }
    ): UberharReleasePolicy.Update? =
        withContext(Dispatchers.IO) {
            // CodexAstraUlt-2: This never blocks the launcher thread. Failures
            // stay quiet; the foreground-only schedule bounds later retries.
            var connection: HttpURLConnection? = null
            try {
                val deadline = System.nanoTime() + requestBudgetNanos
                currentCoroutineContext().ensureActive()
                connection = openConnection(URL(RELEASES_URL))
                connection.requestMethod = "GET"
                connection.instanceFollowRedirects = false
                connection.connectTimeout = NETWORK_TIMEOUT_MS
                connection.readTimeout = NETWORK_TIMEOUT_MS
                connection.setRequestProperty("Accept", "application/vnd.github+json")
                connection.setRequestProperty("X-GitHub-Api-Version", "2022-11-28")
                connection.setRequestProperty("User-Agent", "Uberhar/$currentVersion")
                if (connection.responseCode != HttpURLConnection.HTTP_OK ||
                    connection.contentLengthLong > MAX_RESPONSE_BYTES
                ) {
                    return@withContext null
                }

                // CodexAstraUlt-2: Bound bytes and elapsed reads even when a
                // server omits Content-Length or slowly streams a large body.
                val body = ByteArrayOutputStream()
                connection.inputStream.use { input ->
                    val buffer = ByteArray(8192)
                    while (true) {
                        currentCoroutineContext().ensureActive()
                        if (System.nanoTime() >= deadline) return@withContext null
                        val count = input.read(buffer)
                        if (count == -1) break
                        if (body.size() + count > MAX_RESPONSE_BYTES) return@withContext null
                        body.write(buffer, 0, count)
                    }
                }
                currentCoroutineContext().ensureActive()
                UberharReleasePolicy.select(body.toString(Charsets.UTF_8.name()), currentVersion)
            } catch (cancelled: CancellationException) {
                throw cancelled
            } catch (_: Exception) {
                null
            } finally {
                connection?.disconnect()
            }
        }
}
