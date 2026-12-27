package com.andropc.app.library

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.ImageDecoder
import android.net.Uri
import com.andropc.app.pe.PeAnalyzer
import java.io.File
import java.io.IOException

/** What a game looks like in the library. */
class Cover(
    /** Chosen by the player. */
    val picture: Bitmap?,
    /** From the game's own program. */
    val icon: Bitmap?,
) {
    /** The strongest color in it, or null when it is gray. */
    val tint: Int? = (picture ?: icon)?.let(::strongestColor)
}

/** Keeps the pictures of games. Call it off the main thread. */
class Covers(private val context: Context) {
    private val folder = File(context.filesDir, "covers")

    fun load(gameId: String) = Cover(decode(picture(gameId)), decode(icon(gameId)))

    /** False when [takeIcon] has not looked at this game yet. */
    fun hasLooked(gameId: String) = icon(gameId).exists()

    /** Takes the largest icon of the game's first programs. An empty file means that none has one. */
    fun takeIcon(gameId: String, root: FileNode, scan: GameScan) {
        val best = (listOf(scan.executable) + scan.executables.filterNot(GameScanner::isHelper)).distinct().take(4)
            .mapNotNull { path ->
                try {
                    root.find(path)?.read(PeAnalyzer::icon)
                } catch (_: IOException) {
                    null
                }
            }
            .mapNotNull { bytes -> BitmapFactory.decodeByteArray(bytes, 0, bytes.size)?.let { bytes to it.width } }
            .maxByOrNull { it.second }?.first
        folder.mkdirs()
        icon(gameId).writeBytes(best ?: ByteArray(0))
    }

    @Throws(IOException::class)
    fun choosePicture(gameId: String, from: Uri) {
        val bitmap = ImageDecoder.decodeBitmap(ImageDecoder.createSource(context.contentResolver, from)) { decoder, info, _ ->
            decoder.allocator = ImageDecoder.ALLOCATOR_SOFTWARE
            val scale = minOf(1.0, LONG_SIDE.toDouble() / maxOf(info.size.width, info.size.height))
            decoder.setTargetSize(maxOf(1, (info.size.width * scale).toInt()), maxOf(1, (info.size.height * scale).toInt()))
        }
        folder.mkdirs()
        picture(gameId).outputStream().use { bitmap.compress(Bitmap.CompressFormat.JPEG, 90, it) }
    }

    fun removePicture(gameId: String) {
        picture(gameId).delete()
    }

    fun forget(gameId: String) {
        picture(gameId).delete()
        icon(gameId).delete()
    }

    private fun picture(gameId: String) = File(folder, "$gameId.jpg")
    private fun icon(gameId: String) = File(folder, "$gameId.ico")
    private fun decode(file: File) = if (file.length() > 0) BitmapFactory.decodeFile(file.path) else null

    private companion object {
        const val LONG_SIDE = 900
    }
}

private fun strongestColor(bitmap: Bitmap): Int? {
    val small = Bitmap.createScaledBitmap(bitmap, 24, 24, true)
    val pixels = IntArray(24 * 24).also { small.getPixels(it, 0, 24, 0, 0, 24, 24) }
    return strongestColor(pixels)
}

/** The average of the most colorful kind of color, in twelve kinds around the color circle. */
internal fun strongestColor(pixels: IntArray): Int? {
    val weight = FloatArray(12)
    val sums = Array(12) { FloatArray(3) }
    for (pixel in pixels) {
        val r = (pixel shr 16 and 0xFF) / 255f
        val g = (pixel shr 8 and 0xFF) / 255f
        val b = (pixel and 0xFF) / 255f
        val high = maxOf(r, g, b)
        val spread = high - minOf(r, g, b)
        if (pixel ushr 24 < 128 || spread < 0.15f) continue
        val hue = when (high) {
            r -> ((g - b) / spread + 6) % 6
            g -> (b - r) / spread + 2
            else -> (r - g) / spread + 4
        }
        val kind = (hue * 2).toInt().coerceIn(0, 11)
        weight[kind] += spread
        sums[kind][0] += r * spread
        sums[kind][1] += g * spread
        sums[kind][2] += b * spread
    }
    val best = weight.indices.maxBy { weight[it] }
    if (weight[best] == 0f) return null
    val (r, g, b) = sums[best].map { (it / weight[best] * 255 + 0.5f).toInt().coerceIn(0, 255) }
    return (0xFF shl 24) or (r shl 16) or (g shl 8) or b
}
