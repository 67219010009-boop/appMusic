package com.monoflac.remote.data

data class ResolvedEndpoint(
    val route: ActiveRoute,
    val baseUrl: String
)

object RouteResolver {

    fun candidatesFor(config: ConnectionConfig): List<ResolvedEndpoint> {
        val lan = PairingUriParser.normalizeUrl(config.lanUrl)
        val ts = PairingUriParser.normalizeUrl(config.tailscaleUrl)
        val tunnel = PairingUriParser.normalizeUrl(config.tunnelUrl)

        return when (config.routePreference) {
            RoutePreference.LAN -> if (lan.isNotEmpty()) listOf(ResolvedEndpoint(ActiveRoute.LAN, lan)) else emptyList()
            RoutePreference.TAILSCALE -> if (ts.isNotEmpty()) listOf(ResolvedEndpoint(ActiveRoute.TAILSCALE, ts)) else emptyList()
            RoutePreference.TUNNEL -> if (tunnel.isNotEmpty()) listOf(ResolvedEndpoint(ActiveRoute.TUNNEL, tunnel)) else emptyList()
            RoutePreference.AUTO -> buildList {
                if (lan.isNotEmpty()) add(ResolvedEndpoint(ActiveRoute.LAN, lan))
                if (ts.isNotEmpty()) add(ResolvedEndpoint(ActiveRoute.TAILSCALE, ts))
                if (tunnel.isNotEmpty()) add(ResolvedEndpoint(ActiveRoute.TUNNEL, tunnel))
            }
        }
    }

    suspend fun resolve(
        config: ConnectionConfig,
        pingFn: suspend (String) -> Boolean
    ): ResolvedEndpoint? {
        for (candidate in candidatesFor(config)) {
            if (pingFn(candidate.baseUrl)) {
                return candidate
            }
        }
        return null
    }
}
