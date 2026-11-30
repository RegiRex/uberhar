// Copyright 2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

package org.citra.citra_emu.features.updatechecker

import java.io.ByteArrayInputStream
import java.io.IOException
import java.io.InputStream
import java.io.SequenceInputStream
import java.net.HttpURLConnection
import java.net.URL
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancel
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

// CodexAstraUlt-2: Inject connections directly into the real suspending checker;
// no global URL handlers, sockets, Android classes or elapsed-time sleeps are used.
class UberharUpdateCheckerTest {
    private val response = """
        [{"tag_name":"0.1.60","draft":false,"prerelease":true,
        "published_at":"2026-11-30T12:00:00Z",
        "html_url":"https://github.com/RegiRex/uberhar/releases/tag/0.1.60",
        "assets":[{"name":"uberhar-0.1.60-arm64.apk","state":"uploaded","size":1234,
        "browser_download_url":"https://github.com/RegiRex/uberhar/releases/download/0.1.60/uberhar-0.1.60-arm64.apk"}]}]
    """.trimIndent().toByteArray(Charsets.UTF_8)

    private class TrackedStream(private val source: InputStream) : InputStream() {
        var closed = false
        var bytesRead = 0L

        override fun read(): Int = source.read().also {
            if (it != -1) bytesRead++
        }

        override fun read(buffer: ByteArray, offset: Int, length: Int): Int =
            source.read(buffer, offset, length).also {
                if (it > 0) bytesRead += it
            }

        override fun close() {
            closed = true
            source.close()
        }
    }

    // CodexAstraUlt-2: Generate oversized streams lazily so a bounds regression
    // is exercised without allocating an oversized fixture or contacting a host.
    private class RepeatedStream(private var remaining: Int, private val value: Int) : InputStream() {
        override fun read(): Int {
            if (remaining == 0) return -1
            remaining--
            return value
        }

        override fun read(buffer: ByteArray, offset: Int, length: Int): Int {
            if (remaining == 0) return -1
            val count = minOf(remaining, length)
            buffer.fill(value.toByte(), offset, offset + count)
            remaining -= count
            return count
        }
    }

    private class Connection(
        val body: TrackedStream,
        private val status: Int = HTTP_OK,
        private val declaredLength: Long = -1L,
        private val responseFailure: IOException? = null
    ) : HttpURLConnection(URL("https://unused.invalid/")) {
        var openedUrl: URL? = null
        var disconnects = 0
        var inputRequests = 0

        override fun connect() = Unit
        override fun usingProxy(): Boolean = false
        override fun disconnect() {
            disconnects++
        }

        override fun getResponseCode(): Int {
            responseFailure?.let { throw it }
            return status
        }

        override fun getContentLengthLong(): Long = declaredLength

        override fun getInputStream(): InputStream {
            inputRequests++
            return body
        }
    }

    private fun check(connection: Connection): UberharReleasePolicy.Update? = runBlocking {
        UberharUpdateChecker.findUpdate("0.1.59") {
            connection.openedUrl = it
            connection
        }
    }

    @Test
    fun successfulRequestConfiguresPublicApiAndClosesItsResources() {
        val connection = Connection(TrackedStream(ByteArrayInputStream(response)))
        assertEquals("0.1.60", check(connection)?.version)
        assertEquals(
            "https://api.github.com/repos/RegiRex/uberhar/releases?per_page=100",
            connection.openedUrl.toString()
        )
        assertEquals("GET", connection.requestMethod)
        assertEquals(5000, connection.connectTimeout)
        assertEquals(5000, connection.readTimeout)
        assertFalse(connection.instanceFollowRedirects)
        assertEquals("application/vnd.github+json", connection.getRequestProperty("Accept"))
        assertEquals("2022-11-28", connection.getRequestProperty("X-GitHub-Api-Version"))
        assertEquals("Uberhar/0.1.59", connection.getRequestProperty("User-Agent"))
        assertNull(connection.getRequestProperty("Authorization"))
        assertTrue(connection.body.closed)
        assertEquals(1, connection.disconnects)
    }

