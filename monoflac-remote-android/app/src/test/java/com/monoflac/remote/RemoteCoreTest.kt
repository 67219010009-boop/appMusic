package com.monoflac.remote

import com.monoflac.remote.data.*
import kotlinx.coroutines.runBlocking
import org.junit.Assert.*
import org.junit.Test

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
}
