package com.monoflac.remote.data

import java.net.URLDecoder
import java.nio.charset.StandardCharsets

object PairingUriParser {

    fun normalizeUrl(raw: String): String {
        val trimmed = raw.trim().trimEnd('/')
        if (trimmed.isEmpty()) return ""
        return if (trimmed.startsWith("http://", ignoreCase = true) ||
            trimmed.startsWith("https://", ignoreCase = true)
        ) {
            trimmed
        } else {
            "http://$trimmed"
        }
    }

    fun parse(rawInput: String): ConnectionConfig? {
        val raw = rawInput.trim()
        if (raw.isEmpty()) return null

        if (raw.startsWith("monoflac://pair", ignoreCase = true)) {
            val qIdx = raw.indexOf('?')
            if (qIdx < 0) return null
            val query = raw.substring(qIdx + 1)
            val params = mutableMapOf<String, String>()
            for (part in query.split('&')) {
                val eq = part.indexOf('=')
                if (eq <= 0) continue
                val key = URLDecoder.decode(part.substring(0, eq), StandardCharsets.UTF_8.name()).lowercase()
                val value = URLDecoder.decode(part.substring(eq + 1), StandardCharsets.UTF_8.name())
                params[key] = value
            }
            val lan = normalizeUrl(params["lan"].orEmpty())
            val ts = normalizeUrl(params["ts"].orEmpty())
            val tunnel = normalizeUrl(params["tunnel"].orEmpty())
            val token = params["token"].orEmpty().trim()
            if (lan.isEmpty() && ts.isEmpty() && tunnel.isEmpty()) return null
            return ConnectionConfig(
                lanUrl = lan,
                tailscaleUrl = ts,
                tunnelUrl = tunnel,
                token = token,
                routePreference = RoutePreference.AUTO
            )
        }

        // Plain URL fallback (e.g. pasting a Tailscale IP or Cloudflare Tunnel URL)
        if (raw.startsWith("http://", ignoreCase = true) || raw.startsWith("https://", ignoreCase = true)) {
            val norm = normalizeUrl(raw)
            return when {
                norm.contains("trycloudflare.com", ignoreCase = true) ||
                    norm.startsWith("https://", ignoreCase = true) -> ConnectionConfig(tunnelUrl = norm)
                isTailscaleHost(norm) -> ConnectionConfig(tailscaleUrl = norm)
                else -> ConnectionConfig(lanUrl = norm)
            }
        }
        return null
    }

    fun isTailscaleHost(url: String): Boolean {
        val withoutScheme = url.substringAfter("://").substringBefore('/').substringBefore(':')
        val parts = withoutScheme.split('.')
        if (parts.size != 4) return false
        val octets = parts.map { it.toIntOrNull() ?: return false }
        return octets[0] == 100 && octets[1] in 64..127 && octets[2] in 0..255 && octets[3] in 0..255
    }
}
