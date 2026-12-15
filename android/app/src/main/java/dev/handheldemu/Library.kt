package dev.handheldemu

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.provider.DocumentsContract
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/** One game in the library. [fileName] is the key used for save files and save states. */
data class Game(
    val uri: String,
    val fileName: String,
    val title: String,
    val system: String,      // "GB", "GBC" or "GBA"
    val size: Long,
    var lastPlayed: Long = 0,
    var favourite: Boolean = false,
)

/**
 * The game library: ROM folders the player picked (persisted with SAF permissions),
 * plus single files opened through the picker. Stored as JSON in the app's files dir.
 * Only the ROM header is read while scanning, so large folders scan quickly.
 */
class Library(private val context: Context) {

    private val file = File(context.filesDir, "library.json")
    val folders = mutableListOf<String>()
    private val games = linkedMapOf<String, Game>()

    init { load() }

    @Synchronized
    fun all(): List<Game> = games.values.toList()

    /** Recently played first, then by title. */
    @Synchronized
    fun sorted(query: String = ""): List<Game> {
        val q = query.trim().lowercase()
        return games.values
            .filter { q.isEmpty() || it.title.lowercase().contains(q) || it.fileName.lowercase().contains(q) }
            .sortedWith(compareByDescending<Game> { it.lastPlayed }.thenBy { it.title.lowercase() })
    }

    @Synchronized
    fun get(uri: String): Game? = games[uri]

    @Synchronized
    fun addFolder(uri: Uri) {
        takePermission(uri)
        if (uri.toString() !in folders) folders.add(uri.toString())
        save()
    }

    @Synchronized
    fun removeFolder(uri: String) {
        folders.remove(uri)
        try {
            context.contentResolver.releasePersistableUriPermission(Uri.parse(uri), Intent.FLAG_GRANT_READ_URI_PERMISSION)
        } catch (_: Exception) {}
        games.values.removeAll { it.uri.startsWith(folderDocPrefix(uri)) }
        save()
    }

    /** Adds (or refreshes) one file, e.g. opened with the single-file picker. */
    @Synchronized
    fun addFile(uri: Uri, fileName: String, header: ByteArray, size: Long): Game {
        takePermission(uri)
        val old = games[uri.toString()]
        val game = makeGame(uri.toString(), fileName, header, size)?.also { it.lastPlayed = old?.lastPlayed ?: 0; it.favourite = old?.favourite ?: false }
            ?: Game(uri.toString(), fileName, fileName.substringBeforeLast('.'), "?", size, old?.lastPlayed ?: 0, old?.favourite ?: false)
        games[game.uri] = game
        save()
        return game
    }

    @Synchronized
    fun markPlayed(uri: String) {
        games[uri]?.lastPlayed = System.currentTimeMillis()
        save()
    }

    @Synchronized
    fun setFavourite(uri: String, on: Boolean) {
        games[uri]?.favourite = on
        save()
    }

    @Synchronized
    fun remove(uri: String) {
        games.remove(uri)
        save()
    }

