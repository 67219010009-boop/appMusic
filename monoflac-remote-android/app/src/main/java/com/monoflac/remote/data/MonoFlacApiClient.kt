package com.monoflac.remote.data

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import okhttp3.MediaType.Companion.toMediaType
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody.Companion.toRequestBody
import org.json.JSONObject
import java.net.URLEncoder
import java.nio.charset.StandardCharsets
import java.util.Locale
import java.util.concurrent.TimeUnit

class MonoFlacApiClient {
    private val jsonMedia = "application/json; charset=utf-8".toMediaType()

    val okHttp: OkHttpClient = OkHttpClient.Builder()
        .connectTimeout(3, TimeUnit.SECONDS)
        .readTimeout(8, TimeUnit.SECONDS)
        .writeTimeout(5, TimeUnit.SECONDS)
        .build()

    private val pingClient: OkHttpClient = okHttp.newBuilder()
        .connectTimeout(2, TimeUnit.SECONDS)
        .readTimeout(2, TimeUnit.SECONDS)
        .build()

    internal fun enc(s: String): String =
        URLEncoder.encode(s, StandardCharsets.UTF_8.name()).replace("+", "%20")

    suspend fun ping(baseUrl: String): Boolean = withContext(Dispatchers.IO) {
        if (baseUrl.isBlank()) return@withContext false
        runCatching {
            val req = Request.Builder()
                .url("${PairingUriParser.normalizeUrl(baseUrl)}/api/ping")
                .get()
                .build()
            pingClient.newCall(req).execute().use { resp ->
                resp.isSuccessful && (resp.body?.string()?.contains("\"ok\":true") == true)
            }
        }.getOrDefault(false)
    }

    suspend fun getState(baseUrl: String, token: String): PlayerState? = withContext(Dispatchers.IO) {
        val body = getJson(baseUrl, token, "/api/state") ?: return@withContext null
        parseStateOrNull(body)
    }

    suspend fun getPlaylists(baseUrl: String, token: String): Pair<String, List<PlaylistSummary>>? =
        withContext(Dispatchers.IO) {
            val body = getJson(baseUrl, token, "/api/playlists") ?: return@withContext null
            runCatching {
                val root = JSONObject(body)
                val active = root.optString("active", "Default")
                val arr = root.optJSONArray("playlists")
                val out = mutableListOf<PlaylistSummary>()
                if (arr != null) {
                    for (i in 0 until arr.length()) {
                        val o = arr.getJSONObject(i)
                        out.add(PlaylistSummary(o.optString("name"), o.optInt("count")))
                    }
                }
                active to out
            }.getOrNull()
        }

    suspend fun getTracks(baseUrl: String, token: String, playlist: String): List<TrackSummary>? =
        withContext(Dispatchers.IO) {
            val body = getJson(baseUrl, token, "/api/playlists/tracks?playlist=${enc(playlist)}")
                ?: return@withContext null
            runCatching {
                val root = JSONObject(body)
                val arr = root.optJSONArray("tracks")
                val out = mutableListOf<TrackSummary>()
                if (arr != null) {
                    for (i in 0 until arr.length()) {
                        val o = arr.getJSONObject(i)
                        out.add(
                            TrackSummary(
                                index = o.optInt("index", i),
                                title = o.optString("title"),
                                artist = o.optString("artist"),
                                album = o.optString("album"),
                                duration = o.optDouble("duration", 0.0),
                                codec = o.optString("codec"),
                                spec = o.optString("spec"),
                                isAtmos = o.optBoolean("is_atmos", false)
                            )
                        )
                    }
                }
                out
            }.getOrNull()
        }

    suspend fun getLyrics(
        baseUrl: String,
        token: String,
        playlist: String,
        index: Int
    ): LyricsPayload? = withContext(Dispatchers.IO) {
        val body = getJson(baseUrl, token, "/api/lyrics?playlist=${enc(playlist)}&index=$index")
            ?: return@withContext null
        runCatching {
            val root = JSONObject(body)
            val arr = root.optJSONArray("lines")
            val lines = mutableListOf<LyricLine>()
            if (arr != null) {
                for (i in 0 until arr.length()) {
                    val lo = arr.getJSONObject(i)
                    val wa = lo.optJSONArray("words")
                    val words = mutableListOf<LyricWord>()
                    if (wa != null) {
                        for (k in 0 until wa.length()) {
                            val wo = wa.getJSONObject(k)
                            words.add(
                                LyricWord(
                                    text = wo.optString("text"),
                                    startSec = wo.optDouble("start", 0.0),
                                    endSec = wo.optDouble("end", 0.0)
                                )
                            )
                        }
                    }
                    val rwa = lo.optJSONArray("romaji_words")
                    val romajiWords = mutableListOf<LyricWord>()
                    if (rwa != null) {
                        for (k in 0 until rwa.length()) {
                            val wo = rwa.getJSONObject(k)
                            romajiWords.add(
                                LyricWord(
                                    text = wo.optString("text"),
                                    startSec = wo.optDouble("start", 0.0),
                                    endSec = wo.optDouble("end", 0.0)
                                )
                            )
                        }
                    }
                    lines.add(
                        LyricLine(
                            timeSec = lo.optDouble("time", 0.0),
                            endSec = lo.optDouble("end", 0.0),
                            voice = lo.optString("voice"),
                            text = lo.optString("text"),
                            romaji = lo.optString("romaji"),
                            th = lo.optString("th"),
                            en = lo.optString("en"),
                            words = words,
                            romajiWords = romajiWords
                        )
                    )
                }
            }
            LyricsPayload(hasWordTiming = root.optBoolean("has_word_timing", false), lines = lines)
        }.getOrNull()
    }

