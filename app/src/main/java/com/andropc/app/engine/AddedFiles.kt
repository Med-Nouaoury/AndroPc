package com.andropc.app.engine

import java.io.File

/**
 * The libraries that the app itself has put into the Windows folder, written down in [list]. An update may no longer have one
 * of them. If the old file stayed, games would go on using it, and this phone would behave unlike all others: a trial version
 * of NVIDIA's library told games for days that it was there, and then knew no graphics card.
 */
internal class AddedFiles(private val windows: File, private val list: File, private val wines: (String) -> File?) {
    /** [now] are all files that this version adds, like system32/d3d11.dll. Files of others are never touched. */
    fun update(now: Set<String>) {
        val before = if (list.exists()) list.readLines().toSet() else FORGOTTEN.filterTo(mutableSetOf()) { isOurs(File(windows, it)) }
        // Written first with both, so that nothing is forgotten if the app is closed here.
        list.writeText((before + now).joinToString("\n"))
        for (name in before - now) {
            val file = File(windows, name)
            file.delete()
            wines(name)?.takeIf(File::exists)?.copyTo(file, overwrite = true)
        }
        list.writeText(now.joinToString("\n"))
    }

    /** What our trial version writes about functions that it does not have. */
    private fun isOurs(file: File) = file.isFile && file.length() < 1 shl 20 && file.readBytes().toString(Charsets.ISO_8859_1).contains("nvapi: no ")

    private companion object {
        /** From the time before there was a list. */
        val FORGOTTEN = listOf("system32/nvapi64.dll", "syswow64/nvapi.dll")
    }
}
