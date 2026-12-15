package dev.handheldemu

import android.content.Context
import java.io.File

/** Where per-game files live. Everything is keyed by the ROM's file name. */
object Saves {
    fun saveFile(c: Context, name: String) = File(File(c.filesDir, "saves").apply { mkdirs() }, "$name.sav")

    /** Screenshot of where the player left the game, shown in the library. */
    fun picture(c: Context, name: String) = File(File(c.filesDir, "pictures"), "$name.png")

    /** State written when leaving a game, so "Resume" carries on from that moment. */
    fun resumeState(c: Context, name: String) = File(File(c.filesDir, "states"), "$name.resume.state")

    /** A save state's screenshot sits next to it. */
    fun pictureFor(state: File) = File(state.path.removeSuffix(".state") + ".png")

    /** Save states for [name]: slots, the resume state and the pre-slot "name.state". */
    fun stateFiles(c: Context, name: String): List<File> =
        File(c.filesDir, "states").listFiles()?.filter {
            it.name == "$name.state" || it.name == "$name.resume.state" ||
                (it.name.startsWith("$name.slot") && it.name.endsWith(".state"))
        } ?: emptyList()

    /** The number of save slots the player made (not the resume state). */
    fun slotCount(c: Context, name: String) = stateFiles(c, name).count { !it.name.endsWith(".resume.state") }
}