    suspend fun setSpatial(baseUrl: String, token: String, enabled: Boolean): PlayerState? =
        postControl(baseUrl, token, "spatial", JSONObject().put("enabled", enabled))

    suspend fun postControl(
        baseUrl: String,
        token: String,
        action: String,
        payload: JSONObject = JSONObject()
    ): PlayerState? = withContext(Dispatchers.IO) {
        runCatching {
            val req = Request.Builder()
                .url("${PairingUriParser.normalizeUrl(baseUrl)}/api/control/$action")
                .addHeader("Authorization", "Bearer $token")
                .post(payload.toString().toRequestBody(jsonMedia))
                .build()
            okHttp.newCall(req).execute().use { resp ->
                if (!resp.isSuccessful) return@withContext null
                val body = resp.body?.string() ?: return@withContext null
                parseState(body)
            }
        }.getOrNull()
    }

    private fun getJson(baseUrl: String, token: String, pathAndQuery: String): String? =
        runCatching {
            val req = Request.Builder()
                .url("${PairingUriParser.normalizeUrl(baseUrl)}$pathAndQuery")
                .addHeader("Authorization", "Bearer $token")
                .get()
                .build()
            okHttp.newCall(req).execute().use { resp ->
                if (!resp.isSuccessful) return null
                resp.body?.string()
            }
        }.getOrNull()

    internal fun parseStateOrNull(body: String): PlayerState? =
        runCatching { parseState(body) }.getOrNull()

    private fun parseState(body: String): PlayerState {
        val o = JSONObject(body)
        val tr = o.optJSONObject("track") ?: JSONObject()
        return PlayerState(
            state = o.optString("state", "stopped"),
            playlist = o.optString("playlist", "Default"),
            trackIndex = o.optInt("track_index", -1),
            position = o.optDouble("position", 0.0),
            duration = o.optDouble("duration", 0.0),
            volume = o.optDouble("volume", 1.0),
            playMode = o.optInt("play_mode", 1),
            shuffle = o.optBoolean("shuffle", false),
            eqEnabled = o.optBoolean("eq_enabled", false),
            eqPreset = o.optString("eq_preset", "Flat"),
            spatialEnabled = o.optBoolean("spatial_enabled", false),
            pcMuted = o.optBoolean("pc_muted", false),
            outputLabel = o.optString("output_label", "Auto"),
            playlistRevision = o.optLong("playlist_revision", 0L),
            track = TrackSummary(
                index = o.optInt("track_index", -1),
                title = tr.optString("title"),
                artist = tr.optString("artist"),
                album = tr.optString("album"),
                year = tr.optString("year"),
                codec = tr.optString("codec"),
                sampleRate = tr.optInt("sample_rate"),
                bitDepth = tr.optInt("bit_depth"),
                channels = tr.optInt("channels", 2),
                duration = tr.optDouble("duration", 0.0),
                spec = tr.optString("spec"),
                isAtmos = tr.optBoolean("is_atmos", false)
            )
        )
    }

    fun buildCoverUrl(
        baseUrl: String,
        token: String,
        playlist: String,
        index: Int,
        cacheTag: String = ""
    ): String {
        val versionParam = if (cacheTag.isNotBlank()) "&v=${enc(cacheTag)}" else ""
        return "${PairingUriParser.normalizeUrl(baseUrl)}/api/cover?playlist=${enc(playlist)}&index=$index&token=${enc(token)}$versionParam"
    }

    fun buildStreamUrl(
        baseUrl: String,
        token: String,
        playlist: String,
        index: Int,
        effectiveQuality: String,
        startSec: Double = 0.0
    ): String {
        val startParam = if (effectiveQuality != "lossless" && startSec > 0.1) {
            "&start=${"%.2f".format(Locale.US, startSec)}"
        } else {
            ""
        }
        return "${PairingUriParser.normalizeUrl(baseUrl)}/api/stream?playlist=${enc(playlist)}&index=$index&quality=${enc(effectiveQuality)}&token=${enc(token)}$startParam"
    }
}
