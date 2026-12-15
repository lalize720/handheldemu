package dev.handheldemu

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Rect
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import android.os.Handler
import android.os.Looper
import android.view.SurfaceHolder
import java.io.File

/**
 * Runs the core at its native frame rate, draws each frame to the surface and
 * streams audio. Input is read from [buttons], which the UI thread updates.
 */
class EmulatorThread(
    private val core: NativeCore,
    private val holder: SurfaceHolder,
    private val buttons: () -> Int,
    private val screenArea: (Int, Int) -> Rect,
    private val onMessage: (String) -> Unit,
) : Thread("emulator") {

    @Volatile private var running = true
    @Volatile var paused = false

    /** While true the game runs at [FAST_FORWARD_SPEED]x and audio is muted. */
    @Volatile var fastForward = false

    // Save-state requests are carried out between frames on this thread.
    @Volatile private var pendingSave: Pair<File, String>? = null
    @Volatile private var pendingLoad: Pair<File, String>? = null
    private val mainHandler = Handler(Looper.getMainLooper())

    /** [label] names the slot in the confirmation message, e.g. "slot 2". */
    fun requestSaveState(file: File, label: String) { pendingSave = file to label }
    fun requestLoadState(file: File, label: String) { pendingLoad = file to label }

    private val pixels = IntArray(core.width * core.height)
    private val bitmap = Bitmap.createBitmap(core.width, core.height, Bitmap.Config.ARGB_8888)
    private val paint = Paint().apply { isFilterBitmap = false }
    private val audioBuffer = ShortArray(8192)

    fun shutdown() {
        running = false
        interrupt()
        join(1000)
    }

    override fun run() {
        val audio = createAudioTrack()
        audio?.play()
        val frameNanos = (1_000_000_000.0 / core.framesPerSecond).toLong()
        var next = System.nanoTime()
        try {
            while (running) {
                if (paused) {
                    sleep(16)
                    next = System.nanoTime()
                    continue
                }
                handleStateRequests()
                // Fast-forward runs several frames per displayed frame and drops their sound.
                val frames = if (fastForward) FAST_FORWARD_SPEED else 1
                for (i in 0 until frames) {
                    core.runFrame(buttons(), pixels)
                    var n = core.drainAudio(audioBuffer)
                    while (n > 0) {
                        if (frames == 1) audio?.write(audioBuffer, 0, n, AudioTrack.WRITE_NON_BLOCKING)
                        n = if (n == audioBuffer.size) core.drainAudio(audioBuffer) else 0
                    }
                }
                draw()

                next += frameNanos
                val wait = next - System.nanoTime()
                if (wait > 0) {
                    sleep(wait / 1_000_000, (wait % 1_000_000).toInt())
                } else if (wait < -frameNanos * 5) {
                    next = System.nanoTime()  // fell far behind; don't try to catch up
                }
            }
        } catch (_: InterruptedException) {
        } finally {
            audio?.release()
        }
    }

    private fun handleStateRequests() {
        pendingSave?.let { (file, label) ->
            pendingSave = null
            val message = try {
                file.parentFile?.mkdirs()
                file.writeBytes(core.saveState())
                "Saved to $label"
            } catch (e: Exception) {
                "Could not save state: ${e.message}"
            }
            mainHandler.post { onMessage(message) }
        }
        pendingLoad?.let { (file, label) ->
            pendingLoad = null
            val message = when {
                !file.exists() -> "Nothing saved in $label yet"
                core.loadState(file.readBytes()) -> "Loaded $label"
                else -> "The state in $label is from another game or version"
            }
            mainHandler.post { onMessage(message) }
        }
    }

    private fun draw() {
        bitmap.setPixels(pixels, 0, core.width, 0, 0, core.width, core.height)
        val canvas: Canvas = holder.lockCanvas() ?: return
        try {
            canvas.drawColor(Color.BLACK)
            canvas.drawBitmap(bitmap, null, screenArea(canvas.width, canvas.height), paint)
        } finally {
            holder.unlockCanvasAndPost(canvas)
        }
    }

    private fun createAudioTrack(): AudioTrack? {
        val rate = core.sampleRate
        val minSize = AudioTrack.getMinBufferSize(rate, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT)
        if (minSize <= 0) return null
        return AudioTrack.Builder()
            .setAudioAttributes(
                AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_GAME)
                    .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                    .build()
            )
            .setAudioFormat(
                AudioFormat.Builder()
                    .setSampleRate(rate)
                    .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO)
                    .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                    .build()
            )
            .setBufferSizeInBytes(maxOf(minSize, rate / 10 * 4))
            .setTransferMode(AudioTrack.MODE_STREAM)
            .build()
    }

    companion object {
        const val FAST_FORWARD_SPEED = 4
    }
}
