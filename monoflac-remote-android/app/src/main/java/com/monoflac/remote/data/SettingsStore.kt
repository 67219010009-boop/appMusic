package com.monoflac.remote.data

import android.content.Context

class SettingsStore(context: Context) {
    private val prefs = context.getSharedPreferences("monoflac_remote", Context.MODE_PRIVATE)

    fun loadConfig(): ConnectionConfig {
        val prefName = prefs.getString("route_pref", RoutePreference.AUTO.name) ?: RoutePreference.AUTO.name
        val qualName = prefs.getString("stream_quality", StreamQuality.AUTO.name) ?: StreamQuality.AUTO.name
        return ConnectionConfig(
            lanUrl = prefs.getString("lan_url", "").orEmpty(),
            tailscaleUrl = prefs.getString("ts_url", "").orEmpty(),
            tunnelUrl = prefs.getString("tunnel_url", "").orEmpty(),
            token = prefs.getString("token", "").orEmpty(),
            routePreference = runCatching { RoutePreference.valueOf(prefName) }.getOrDefault(RoutePreference.AUTO),
            streamQuality = runCatching { StreamQuality.valueOf(qualName) }.getOrDefault(StreamQuality.AUTO)
        )
    }

    fun saveConfig(config: ConnectionConfig) {
        prefs.edit()
            .putString("lan_url", PairingUriParser.normalizeUrl(config.lanUrl))
            .putString("ts_url", PairingUriParser.normalizeUrl(config.tailscaleUrl))
            .putString("tunnel_url", PairingUriParser.normalizeUrl(config.tunnelUrl))
            .putString("token", config.token.trim())
            .putString("route_pref", config.routePreference.name)
            .putString("stream_quality", config.streamQuality.name)
            .apply()
    }

    fun loadLyricsPrefs(): Triple<Boolean, Boolean, Boolean> = Triple(
        prefs.getBoolean("lyrics_ro", true),
        prefs.getBoolean("lyrics_th", true),
        prefs.getBoolean("lyrics_en", false)
    )

    fun saveLyricsPrefs(showRo: Boolean, showTh: Boolean, showEn: Boolean) {
        prefs.edit()
            .putBoolean("lyrics_ro", showRo)
            .putBoolean("lyrics_th", showTh)
            .putBoolean("lyrics_en", showEn)
            .apply()
    }
}
