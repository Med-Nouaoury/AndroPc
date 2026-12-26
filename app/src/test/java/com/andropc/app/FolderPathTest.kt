package com.andropc.app

import com.andropc.app.library.folderPath
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class FolderPathTest {
    @Test
    fun findsFoldersOnThePhoneAndOnCards() {
        assertEquals("/storage/emulated/0/Games/GTA IV", folderPath("primary:Games/GTA IV"))
        assertEquals("/storage/emulated/0", folderPath("primary:"))
        assertEquals("/storage/1A2B-3C4D/pc", folderPath("1A2B-3C4D:pc"))
        assertEquals("/storage/emulated/0/Download/a:b", folderPath("raw:/storage/emulated/0/Download/a:b"))
    }

    @Test
    fun refusesOtherPlaces() {
        assertNull(folderPath("msd:1000"))
        assertNull(folderPath("raw:/data/data/com.andropc.app"))
        assertNull(folderPath("primary:a/../../../data"))
        assertNull(folderPath("something"))
    }
}
