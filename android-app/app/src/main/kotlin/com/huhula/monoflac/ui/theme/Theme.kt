package com.huhula.monoflac.ui.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable

private val MonochromeColorScheme = darkColorScheme(
    primary = MonoWhite,
    onPrimary = MonoBlack,
    primaryContainer = MonoCard,
    onPrimaryContainer = MonoWhite,
    secondary = MonoGrayMedium,
    onSecondary = MonoWhite,
    secondaryContainer = MonoDark,
    onSecondaryContainer = MonoWhite,
    background = MonoBlack,
    onBackground = MonoWhite,
    surface = MonoDark,
    onSurface = MonoWhite,
    surfaceVariant = MonoCard,
    onSurfaceVariant = MonoGrayLight,
    outline = MonoBorder
)

@Composable
fun MonoFLACTheme(
    content: @Composable () -> Unit
) {
    MaterialTheme(
        colorScheme = MonochromeColorScheme,
        typography = Typography,
        content = content
    )
}
