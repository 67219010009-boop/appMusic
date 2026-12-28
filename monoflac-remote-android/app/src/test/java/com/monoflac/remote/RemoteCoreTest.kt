package com.monoflac.remote

import com.monoflac.remote.audio.resolvePairingConfig
import com.monoflac.remote.data.*
import com.monoflac.remote.ui.extractTightYPlane
import com.monoflac.remote.ui.springStep
import com.monoflac.remote.ui.syllableProgress
import kotlinx.coroutines.runBlocking
import org.junit.Assert.*
import org.junit.Test
import java.nio.ByteBuffer
import java.util.Locale

class RemoteCoreTest {

    @Test
    fun pairingUriParserHandlesAllThreeRoutesAndToken() {
        val uri = "monoflac://pair?lan=http%3A%2F%2F192.168.1.50%3A8765%2F&ts=http%3A%2F%2F100.88.12.3%3A8765&tunnel=https%3A%2F%2Fabc.trycloudflare.com&token=SecRet12"
        val cfg = PairingUriParser.parse(uri)
        assertNotNull(cfg)
        assertEquals("http://192.168.1.50:8765", cfg!!.lanUrl)
        assertEquals("http://100.88.12.3:8765", cfg.tailscaleUrl)
        assertEquals("https://abc.trycloudflare.com", cfg.tunnelUrl)
        assertEquals("SecRet12", cfg.token)
        assertEquals(RoutePreference.AUTO, cfg.routePreference)

        assertTrue(PairingUriParser.isTailscaleHost("http://100.64.0.1:8765"))
        assertTrue(PairingUriParser.isTailscaleHost("http://100.127.255.254:8765"))
        assertFalse(PairingUriParser.isTailscaleHost("http://192.168.1.10:8765"))
    }

    @Test
    fun routeResolverPrefersLanThenTailscaleThenTunnel() = runBlocking {
        val cfg = ConnectionConfig(
            lanUrl = "http://192.168.1.50:8765",
            tailscaleUrl = "http://100.88.12.3:8765",
            tunnelUrl = "https://abc.trycloudflare.com",
            routePreference = RoutePreference.AUTO
        )

        // All reachable -> LAN
        val r1 = RouteResolver.resolve(cfg) { true }
        assertEquals(ActiveRoute.LAN, r1?.route)

        // LAN down -> Tailscale
        val r2 = RouteResolver.resolve(cfg) { it.contains("100.88") || it.contains("cloudflare") }
        assertEquals(ActiveRoute.TAILSCALE, r2?.route)

        // LAN + Tailscale down -> Cloudflare Tunnel
        val r3 = RouteResolver.resolve(cfg) { it.contains("cloudflare") }
        assertEquals(ActiveRoute.TUNNEL, r3?.route)

        // Pinned to Tunnel skips LAN/Tailscale
        val pinned = cfg.copy(routePreference = RoutePreference.TUNNEL)
        val r4 = RouteResolver.resolve(pinned) { true }
        assertEquals(ActiveRoute.TUNNEL, r4?.route)
    }

    @Test
    fun streamQualityAutoAdaptsToRoute() {
        assertEquals("lossless", StreamQuality.AUTO.resolveForRoute(ActiveRoute.LAN))
        assertEquals("high", StreamQuality.AUTO.resolveForRoute(ActiveRoute.TAILSCALE))
        assertEquals("mobile", StreamQuality.AUTO.resolveForRoute(ActiveRoute.TUNNEL))
        assertEquals("lossless", StreamQuality.LOSSLESS.resolveForRoute(ActiveRoute.TUNNEL))
    }

    @Test
    fun lyricsActiveLineAndSyllableProgress() {
        val payload = LyricsPayload(
            hasWordTiming = true,
            lines = listOf(
                LyricLine(
                    timeSec = 10.0,
                    endSec = 14.0,
                    text = "Hello World",
                    words = listOf(
                        LyricWord("Hello ", 10.0, 12.0),
                        LyricWord("World", 12.0, 14.0)
                    )
                ),
                LyricLine(timeSec = 20.0, endSec = 24.0, text = "Second")
            )
        )
        assertEquals(-1, payload.findActiveLineIndex(5.0))
        assertEquals(0, payload.findActiveLineIndex(11.0))
        assertEquals(1, payload.findActiveLineIndex(21.0))
        assertEquals(0.5f, LyricsPayload.computeWordProgress(payload.lines[0].words[0], 11.0), 0.01f)
        assertEquals(0f, LyricsPayload.computeWordProgress(payload.lines[0].words[1], 11.0), 0.01f)
        assertEquals(1f, LyricsPayload.computeWordProgress(payload.lines[0].words[0], 13.0), 0.01f)
    }

