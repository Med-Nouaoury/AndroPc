package com.andropc.app.ui

import android.text.format.DateUtils
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.FilterQuality
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.andropc.app.R
import com.andropc.app.library.Cover
import com.andropc.app.play.Played

private val spareTints = listOf(0xFF2E7D6B, 0xFF2F5FA8, 0xFF6A4FA3, 0xFF9A5B3C, 0xFF3C7A94).map(::Color)

/** The game's color, dark enough for white text. */
internal fun tintOf(cover: Cover?, title: String): Color =
    lerp(cover?.tint?.let(::Color) ?: spareTints[title.hashCode().mod(spareTints.size)], Color.Black, 0.35f)

/** The player's picture, or else the game's icon on its own color, in the middle or [iconTop] below the edge. */
@Composable
internal fun GameArt(cover: Cover?, title: String, modifier: Modifier = Modifier, iconSize: Dp = 72.dp, iconTop: Dp? = null) {
    val tint = tintOf(cover, title)
    Box(modifier.background(Brush.linearGradient(listOf(lerp(tint, Color.White, 0.10f), tint, lerp(tint, Color(0xFF0A0E18), 0.65f))))) {
        val picture = cover?.picture
        if (picture != null) {
            Image(remember(picture) { picture.asImageBitmap() }, null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
        } else {
            Box(if (iconTop == null) Modifier.align(Alignment.Center) else Modifier.align(Alignment.TopCenter).padding(top = iconTop)) { GameIcon(cover, title, iconSize) }
        }
    }
}

@Composable
internal fun GameIcon(cover: Cover?, title: String, size: Dp) {
    val icon = cover?.icon
    if (icon != null) {
        Image(
            remember(icon) { icon.asImageBitmap() }, null, Modifier.size(size),
            contentScale = ContentScale.Fit, filterQuality = FilterQuality.High,
        )
    } else {
        Box(Modifier.size(size).clip(RoundedCornerShape(size / 4)).background(Color(0x29FFFFFF)), Alignment.Center) {
            Text(title.take(1).uppercase(), color = Color.White, fontWeight = FontWeight.Bold, style = if (size > 60.dp) MaterialTheme.typography.displaySmall else MaterialTheme.typography.titleLarge)
        }
    }
}

@Composable
internal fun lastPlayed(played: Played?): String =
    if (played == null) stringResource(R.string.never_played)
    else remember(played.lastTime) { DateUtils.getRelativeTimeSpanString(played.lastTime, System.currentTimeMillis(), DateUtils.MINUTE_IN_MILLIS).toString() }

@Composable
internal fun duration(seconds: Long): String {
    val minutes = (seconds + 30) / 60
    return if (minutes < 60) stringResource(R.string.minutes, minutes) else stringResource(R.string.hours, minutes / 60, minutes % 60)
}
