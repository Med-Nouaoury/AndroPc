package com.andropc.app.ui

import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Shapes
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp

/** The colors of the logo, from its top left to its bottom right. */
internal object Brand {
    private val green = Color(0xFF3DF08C)
    private val teal = Color(0xFF16C7C0)
    private val blue = Color(0xFF2B7BFF)
    val gradient = Brush.linearGradient(listOf(green, teal, blue))

    /** Text on [gradient]. */
    val ink = Color(0xFF03130F)
    val good = Color(0xFF5FE39A)
    val fair = Color(0xFFFFC857)
}

private val colors = darkColorScheme(
    primary = Color(0xFF35DFA8),
    onPrimary = Color(0xFF00281B),
    primaryContainer = Color(0xFF12453A),
    onPrimaryContainer = Color(0xFF9DF5D4),
    secondary = Color(0xFF7FB0FF),
    secondaryContainer = Color(0xFF17333A),
    onSecondaryContainer = Color(0xFF7DEFCB),
    background = Color(0xFF0A0E18),
    onBackground = Color(0xFFE9EEF8),
    surface = Color(0xFF0A0E18),
    onSurface = Color(0xFFE9EEF8),
    onSurfaceVariant = Color(0xFF9AA7BF),
    surfaceContainerLow = Color(0xFF0F1421),
    surfaceContainer = Color(0xFF121927),
    surfaceContainerHigh = Color(0xFF1A2335),
    surfaceContainerHighest = Color(0xFF243048),
    outline = Color(0xFF52607A),
    outlineVariant = Color(0xFF212C42),
    error = Color(0xFFFF8E80),
    onError = Color(0xFF3B0A04),
)

private val type = Typography().run {
    copy(
        headlineMedium = headlineMedium.copy(fontWeight = FontWeight.Bold),
        headlineSmall = headlineSmall.copy(fontWeight = FontWeight.Bold),
        titleLarge = titleLarge.copy(fontWeight = FontWeight.Bold),
        titleMedium = titleMedium.copy(fontWeight = FontWeight.SemiBold),
        labelLarge = labelLarge.copy(fontWeight = FontWeight.SemiBold),
    )
}

private val shapes = Shapes(
    small = RoundedCornerShape(10.dp),
    medium = RoundedCornerShape(16.dp),
    large = RoundedCornerShape(22.dp),
    extraLarge = RoundedCornerShape(26.dp),
)

@Composable
fun AndroPcTheme(content: @Composable () -> Unit) = MaterialTheme(colors, shapes, type) {
    // Text outside of a Surface would be black.
    CompositionLocalProvider(LocalContentColor provides colors.onBackground, content = content)
}
