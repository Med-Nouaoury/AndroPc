package com.andropc.app.engine

import java.io.EOFException
import java.io.File
import java.io.IOException
import java.io.InputStream

/** Unpacks the plain tar files that engine/wine.py writes: regular files with short names only. */
object TarReader {
    private const val BLOCK = 512

    @Throws(IOException::class)
    fun unpack(input: InputStream, folder: File, onFile: () -> Unit = {}) {
        val root = folder.canonicalFile
        val header = ByteArray(BLOCK)
        val buffer = ByteArray(128 * 1024)
        while (true) {
            input.fill(header, BLOCK)
            if (header.all { it == 0.toByte() }) return
            val type = header[156].toInt().toChar()
            if (type != '0') throw IOException("unexpected entry type $type")
            val prefix = header.text(345, 155)
            val name = if (prefix.isEmpty()) header.text(0, 100) else prefix + "/" + header.text(0, 100)
            var left = header.text(124, 12).trim().toLongOrNull(8) ?: throw IOException("bad size for $name")
            val padding = (BLOCK - left % BLOCK).toInt() % BLOCK

            val target = File(root, name).canonicalFile
            if (!target.path.startsWith(root.path + File.separator)) throw IOException("bad name $name")
            target.parentFile?.mkdirs()
            target.outputStream().use { output ->
                while (left > 0) {
                    val count = input.read(buffer, 0, minOf(left, buffer.size.toLong()).toInt())
                    if (count < 0) throw EOFException(name)
                    output.write(buffer, 0, count)
                    left -= count
                }
            }
            input.fill(header, padding)
            onFile()
        }
    }

    private fun InputStream.fill(bytes: ByteArray, count: Int) {
        var done = 0
        while (done < count) {
            val read = read(bytes, done, count - done)
            if (read < 0) throw EOFException()
            done += read
        }
    }

    private fun ByteArray.text(start: Int, size: Int): String {
        var end = start
        while (end < start + size && this[end] != 0.toByte()) end++
        return String(this, start, end - start, Charsets.UTF_8)
    }
}
