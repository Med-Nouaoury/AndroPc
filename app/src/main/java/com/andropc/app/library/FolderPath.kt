package com.andropc.app.library

/**
 * Finds the real path of a folder the user picked, from the id Android gives it, such as
 * "primary:Games/GTA IV". Null when the folder is not on the phone's storage or a memory card.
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
