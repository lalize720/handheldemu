package dev.handheldemu

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Rect
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import android.view.SurfaceHolder

/**
 * Runs the core at its native frame rate, draws each frame to the surface and
 * streams audio. Input is read from [buttons], which the UI thread updates.
 */
class EmulatorThread(
    private val core: NativeCore,
    private val holder: SurfaceHolder,
    private val buttons: () -> Int,
    private val screenArea: (Int, Int) -> Rect,
) : Thread("emulator") {

    @Volatile private var running = true
    @Volatile var paused = false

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
                core.runFrame(buttons(), pixels)
                val n = core.drainAudio(audioBuffer)
                if (n > 0) audio?.write(audioBuffer, 0, n, AudioTrack.WRITE_NON_BLOCKING)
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
}
