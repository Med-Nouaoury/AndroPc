package com.andropc.app.library

import com.andropc.app.pe.CpuArch
import org.json.JSONArray
import org.json.JSONException
import org.json.JSONObject
import java.io.File
import java.io.IOException
import java.nio.file.Files
import java.nio.file.StandardCopyOption

data class Game(val id: String, val title: String, val folderUri: String, val scan: GameScan) {
    /** By a setup program, into the app's own Windows folder. */
    val isInstalled get() = folderUri.startsWith("file:")
}

/** The user's games, kept in one JSON file. Not thread-safe: call it from one place at a time. */
class GameLibrary(private val file: File) {
    @Throws(IOException::class)
    fun load(): List<Game> {
        if (!file.exists()) return emptyList()
        try {
            val array = JSONObject(file.readText()).getJSONArray("games")
            return List(array.length()) { fromJson(array.getJSONObject(it)) }
        } catch (e: JSONException) {
            throw IOException("game list is damaged", e)
        } catch (e: IllegalArgumentException) {
            throw IOException("game list is damaged", e)
        }
    }

    @Throws(IOException::class)
    fun save(games: List<Game>) {
        val json = JSONObject()
            .put("version", 1)
            .put("games", JSONArray(games.map(::toJson)))
        val temp = File(file.path + ".tmp")
        temp.writeText(json.toString())
        // Replace in one step, so a crash never leaves half a list.
        Files.move(
            temp.toPath(), file.toPath(),
            StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE,
        )
    }

    private fun toJson(game: Game): JSONObject = JSONObject()
        .put("id", game.id)
        .put("title", game.title)
        .put("folder", game.folderUri)
        .put("exe", game.scan.executable)
        .put("exes", JSONArray(game.scan.executables))
        .put("arch", game.scan.arch.name)
        .put("apis", JSONArray(game.scan.apis.map { it.name }))
        .put("apisGuessed", game.scan.apisGuessed)
        .putOpt("engine", game.scan.engine?.name)
        .put("antiCheat", JSONArray(game.scan.antiCheat.map { it.name }))
        .put("dotNet", game.scan.isDotNet)
        .putOpt("bytes", game.scan.bytes)

    private fun fromJson(o: JSONObject) = Game(
        id = o.getString("id"),
        title = o.getString("title"),
        folderUri = o.getString("folder"),
        scan = GameScan(
            executable = o.getString("exe"),
            executables = o.getJSONArray("exes").strings(),
            arch = CpuArch.valueOf(o.getString("arch")),
            apis = o.getJSONArray("apis").strings().mapTo(sortedSetOf()) { GraphicsApi.valueOf(it) },
            apisGuessed = o.getBoolean("apisGuessed"),
            engine = if (o.has("engine")) GameEngine.valueOf(o.getString("engine")) else null,
            antiCheat = o.getJSONArray("antiCheat").strings().mapTo(sortedSetOf()) { AntiCheat.valueOf(it) },
            isDotNet = o.getBoolean("dotNet"),
            bytes = if (o.has("bytes")) o.getLong("bytes") else null,
        ),
    )

    private fun JSONArray.strings() = List(length()) { getString(it) }
}
