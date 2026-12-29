package com.andropc.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.andropc.app.play.Numbers

private val good = Color(0xFF7BD88F)
private val fair = Color(0xFFFFD166)
private val bad = Color(0xFFFF7B72)

/** The numbers of the running game in one line, or with [short] only the pictures per second. */
@Composable
internal fun NumberBar(numbers: Numbers, short: Boolean, modifier: Modifier, onTap: () -> Unit) = CompositionLocalProvider(LocalLayoutDirection provides LayoutDirection.Ltr) {
    Row(
        modifier.padding(top = 5.dp).height(30.dp).clip(RoundedCornerShape(15.dp)).background(Color(0xB30B0E12))
            .clickable(remember { MutableInteractionSource() }, null) { onTap() }.padding(horizontal = 14.dp),
        Arrangement.spacedBy(16.dp), Alignment.CenterVertically,
    ) {
        // The game's own speed, and what the eye sees when the app adds pictures.
        val seen = if (numbers.between > 0) " → ${numbers.pictures + numbers.between}" else ""
        Number("FPS", "${numbers.pictures}$seen", if (numbers.pictures >= 55) good else if (numbers.pictures >= 30) fair else bad)
        if (!short) {
            Number("CPU", percent(numbers.cpu), load(numbers.cpu))
            Number("GPU", percent(numbers.gpu), load(numbers.gpu))
            // What slows the phone down, not the battery's temperature, which says little about it.
            val heat = numbers.heat
            val battery = numbers.temperature
            if (heat != null) Number("HEAT", "$heat%", if (heat < WARM) Color.White else if (heat < HOT) fair else bad)
            else Number("TEMP", battery?.let { "$it°" } ?: "–", if (battery == null || battery < 41) Color.White else if (battery < 45) fair else bad)
            val left = numbers.battery
            Number("BAT", percent(left), if (left == null || left > 20) Color.White else bad)
        }
    }
}

/** In the recordings the graphics chip of a Galaxy S24 Ultra ran at 834 MHz and more below the first, and at 629 and less above the second. */
private const val WARM = 80
private const val HOT = 90

private fun percent(value: Int?) = value?.let { "$it%" } ?: "–"

private fun load(value: Int?) = if (value == null || value < 85) Color.White else fair

@Composable
private fun Number(label: String, value: String, color: Color) = Row(verticalAlignment = Alignment.CenterVertically) {
    // Digits of equal width keep the bar still while the numbers change.
    val digits = TextStyle(fontFeatureSettings = "tnum")
    Text(label, Modifier.padding(end = 5.dp), color = Color(0xB3FFFFFF), fontSize = 11.sp, fontWeight = FontWeight.Medium, softWrap = false)
    Text(value, color = color, fontSize = 17.sp, fontWeight = FontWeight.Bold, softWrap = false, style = digits)
}
