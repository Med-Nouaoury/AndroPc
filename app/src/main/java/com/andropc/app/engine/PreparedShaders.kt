package com.andropc.app.engine

import android.content.Context
import java.io.File

/**
 * Where the graphics driver keeps what it has prepared of games' shaders. Up to 0.7.0 this was in the cache. Android empties
 * that when storage runs short, and games then stutter until everything is prepared again.
 */
internal fun preparedShaders(context: Context): File {
    val folder = File(context.noBackupFilesDir, "shaders")
    if (!folder.exists()) File(context.cacheDir, "shaders").renameTo(folder)
    return folder
}