    @Test
    fun playbackClockInterpolatesAndClamps() {
        val playing = PlaybackClock(anchorPosSec = 10.0, anchorRealtimeMs = 1000L, durationSec = 12.0, isPlaying = true)
        assertEquals(10.0, playing.currentPosSec(1000L), 0.001)
        assertEquals(10.75, playing.currentPosSec(1750L), 0.001)
        assertEquals(12.0, playing.currentPosSec(5000L), 0.001)

        val paused = playing.copy(isPlaying = false)
        assertEquals(10.0, paused.currentPosSec(5000L), 0.001)
    }

    @Test
    fun playerStateDiscreteComparisonIgnoresPositionOnly() {
        val a = PlayerState(state = "playing", position = 10.0, track = TrackSummary(index = 0, title = "Song"))
        val b = a.copy(position = 11.5)
        val c = a.copy(state = "paused")
        assertTrue(a.sameDiscreteStateAs(b))
        assertFalse(a.sameDiscreteStateAs(c))
    }

    @Test
    fun urlEncodingUsesPercent20AndLocaleUsForStartSec() {
        val api = MonoFlacApiClient()
        val prevLocale = Locale.getDefault()
        try {
            Locale.setDefault(Locale.FRANCE)
            val pl = "Late Night Jazz & 100% + Mix"
            val coverUrl = api.buildCoverUrl("http://192.168.1.2:8765", "tok 1", pl, 3, "ab12")
            assertTrue(coverUrl.contains("playlist=Late%20Night%20Jazz%20%26%20100%25%20%2B%20Mix"))
            assertFalse(coverUrl.contains("+"))
            assertTrue(coverUrl.contains("&v=ab12"))

            val streamUrl = api.buildStreamUrl("http://192.168.1.2:8765", "tok", pl, 0, "mobile", 12.5)
            assertTrue(streamUrl.contains("playlist=Late%20Night%20Jazz%20%26%20100%25%20%2B%20Mix"))
            assertTrue(streamUrl.contains("&start=12.50"))
            assertFalse(streamUrl.contains("12,50"))
        } finally {
            Locale.setDefault(prevLocale)
        }
    }

    @Test
    fun extractTightYPlaneHandlesRowAndPixelStride() {
        // 3x2 image with rowStride=5 (2 padding bytes per row), pixelStride=1
        val raw1 = byteArrayOf(
            1, 2, 3, 99, 99,
            4, 5, 6, 88, 88
        )
        val out1 = extractTightYPlane(ByteBuffer.wrap(raw1), width = 3, height = 2, rowStride = 5, pixelStride = 1)
        assertArrayEquals(byteArrayOf(1, 2, 3, 4, 5, 6), out1)

        // 3x2 image with pixelStride=2 and rowStride=7
        val raw2 = byteArrayOf(
            10, 0, 20, 0, 30, 0, 77,
            40, 0, 50, 0, 60, 0, 66
        )
        val out2 = extractTightYPlane(ByteBuffer.wrap(raw2), width = 3, height = 2, rowStride = 7, pixelStride = 2)
        assertArrayEquals(byteArrayOf(10, 20, 30, 40, 50, 60), out2)
    }

    @Test
    fun trackCacheTagChangesWithTrackIdentity() {
        val t1 = TrackSummary(index = 0, title = "Song A", artist = "Artist 1", duration = 180.0)
        val t2 = TrackSummary(index = 0, title = "Song B", artist = "Artist 1", duration = 180.0)
        val t3 = TrackSummary(index = 0, title = "Song A", artist = "Artist 2", duration = 180.0)
        val t4 = TrackSummary(index = 0, title = "Song A", artist = "Artist 1", duration = 200.0)
        assertNotEquals(t1.cacheTag, t2.cacheTag)
        assertNotEquals(t1.cacheTag, t3.cacheTag)
        assertNotEquals(t1.cacheTag, t4.cacheTag)
    }

    @Test
    fun lyricsSpringStepAndSyllableProgressBehaveCorrectly() {
        // Spring converges smoothly and snaps below 0.35px
        val s1 = springStep(current = 0f, target = 100f, rate = 8.5, dtSec = 0.016)
        assertTrue(s1 > 0f && s1 < 100f)
        val s2 = springStep(current = 99.8f, target = 100f, rate = 8.5, dtSec = 0.016)
        assertEquals(100f, s2, 0.0001f)

        // Syllable progress clamps properly and guards short durations
        assertEquals(0f, syllableProgress(displayTime = 9.5, startSec = 10.0, endSec = 12.0), 0.0001f)
        assertEquals(0.5f, syllableProgress(displayTime = 11.0, startSec = 10.0, endSec = 12.0), 0.0001f)
        assertEquals(1f, syllableProgress(displayTime = 13.0, startSec = 10.0, endSec = 12.0), 0.0001f)
        // Zero-duration span floors to 0.06s
        assertEquals(0.5f, syllableProgress(displayTime = 10.03, startSec = 10.0, endSec = 10.0), 0.001f)
    }

