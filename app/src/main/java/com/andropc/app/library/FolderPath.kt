package com.andropc.app.library

import android.content.ContentResolver
import android.net.Uri
import android.provider.DocumentsContract
import android.system.ErrnoException
import android.system.Os
import java.io.File
import java.io.IOException

/**
 * Finds the real path of a file or folder the user picked, from the id Android gives it, such as
 * "primary:Games/GTA IV". Null when it is not on the phone's storage or a memory card.
 */
fun folderPath(documentId: String): String? {
    val volume = documentId.substringBefore(':', "")
    val folder = documentId.substringAfter(':').trim('/')
    if (".." in folder.split('/')) return null
    val root = when {
        volume == "raw" -> return documentId.substringAfter(':').takeIf { it.startsWith("/storage/") }
        volume == "primary" -> "/storage/emulated/0"
        volume == "home" -> "/storage/emulated/0/Documents"
        Regex("[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}").matches(volume) -> "/storage/$volume"
        else -> return null
    }
    return if (folder.isEmpty()) root else "$root/$folder"
}

/** The same place by the name that other programs use, when Android opened a file by one of its inner names. */
internal fun storagePath(opened: String): String? {
    val inner = Regex("^(?:/data/media/0|/mnt/user/\\d+/emulated/0|/mnt/pass_through/\\d+/emulated/0|/storage/emulated/0)/(.+)$").find(opened)
    if (inner != null) return "/storage/emulated/0/${inner.groupValues[1]}"
    val card = Regex("^(?:/mnt/media_rw|/mnt/user/\\d+|/mnt/pass_through/\\d+|/storage)/([0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}/.+)$").find(opened)
    return card?.let { "/storage/${it.groupValues[1]}" }
}

/** Where a game's folder is, from what the library remembers. */
fun pathOf(folderUri: String): String? {
    val uri = Uri.parse(folderUri)
    return if (uri.scheme == "file") uri.path else folderPath(DocumentsContract.getTreeDocumentId(uri))
}

/** The game's folder to look through. */
@Throws(IOException::class)
fun nodeOf(resolver: ContentResolver, folderUri: String): FileNode {
    val uri = Uri.parse(folderUri)
    if (uri.scheme != "file") return DocumentNode.fromTree(resolver, uri)
    val folder = File(uri.path!!)
    if (!folder.isDirectory) throw IOException("folder is gone")
    return PlainNode(folder)
}

/** The real path of a single file the user picked. Setup programs need the files beside theirs. */
fun filePath(resolver: ContentResolver, uri: Uri): String? {
    val known = try {
        folderPath(DocumentsContract.getDocumentId(uri))
    } catch (_: IllegalArgumentException) {
        null
    }
    if (known != null && File(known).isFile) return known
    // Lists such as "Recent" and "Downloads" give files numbers instead of names.
    return try {
        resolver.openFileDescriptor(uri, "r")?.use { storagePath(Os.readlink("/proc/self/fd/${it.fd}")) }?.takeIf { File(it).isFile }
    } catch (_: IOException) {
        null
    } catch (_: SecurityException) {
        null
    } catch (_: ErrnoException) {
        null
    }
}
