package com.andropc.app.ui

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.GridItemSpan
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.andropc.app.AppState
import com.andropc.app.R
import com.andropc.app.library.Cover
import com.andropc.app.library.Game
import com.andropc.app.play.Played

@Composable
fun LibraryScreen(state: AppState, onAdd: () -> Unit, onOpen: (Game) -> Unit, onPlay: (Game) -> Unit) {
    if (state.games.isEmpty()) {
        Empty(state.busy, onAdd)
        return
    }
    val recent = state.games.filter { it.id in state.played }.maxByOrNull { state.played.getValue(it.id).lastTime }
    LazyVerticalGrid(
        columns = GridCells.Adaptive(136.dp),
        contentPadding = PaddingValues(start = 16.dp, end = 16.dp, bottom = 24.dp),
        horizontalArrangement = Arrangement.spacedBy(14.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        item(span = { GridItemSpan(maxLineSpan) }) { Head(onAdd, !state.busy) }
        if (recent != null) {
            item(span = { GridItemSpan(maxLineSpan) }) {
                Recent(recent, state.covers[recent.id], state.played.getValue(recent.id), onOpen = { onOpen(recent) }, onPlay = { onPlay(recent) })
            }
        }
        item(span = { GridItemSpan(maxLineSpan) }) {
            Text(stringResource(R.string.all_games, state.games.size), Modifier.padding(top = 6.dp), style = MaterialTheme.typography.titleMedium)
        }
        items(state.games, key = { it.id }) { GameTile(it, state.covers[it.id], state.played[it.id]) { onOpen(it) } }
    }
}

@Composable
private fun Head(onAdd: () -> Unit, canAdd: Boolean) = Row(Modifier.fillMaxWidth().padding(top = 8.dp), verticalAlignment = Alignment.CenterVertically) {
    // The drawing has a wide empty edge for Android's icon shapes.
    Image(painterResource(R.drawable.ic_logo), null, Modifier.size(60.dp))
    Text(stringResource(R.string.app_name), Modifier.weight(1f), style = MaterialTheme.typography.headlineSmall)
    SideButton(stringResource(R.string.add_game), icon = R.drawable.ic_add, color = MaterialTheme.colorScheme.primary, enabled = canAdd, onClick = onAdd)
}

@Composable
private fun Empty(busy: Boolean, onAdd: () -> Unit) = Box(Modifier.fillMaxSize().padding(32.dp), contentAlignment = Alignment.Center) {
    Column(Modifier.widthIn(max = 420.dp), Arrangement.spacedBy(14.dp), Alignment.CenterHorizontally) {
        if (busy) {
            CircularProgressIndicator()
            Text(stringResource(R.string.scanning))
            return@Column
        }
        Image(painterResource(R.drawable.ic_logo), null, Modifier.size(150.dp))
        Text(stringResource(R.string.empty_title), style = MaterialTheme.typography.headlineSmall)
        Text(stringResource(R.string.empty_body), color = MaterialTheme.colorScheme.onSurfaceVariant, textAlign = TextAlign.Center)
        MainButton(stringResource(R.string.add_game), Modifier.padding(top = 10.dp), R.drawable.ic_add, onClick = onAdd)
    }
}

/** The game played last, ready to go on. */
@Composable
private fun Recent(game: Game, cover: Cover?, played: Played, onOpen: () -> Unit, onPlay: () -> Unit) {
    val shape = MaterialTheme.shapes.extraLarge
    Box(
        Modifier.fillMaxWidth().height(208.dp).clip(shape).border(1.dp, MaterialTheme.colorScheme.outlineVariant, shape).clickable(onClick = onOpen),
    ) {
        GameArt(cover, game.title, Modifier.fillMaxSize(), 88.dp, iconTop = 20.dp)
        Box(Modifier.fillMaxSize().background(Brush.verticalGradient(0.25f to Color.Transparent, 1f to Color(0xF20A0E18))))
        Row(Modifier.align(Alignment.BottomStart).fillMaxWidth().padding(18.dp), Arrangement.spacedBy(12.dp), Alignment.Bottom) {
            Column(Modifier.weight(1f)) {
                Text(stringResource(R.string.go_on), style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.primary)
                Text(game.title, style = MaterialTheme.typography.titleLarge, color = Color.White, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Text(
                    facts(lastPlayed(played), duration(played.seconds)),
                    style = MaterialTheme.typography.bodySmall, color = Color(0xCCFFFFFF), maxLines = 1, overflow = TextOverflow.Ellipsis,
                )
            }
            MainButton(stringResource(R.string.play), icon = R.drawable.ic_play, onClick = onPlay)
        }
    }
}

@Composable
private fun GameTile(game: Game, cover: Cover?, played: Played?, onClick: () -> Unit) {
    Column(Modifier.clip(MaterialTheme.shapes.medium).clickable(onClick = onClick)) {
        GameArt(
            cover, game.title,
            Modifier.fillMaxWidth().aspectRatio(0.8f).clip(MaterialTheme.shapes.medium)
                .border(1.dp, MaterialTheme.colorScheme.outlineVariant, MaterialTheme.shapes.medium),
        )
        Column(Modifier.padding(horizontal = 4.dp, vertical = 8.dp)) {
            Text(game.title, style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text(
                played?.let { duration(it.seconds) } ?: stringResource(R.string.never_played),
                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1,
            )
        }
    }
}
