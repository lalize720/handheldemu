package dev.handheldemu

import android.app.Activity
import android.app.AlertDialog

/**
 * Turns technical errors into messages that say what happened and what to do next.
 * Shown in a dialog, which (unlike a toast) stays until the player has read it.
 */
object Problems {
    fun show(activity: Activity, title: String, message: String) {
        AlertDialog.Builder(activity)
            .setTitle(title)
            .setMessage(message)
            .setPositiveButton("OK", null)
            .show()
    }

    /** Before loading: archives have to be unpacked first. */
    fun archiveMessage(fileName: String): String? {
        val n = fileName.lowercase()
        if (!(n.endsWith(".zip") || n.endsWith(".7z") || n.endsWith(".rar"))) return null
        return "\"$fileName\" is a compressed archive. Unzip it first (most file manager apps can), then open " +
            "the .gb, .gbc or .gba file inside."
    }

    /** A ROM that failed to load. [detail] is the core's own error message. */
    fun romMessage(fileName: String, detail: String?): String {
        val d = detail ?: ""
        return when {
            d.contains("does not look like") ->
                (if (fileName.startsWith("one of")) "One of the games" else "\"$fileName\"") + " isn't a game Mnemo Emu can play. Choose a Game Boy (.gb), Game Boy Color (.gbc) " +
                    "or Game Boy Advance (.gba) file."
            d.contains("too small") ->
                "\"$fileName\" looks incomplete or damaged. Copy it to your phone again and retry."
            d.contains("Unsupported cartridge") ->
                "This game uses a cartridge chip that Mnemo Emu doesn't support yet ($d)."
            else -> "Mnemo Emu couldn't start \"$fileName\"." + if (d.isNotEmpty()) " ($d)" else ""
        }
    }

    const val UNREADABLE =
        "The file may have been moved or deleted, or Android no longer lets Mnemo Emu read it. " +
            "Choose it again from where it is now."

    /** A Wi‑Fi link that couldn't start. */
    fun networkMessage(e: Exception): String = when (e) {
        is java.net.SocketTimeoutException, is java.net.ConnectException, is java.net.NoRouteToHostException ->
            "Couldn't reach your friend's phone. Check that you're both on the same Wi‑Fi network, that your " +
                "friend tapped Host first, and that neither phone is using a VPN or mobile hotspot isolation."
        is java.net.BindException ->
            "Another app is already using the link connection. Close other copies of Mnemo Emu (or other " +
                "emulators) and try again."
        is java.net.SocketException ->
            "The connection to your friend's phone dropped. Make sure both phones stay on the same Wi‑Fi and try again."
        else -> (e.message ?: "The link couldn't start.") + " Try again, and check that you're both on the same Wi‑Fi."
    }

    /** A cheat code the core rejected. */
    fun cheatMessage(error: String) =
        "That code didn't work: $error. Check that it's typed exactly as written and that it's for this game."
}