    /**
     * Rescans every folder (recursively). Games that disappeared from a folder are dropped;
     * play history is kept for games that are still there. Runs on a background thread.
     * Returns the number of games found in folders.
     */
    fun rescan(): Int {
        var found = 0
        val seen = HashSet<String>()
        val updated = HashMap<String, Game>()
        val folderList = synchronized(this) { folders.toList() }
        for (folder in folderList) {
            val tree = Uri.parse(folder)
            val rootId = try { DocumentsContract.getTreeDocumentId(tree) } catch (_: Exception) { continue }
            val stack = ArrayDeque<String>().apply { add(rootId) }
            var visited = 0
            while (stack.isNotEmpty() && visited < 5000) {
                val docId = stack.removeLast()
                visited++
                val children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, docId)
                val cursor = try {
                    context.contentResolver.query(children, arrayOf(
                        DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                        DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                        DocumentsContract.Document.COLUMN_MIME_TYPE,
                        DocumentsContract.Document.COLUMN_SIZE), null, null, null)
                } catch (_: Exception) { null } ?: continue
                cursor.use { c ->
                    while (c.moveToNext()) {
                        val id = c.getString(0)
                        val name = c.getString(1) ?: continue
                        if (c.getString(2) == DocumentsContract.Document.MIME_TYPE_DIR) { stack.add(id); continue }
                        if (!isRomName(name)) continue
                        val uri = DocumentsContract.buildDocumentUriUsingTree(tree, id)
                        val key = uri.toString()
                        seen.add(key)
                        found++
                        val size = if (c.isNull(3)) 0L else c.getLong(3)
                        val old = get(key)
                        if (old != null && old.size == size && old.fileName == name) continue
                        val header = readHeader(uri) ?: continue
                        makeGame(key, name, header, size)?.let { updated[key] = it }
                    }
                }
            }
        }
        synchronized(this) {
            for ((key, g) in updated) {
                if (folders.none { key.startsWith(folderDocPrefix(it)) }) continue  // folder removed mid-scan
                g.lastPlayed = games[key]?.lastPlayed ?: 0
                g.favourite = games[key]?.favourite ?: false
                games[key] = g
            }
            // Drop folder games that are gone; keep single files opened with the picker.
            games.values.removeAll { g -> folderList.any { g.uri.startsWith(folderDocPrefix(it)) } && g.uri !in seen }
            save()
        }
        return found
    }

    fun readHeader(uri: Uri): ByteArray? = try {
        context.contentResolver.openInputStream(uri)?.use { s ->
            val buf = ByteArray(HEADER_BYTES)
            var n = 0
            while (n < buf.size) { val r = s.read(buf, n, buf.size - n); if (r < 0) break; n += r }
            buf.copyOf(n)
        }
    } catch (_: Exception) { null }

    private fun takePermission(uri: Uri) {
        try {
            context.contentResolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION)
        } catch (_: Exception) {
            // Some providers don't offer persistable access; the game then works until reboot.
        }
    }

    /** Document URIs built from a tree start with the tree URI followed by "/document/". */
    private fun folderDocPrefix(folder: String) = "$folder/document/"

    private fun load() {
        if (!file.exists()) return
        try {
            val o = JSONObject(file.readText())
            o.optJSONArray("folders")?.let { a -> for (i in 0 until a.length()) folders.add(a.getString(i)) }
            o.optJSONArray("games")?.let { a ->
                for (i in 0 until a.length()) {
                    val g = a.getJSONObject(i)
                    val game = Game(g.getString("uri"), g.getString("file"), g.getString("title"),
                        g.getString("system"), g.optLong("size"), g.optLong("played"), g.optBoolean("fav"))
                    games[game.uri] = game
                }
            }
        } catch (_: Exception) {
            // A corrupt library file just means starting with an empty list.
        }
    }

    private fun save() {
        val a = JSONArray()
        for (g in games.values) a.put(JSONObject().apply {
            put("uri", g.uri); put("file", g.fileName); put("title", g.title)
            put("system", g.system); put("size", g.size); put("played", g.lastPlayed); put("fav", g.favourite)
        })
        val o = JSONObject().put("folders", JSONArray(folders)).put("games", a)
        val tmp = File(file.path + ".tmp")
        tmp.writeText(o.toString())
        tmp.renameTo(file)
    }

    companion object {
        const val HEADER_BYTES = 0x150

        fun isRomName(name: String): Boolean {
            val n = name.lowercase()
            return n.endsWith(".gb") || n.endsWith(".gbc") || n.endsWith(".gba")
        }

        /** Builds a Game from the ROM header, or null if it isn't a GB/GBC/GBA ROM. */
        fun makeGame(uri: String, fileName: String, h: ByteArray, size: Long): Game? {
            val fallback = fileName.substringBeforeLast('.')
            // GBA: fixed value 0x96 at 0xB2, title at 0xA0 (12 bytes).
            if (h.size >= 0xC0 && (h[0xB2].toInt() and 0xFF) == 0x96) {
                return Game(uri, fileName, niceTitle(ascii(h, 0xA0, 12), fallback), "GBA", size)
            }
            // GB/GBC: title at 0x134; CGB flag at 0x143.
            if (h.size >= 0x150) {
                val cgb = (h[0x143].toInt() and 0x80) != 0
                val title = ascii(h, 0x134, if (cgb) 15 else 16)
                return Game(uri, fileName, niceTitle(title, fallback), if (cgb) "GBC" else "GB", size)
            }
            return null
        }

        private fun ascii(h: ByteArray, start: Int, len: Int): String {
            val sb = StringBuilder()
            for (i in start until start + len) {
                val c = h[i].toInt() and 0xFF
                if (c == 0) break
                if (c in 0x20..0x7E) sb.append(c.toChar())
            }
            return sb.toString().trim()
        }

        /**
         * Header titles are short and upper case ("POKEMON RUBY" style); the file name is usually
         * nicer, so use it unless it looks like a dump code. Header title is the fallback.
         */
        private fun niceTitle(header: String, fileName: String): String {
            val clean = fileName.replace(Regex("\\s*[\\[(].*?[\\])]"), "").replace('_', ' ').trim()
            return when {
                clean.length >= 3 && !Regex("^\\d+$").matches(clean) -> clean
                header.isNotEmpty() -> header
                else -> fileName
            }
        }
    }
}
