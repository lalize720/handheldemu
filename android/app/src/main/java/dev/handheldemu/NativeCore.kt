package dev.handheldemu

/** Thin wrapper around the C++ emulator core (see core/include/emu/core.h). */
class NativeCore private constructor(private var handle: Long) : AutoCloseable {

    val width: Int = nativeWidth(handle)
    val height: Int = nativeHeight(handle)
    val framesPerSecond: Double = nativeFps(handle)
    val sampleRate: Int = nativeSampleRate(handle)
    val systemName: String = nativeSystemName(handle)

    fun runFrame(buttons: Int, pixels: IntArray) = nativeRunFrame(handle, buttons, pixels)
    fun drainAudio(out: ShortArray): Int = nativeDrainAudio(handle, out)
    fun reset() = nativeReset(handle)

    /** Snapshot of the whole machine. Call only from the emulator thread. */
    fun saveState(): ByteArray = nativeSaveState(handle)

    /** Restores a snapshot; false if it belongs to another game or version. */
    fun loadState(data: ByteArray): Boolean = nativeLoadState(handle, data)

    /** Uses a BIOS dump the player supplied. Returns false if it doesn't fit this system. */
    fun loadBios(data: ByteArray): Boolean = nativeLoadBios(handle, data)

    /** True for GB/GBC, false for GBA: only games of the same family can be linked. */
    val isGameBoyFamily: Boolean get() = !systemName.contains("Advance")

    /** Connects a link cable to [other]; this game is player 1. False if they can't link. */
    fun link(other: NativeCore): Boolean = nativeLink(handle, other.handle)

    /** Disconnects the cable. Call before closing either game. */
    fun unlink(other: NativeCore) = nativeUnlink(handle, other.handle)

    /**
     * Network link play: the cartridge clock starts at [localSeconds] (local date and time,
     * counted like Unix time) and follows the game, so both phones see the same time.
     */
    fun setFixedClock(localSeconds: Long) = nativeSetFixedClock(handle, localSeconds)

    /**
     * Replaces the active cheats (each one or more code lines). Returns "" or a message
     * about the first cheat that couldn't be read. Call only from the emulator thread
     * while a game is running.
     */
    fun setCheats(codes: List<String>): String = nativeSetCheats(handle, codes.toTypedArray())

    /** "" if [code] is a cheat this game's system can use, otherwise what's wrong. */
    fun checkCheat(code: String): String = nativeCheckCheat(handle, code)

    /** Rewind: keep [seconds] of history; 0 turns it off. Call only from the emulator thread. */
    fun setRewind(seconds: Double) = nativeSetRewind(handle, seconds)

    /** Steps back a moment and copies that picture; false when there is no more history. */
    fun rewindStep(pixels: IntArray): Boolean = nativeRewindStep(handle, pixels)

    var saveRam: ByteArray
        get() = nativeGetSaveRam(handle)
        set(value) = nativeSetSaveRam(handle, value)

    override fun close() {
        if (handle != 0L) {
            nativeDestroy(handle)
            handle = 0L
        }
    }

    companion object {
        init {
            System.loadLibrary("handheldemu")
        }

        // Button bits, matching emu::Button in core.h.
        const val A = 1 shl 0
        const val B = 1 shl 1
        const val SELECT = 1 shl 2
        const val START = 1 shl 3
        const val RIGHT = 1 shl 4
        const val LEFT = 1 shl 5
        const val UP = 1 shl 6
        const val DOWN = 1 shl 7
        const val R = 1 shl 8
        const val L = 1 shl 9

        /** Runs two linked games for one frame in lockstep. Call only from the emulator thread. */
        fun runLinkedFrame(a: NativeCore, b: NativeCore, buttonsA: Int, buttonsB: Int, pixelsA: IntArray, pixelsB: IntArray) =
            nativeRunLinkedFrame(a.handle, b.handle, buttonsA, buttonsB, pixelsA, pixelsB)

        /** Creates a core for the ROM, or throws with a readable message. */
        fun open(rom: ByteArray, fileName: String): NativeCore {
            val error = arrayOfNulls<String>(1)
            val handle = nativeCreate(rom, fileName, error)
            if (handle == 0L) throw IllegalArgumentException(error[0] ?: "Could not load ROM")
            return NativeCore(handle)
        }

        @JvmStatic private external fun nativeCreate(rom: ByteArray, fileName: String, errorOut: Array<String?>): Long
        @JvmStatic private external fun nativeDestroy(handle: Long)
        @JvmStatic private external fun nativeWidth(handle: Long): Int
        @JvmStatic private external fun nativeHeight(handle: Long): Int
        @JvmStatic private external fun nativeFps(handle: Long): Double
        @JvmStatic private external fun nativeSampleRate(handle: Long): Int
        @JvmStatic private external fun nativeSystemName(handle: Long): String
        @JvmStatic private external fun nativeRunFrame(handle: Long, buttons: Int, pixels: IntArray)
        @JvmStatic private external fun nativeDrainAudio(handle: Long, out: ShortArray): Int
        @JvmStatic private external fun nativeGetSaveRam(handle: Long): ByteArray
        @JvmStatic private external fun nativeSetSaveRam(handle: Long, data: ByteArray)
        @JvmStatic private external fun nativeReset(handle: Long)
        @JvmStatic private external fun nativeSaveState(handle: Long): ByteArray
        @JvmStatic private external fun nativeLoadState(handle: Long, data: ByteArray): Boolean
        @JvmStatic private external fun nativeLoadBios(handle: Long, data: ByteArray): Boolean
        @JvmStatic private external fun nativeSetFixedClock(handle: Long, seconds: Long)
        @JvmStatic private external fun nativeSetCheats(handle: Long, codes: Array<String>): String
        @JvmStatic private external fun nativeCheckCheat(handle: Long, code: String): String
        @JvmStatic private external fun nativeSetRewind(handle: Long, seconds: Double)
        @JvmStatic private external fun nativeRewindStep(handle: Long, pixels: IntArray): Boolean
        @JvmStatic private external fun nativeLink(a: Long, b: Long): Boolean
        @JvmStatic private external fun nativeUnlink(a: Long, b: Long)
        @JvmStatic private external fun nativeRunLinkedFrame(a: Long, b: Long, buttonsA: Int, buttonsB: Int, pixelsA: IntArray, pixelsB: IntArray)
    }
}
