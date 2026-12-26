package com.andropc.app.library

import android.content.ContentResolver
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.provider.DocumentsContract
import android.provider.DocumentsContract.Document
import java.io.IOException
import java.nio.channels.SeekableByteChannel

/** A file or folder inside a folder the user picked with Android's file picker. */
class DocumentNode private constructor(
    private val resolver: ContentResolver,
    private val uri: Uri,
    override val name: String,
    override val isDirectory: Boolean,
    override val size: Long,
) : FileNode {

    override fun children(): List<FileNode> {
        val list = DocumentsContract.buildChildDocumentsUriUsingTree(uri, DocumentsContract.getDocumentId(uri))
        return query(list) { id, name, isDirectory, size ->
            DocumentNode(
                resolver, DocumentsContract.buildDocumentUriUsingTree(uri, id), name, isDirectory, size,
            )
        }
    }

    private fun <T> query(target: Uri, row: (String, String, Boolean, Long) -> T): List<T> =
        query(resolver, target, row)

    override fun <T> read(block: (SeekableByteChannel) -> T): T {
        val descriptor = guarded { resolver.openFileDescriptor(uri, "r") }
            ?: throw IOException("cannot open $name")
        return ParcelFileDescriptor.AutoCloseInputStream(descriptor).use { block(it.channel) }
    }

    companion object {
        private val columns = arrayOf(
            Document.COLUMN_DOCUMENT_ID,
            Document.COLUMN_DISPLAY_NAME,
            Document.COLUMN_MIME_TYPE,
            Document.COLUMN_SIZE,
        )

        fun fromTree(resolver: ContentResolver, tree: Uri): DocumentNode {
            val uri = DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree))
            return query(resolver, uri) { _, name, isDirectory, size ->
                DocumentNode(resolver, uri, name, isDirectory, size)
            }.firstOrNull() ?: throw IOException("folder is gone")
        }

        private fun <T> query(
            resolver: ContentResolver,
            target: Uri,
            row: (String, String, Boolean, Long) -> T,
        ): List<T> = guarded {
            val cursor = resolver.query(target, columns, null, null, null)
                ?: throw IOException("cannot list folder")
            cursor.use {
                buildList {
                    while (it.moveToNext()) {
                        val name = it.getString(1) ?: continue
                        add(row(it.getString(0), name, it.getString(2) == Document.MIME_TYPE_DIR, it.getLong(3)))
                    }
                }
            }
        }

        /** Storage providers report a missing file or lost permission with unchecked exceptions. */
        private fun <T> guarded(block: () -> T): T =
            try {
                block()
            } catch (e: SecurityException) {
                throw IOException(e)
            } catch (e: IllegalArgumentException) {
                throw IOException(e)
            } catch (e: IllegalStateException) {
                throw IOException(e)
            } catch (e: UnsupportedOperationException) {
                throw IOException(e)
            }
    }
}
