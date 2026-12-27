package com.andropc.app.ui

import android.net.Uri
import android.os.Environment
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import com.andropc.app.R
import com.andropc.app.library.filePath
import com.andropc.app.plan.LibraryCheck
import com.andropc.app.play.PlayActivity
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException

/**
 * Asks where a new game comes from: a folder with an installed game, or its setup program. [setup] is one that was found in
 * a folder which the player gave for a game.
 */
@Composable
internal fun AddGame(open: Boolean, setup: String?, onFolder: (Uri) -> Unit, onSetupShown: () -> Unit, onClose: () -> Unit) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var problem by rememberSaveable { mutableStateOf<Int?>(null) }
    val start = { file: File ->
        if (Environment.isExternalStorageManager()) context.startActivity(PlayActivity.forSetup(context, file)) else problem = R.string.setup_permission
    }
    val folders = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { if (it != null) onFolder(it) }
    val files = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            val file = withContext(Dispatchers.IO) { filePath(context.contentResolver, uri)?.let(::File) }
            when {
                file == null -> problem = R.string.setup_no_path
                !withContext(Dispatchers.IO) { isSetup(file) } -> problem = R.string.setup_wrong
                else -> start(file)
            }
        }
    }
    problem?.let { ProblemDialog(it) { problem = null } }
    if (setup != null) {
        AlertDialog(
            onDismissRequest = onSetupShown,
            title = { Text(stringResource(R.string.setup_found_title)) },
            text = { Text(stringResource(R.string.setup_found_body, "\u2068${File(setup).name}\u2069")) },
            confirmButton = { TextButton(onClick = { onSetupShown(); start(File(setup)) }) { Text(stringResource(R.string.setup_install)) } },
            dismissButton = { TextButton(onClick = onSetupShown) { Text(stringResource(R.string.cancel)) } },
        )
    }
    if (open) {
        AlertDialog(
            onDismissRequest = onClose,
            title = { Text(stringResource(R.string.add_game)) },
            text = {
                Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    Panel {
                        LinkRow(R.drawable.ic_library, stringResource(R.string.add_folder), stringResource(R.string.add_folder_body), lines = 2) {
                            onClose()
                            folders.launch(null)
                        }
                        LinkRow(R.drawable.ic_add, stringResource(R.string.add_setup), stringResource(R.string.add_setup_body), lines = 2) {
                            onClose()
                            // Without the permission even the file's own name stays hidden.
                            if (Environment.isExternalStorageManager()) files.launch(arrayOf("*/*")) else problem = R.string.setup_permission
                        }
                    }
                    Text(
                        stringResource(R.string.add_note), Modifier.padding(horizontal = 4.dp),
                        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            },
            confirmButton = { TextButton(onClick = onClose) { Text(stringResource(R.string.cancel)) } },
        )
    }
}

/** A program for Windows 95 or later, or a package for its own installer. */
private fun isSetup(file: File): Boolean {
    if (!file.name.endsWith(".msi", ignoreCase = true)) return LibraryCheck.read(file) != null
    return try {
        file.inputStream().use { it.read() == 0xD0 && it.read() == 0xCF }
    } catch (_: IOException) {
        false
    }
}