    @Test
    fun redirectsRateLimitsAndServerFailuresNeverReadAnUpdateBody() {
        for (status in listOf(302, 404, 429, 500)) {
            val connection = Connection(TrackedStream(ByteArrayInputStream(response)), status)
            assertNull(check(connection))
            assertEquals(0, connection.inputRequests)
            assertEquals(1, connection.disconnects)
        }
    }

    @Test
    fun emptyAndMalformedBodiesReturnNoUpdateAndClose() {
        for (body in listOf("", "{broken", "null")) {
            val connection = Connection(TrackedStream(ByteArrayInputStream(body.toByteArray())))
            assertNull(check(connection))
            assertTrue(connection.body.closed)
            assertEquals(1, connection.disconnects)
        }
    }

    @Test
    fun offlineFailureBeforeConnectionExistsReturnsNoUpdate() = runBlocking {
        assertNull(
            UberharUpdateChecker.findUpdate("0.1.59") {
                throw IOException("offline fixture")
            }
        )
    }

    @Test
    fun responseFailureDisconnectsTheCreatedConnection() {
        val connection = Connection(
            TrackedStream(ByteArrayInputStream(response)),
            responseFailure = IOException("offline fixture")
        )
        assertNull(check(connection))
        assertEquals(0, connection.inputRequests)
        assertEquals(1, connection.disconnects)
    }

    @Test
    fun readFailureClosesStreamAndDisconnects() {
        val source = object : InputStream() {
            override fun read(): Int = throw IOException("read failure fixture")
        }
        val connection = Connection(TrackedStream(source))
        assertNull(check(connection))
        assertTrue(connection.body.closed)
        assertEquals(1, connection.disconnects)
    }

    @Test
    fun oversizedDeclaredLengthIsRejectedWithoutReading() {
        val connection = Connection(
            TrackedStream(ByteArrayInputStream(response)),
            declaredLength = MAX_RESPONSE_BYTES + 1L
        )
        assertNull(check(connection))
        assertEquals(0, connection.inputRequests)
        assertEquals(0L, connection.body.bytesRead)
        assertEquals(1, connection.disconnects)
    }

    @Test
    fun oversizedStreamingBodyIsRejectedWithBoundedReads() {
        val connection = Connection(TrackedStream(RepeatedStream(MAX_RESPONSE_BYTES * 2, 32)))
        assertNull(check(connection))
        assertTrue(connection.body.bytesRead > MAX_RESPONSE_BYTES)
        assertTrue(connection.body.bytesRead <= MAX_RESPONSE_BYTES + 8192L)
        assertTrue(connection.body.closed)
        assertEquals(1, connection.disconnects)
    }

    @Test
    fun validBodyAtTheLimitRemainsEligible() {
        val source = SequenceInputStream(
            ByteArrayInputStream(response),
            RepeatedStream(MAX_RESPONSE_BYTES - response.size, 32)
        )
        val connection = Connection(TrackedStream(source), declaredLength = MAX_RESPONSE_BYTES.toLong())
        assertEquals("0.1.60", check(connection)?.version)
        assertEquals(MAX_RESPONSE_BYTES.toLong(), connection.body.bytesRead)
        assertTrue(connection.body.closed)
        assertEquals(1, connection.disconnects)
    }

    @Test
    fun cancellationIsRethrownInsteadOfBecomingAnOfflineResult() {
        val source = object : InputStream() {
            override fun read(): Int = throw CancellationException("cancel fixture")
        }
        val connection = Connection(TrackedStream(source))
        assertThrows(CancellationException::class.java) { check(connection) }
        assertTrue(connection.body.closed)
        assertEquals(1, connection.disconnects)
    }

    @Test
    fun coroutineCancellationDuringReadStillClosesAndDisconnects() {
        lateinit var connection: Connection
        assertThrows(CancellationException::class.java) {
            runBlocking {
                val owner = coroutineContext[Job]!!
                val source = object : InputStream() {
                    override fun read(): Int {
                        owner.cancel("cancel during read fixture")
                        return -1
                    }
                }
                connection = Connection(TrackedStream(source))
                UberharUpdateChecker.findUpdate("0.1.59") { connection }
            }
        }
        assertTrue(connection.body.closed)
        assertEquals(1, connection.disconnects)
    }

    companion object {
        private const val MAX_RESPONSE_BYTES = 2 * 1024 * 1024
    }
}
