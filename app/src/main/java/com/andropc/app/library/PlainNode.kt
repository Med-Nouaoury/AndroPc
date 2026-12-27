package com.andropc.app.library

import java.io.File
import java.io.IOException
import java.nio.channels.SeekableByteChannel
import java.nio.file.FileVisitResult
import java.nio.file.Files
import java.nio.file.Path
import java.nio.file.SimpleFileVisitor
import java.nio.file.attribute.BasicFileAttributes

/** A file or folder that the app reaches by its path, such as a game that a setup program put into the Windows folder. */
class PlainNode(private val file: File) : FileNode {
    override val name: String get() = file.name
    override val isDirectory get() = file.isDirectory
    override val size get() = file.length()

    /** Without links, which lead out of the game. */
    override fun children() = file.listFiles().orEmpty().filterNot { Files.isSymbolicLink(it.toPath()) }.map(::PlainNode)

    override fun <T> read(block: (SeekableByteChannel) -> T): T = Files.newByteChannel(file.toPath()).use(block)
}

/**
 * Deletes a file, or a folder with all that is in it. Unlike Kotlin's own function it deletes links and not what they
 * lead to: links in the Windows folder lead to the player's own files.
 */
@Throws(IOException::class)
fun deleteTree(root: File) {
    if (!Files.exists(root.toPath(), java.nio.file.LinkOption.NOFOLLOW_LINKS)) return
    Files.walkFileTree(root.toPath(), object : SimpleFileVisitor<Path>() {
        override fun visitFile(file: Path, attributes: BasicFileAttributes): FileVisitResult {
            Files.delete(file)
            return FileVisitResult.CONTINUE
        }

        override fun postVisitDirectory(folder: Path, problem: IOException?): FileVisitResult {
            if (problem != null) throw problem
            Files.delete(folder)
            return FileVisitResult.CONTINUE
        }
    })
}