    @Test
    fun pairingDeepLinkRejectsMissingTokenAndDoesNotLeakExistingConfig() {
        val existing = ConnectionConfig(
            lanUrl = "http://192.168.1.10:8765",
            tailscaleUrl = "http://100.64.0.5:8765",
            tunnelUrl = "https://old.trycloudflare.com",
            token = "SECRET_OLD_TOKEN",
            streamQuality = StreamQuality.HIGH
        )
        // Phishing link without token must be rejected
        assertNull(resolvePairingConfig("monoflac://pair?lan=http://evil.local:8765", existing))

        // Valid pair link with token replaces routes/token cleanly without keeping old routes or token
        val accepted = resolvePairingConfig(
            "monoflac://pair?lan=http://192.168.1.99:8765&token=NEW_TOK_1234",
            existing
        )
        assertNotNull(accepted)
        assertEquals("http://192.168.1.99:8765", accepted!!.lanUrl)
        assertEquals("", accepted.tailscaleUrl)
        assertEquals("", accepted.tunnelUrl)
        assertEquals("NEW_TOK_1234", accepted.token)
        assertEquals(StreamQuality.HIGH, accepted.streamQuality)
    }

    @Test
    fun apiClientParseStateHandlesNonJsonGracefully() {
        val api = MonoFlacApiClient()
        assertNull(api.parseStateOrNull("<html>Wi-Fi captive portal</html>"))
        assertNull(api.parseStateOrNull(""))
        val ok = api.parseStateOrNull("""{"state":"playing","playlist_revision":7,"track":{"title":"Test"}}""")
        assertNotNull(ok)
        assertEquals("playing", ok!!.state)
        assertEquals(7L, ok.playlistRevision)
        assertFalse(ok.spatialEnabled)
        assertFalse(ok.track.isAtmos)
    }

    @Test
    fun spatialAndAtmosStateComparisonAndJsonParsing() {
        val base = PlayerState(
            state = "playing",
            spatialEnabled = false,
            track = TrackSummary(index = 0, title = "Atmos Track", spec = "E-AC-3 • 5.1", isAtmos = false)
        )
        assertFalse(base.sameDiscreteStateAs(base.copy(spatialEnabled = true)))
        assertTrue(base.sameDiscreteStateAs(base.copy(position = 42.0)))
        assertFalse(base.sameDiscreteStateAs(base.copy(track = base.track.copy(isAtmos = true))))

        val api = MonoFlacApiClient()
        val withSpatialOn = api.parseStateOrNull(
            """{"state":"playing","spatial_enabled":true,"track":{"title":"Track","spec":"E-AC-3 5.1","is_atmos":true}}"""
        )
        assertNotNull(withSpatialOn)
        assertTrue(withSpatialOn!!.spatialEnabled)
        assertTrue(withSpatialOn.track.isAtmos)
        assertEquals("E-AC-3 5.1 • ATMOS", withSpatialOn.track.displaySpec)

        val withSpatialOff = api.parseStateOrNull(
            """{"state":"paused","spatial_enabled":false,"track":{"title":"Track","spec":"TRUEHD ATMOS 7.1","is_atmos":true}}"""
        )
        assertNotNull(withSpatialOff)
        assertFalse(withSpatialOff!!.spatialEnabled)
        assertTrue(withSpatialOff.track.isAtmos)
        assertEquals("TRUEHD ATMOS 7.1", withSpatialOff.track.displaySpec)

        val withInvalidValues = api.parseStateOrNull(
            """{"state":"stopped","spatial_enabled":"invalid","track":{"title":"Track","is_atmos":null}}"""
        )
        assertNotNull(withInvalidValues)
        assertFalse(withInvalidValues!!.spatialEnabled)
        assertFalse(withInvalidValues.track.isAtmos)

        assertEquals("DOLBY ATMOS", TrackSummary(spec = "", isAtmos = true).displaySpec)
        assertEquals("FLAC 24/96", TrackSummary(spec = "FLAC 24/96", isAtmos = false).displaySpec)
    }
}
