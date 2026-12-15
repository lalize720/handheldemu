package dev.handheldemu

import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/** One cheat: a name the player chose, its code lines, and whether it is on. */
data class Cheat(var name: String, var code: String, var enabled: Boolean)

/** The cheats saved for one game, kept in files/cheats/<rom file name>.json. */
class CheatList(dir: File, romName: String) {
    private val file = File(dir.apply { mkdirs() }, "$romName.json")
    val cheats: MutableList<Cheat> = load()

    /** The codes of the cheats that are on, for [NativeCore.setCheats]. */
    val activeCodes: List<String> get() = cheats.filter { it.enabled }.map { it.code }

    private fun load(): MutableList<Cheat> = try {
        if (!file.exists()) mutableListOf() else {
            val a = JSONArray(file.readText())
            MutableList(a.length()) { i ->
                val o = a.getJSONObject(i)
                Cheat(o.optString("name"), o.optString("code"), o.optBoolean("enabled", true))
            }
        }
    } catch (_: Exception) {
        mutableListOf()
    }

    fun save() {
        val a = JSONArray()
        for (c in cheats) a.put(JSONObject().put("name", c.name).put("code", c.code).put("enabled", c.enabled))
        file.writeText(a.toString(2))
    }
}
