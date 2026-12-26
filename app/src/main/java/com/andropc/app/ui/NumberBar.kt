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
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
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

/** The numbers of the running game in one line. A tap leaves only the pictures per second, another brings the rest back. */
@Composable
internal fun NumberBar(numbers: Numbers, modifier: Modifier) = CompositionLocalProvider(LocalLayoutDirection provides LayoutDirection.Ltr) {
    var short by rememberSaveable { mutableStateOf(false) }
    Row(
        modifier.padding(top = 5.dp).height(30.dp).clip(RoundedCornerShape(15.dp)).background(Color(0xB30B0E12))
            .clickable(remember { MutableInteractionSource() }, null) { short = !short }.padding(horizontal = 14.dp),
        Arrangement.spacedBy(16.dp), Alignment.CenterVertically,
    ) {
        Number("FPS", "${numbers.pictures}", if (numbers.pictures >= 55) good else if (numbers.pictures >= 30) fair else bad)
        if (!short) {
            Number("CPU", percent(numbers.cpu), load(numbers.cpu))
            Number("GPU", percent(numbers.gpu), load(numbers.gpu))
            val heat = numbers.temperature
            Number("TEMP", heat?.let { "$it°" } ?: "–", if (heat == null || heat < 41) Color.White else if (heat < 45) fair else bad)
            val left = numbers.battery
            Number("BAT", percent(left), if (left == null || left > 20) Color.White else bad)
        }
    }
}

private fun percent(value: Int?) = value?.let { "$it%" } ?: "–"

private fun load(value: Int?) = if (value == null || value < 85) Color.White else fair

@Composable
private fun Number(label: String, value: String, color: Color) = Row(verticalAlignment = Alignment.CenterVertically) {
    // Digits of equal width keep the bar still while the numbers change.
    val digits = TextStyle(fontFeatureSettings = "tnum")
    Text(label, Modifier.padding(end = 5.dp), color = Color(0xB3FFFFFF), fontSize = 11.sp, fontWeight = FontWeight.Medium, softWrap = false)
    Text(value, color = color, fontSize = 17.sp, fontWeight = FontWeight.Bold, softWrap = false, style = digits)
}
