package com.monoflac.remote.ui

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

object MonoColors {
    val Background = Color(0xFF0B0D10)
    val Surface = Color(0xFF14181F)
    val SurfaceElevated = Color(0xFF1B2029)
    val Border = Color(0xFF252D3D)
    val Accent = Color(0xFF5B9CF6)
    val AccentSoft = Color(0x285B9CF6)
    val OnAccent = Color(0xFF07101C)
    val TextPrimary = Color(0xFFE8ECF2)
    val TextSecondary = Color(0xFF9BA5B4)
    val TextMuted = Color(0xFF636D7E)
    val Success = Color(0xFF34D399)
    val Warning = Color(0xFFFBBF24)
    val Danger = Color(0xFFF87171)
}

private val StudioDarkScheme = darkColorScheme(
    primary = MonoColors.Accent,
    onPrimary = MonoColors.OnAccent,
    background = MonoColors.Background,
    onBackground = MonoColors.TextPrimary,
    surface = MonoColors.Surface,
    onSurface = MonoColors.TextPrimary,
    surfaceVariant = MonoColors.SurfaceElevated,
    onSurfaceVariant = MonoColors.TextSecondary,
    outline = MonoColors.Border,
    error = MonoColors.Danger
)

@Composable
fun MonoFlacTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = StudioDarkScheme,
        content = content
    )
}
