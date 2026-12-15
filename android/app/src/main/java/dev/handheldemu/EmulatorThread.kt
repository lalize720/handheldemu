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
 *
 * With a [partner], the two games are linked by a cable and run in lockstep. Both are
 * drawn ([screenArea] gets the player index, 0 or 1); input and sound go to [activePlayer].
 *
 * With [net], the partner game is also played by another phone (see [NetLink]): this
 * phone's buttons drive player [NetPlay.localPlayer], the other phone's drive the
 * other one, and only the local player's game is shown and heard.
 */
class EmulatorThread(
    private val core: NativeCore,
    private val holder: SurfaceHolder,
    private val buttons: () -> Int,
    private val screenArea: (Int, Int, Int) -> Rect,
    private val screen: ScreenSettings,
    private val partner: NativeCore? = null,
    private val net: NetPlay? = null,
    private val onMessage: (String) -> Unit,
) : Thread("emulator") {

    /** Linked play: which game gets the controls and plays its sound (0 or 1). */
    @Volatile var activePlayer = 0

    @Volatile private var running = true
    @Volatile var paused = false

    /** While true the game runs at [FAST_FORWARD_SPEED]x and audio is muted. */
    @Volatile var fastForward = false

    /** While true the game runs backwards (single games only), silently. */
    @Volatile var rewinding = false
    private var rewindEndShown = false

    @Volatile private var pendingRewind: Double? = null
    /** Sets how many seconds of history to keep (0 = rewind off); clears the history. */
    fun requestRewind(seconds: Double) { pendingRewind = seconds }

    // Save-state requests are carried out between frames on this thread.
    @Volatile private var pendingSave: Pair<File, String>? = null
    @Volatile private var pendingLoad: Pair<File, String>? = null
    private val mainHandler = Handler(Looper.getMainLooper())

    /** [label] names the slot in the confirmation message, e.g. "slot 2". */
    fun requestSaveState(file: File, label: String) { pendingSave = file to label }
    fun requestLoadState(file: File, label: String) { pendingLoad = file to label }

    // Cheat changes are applied between frames too.
    @Volatile private var pendingCheats: Pair<NativeCore, List<String>>? = null
    fun requestCheats(target: NativeCore, codes: List<String>) { pendingCheats = target to codes }

    private val pixels = IntArray(core.width * core.height)
    private val shown = IntArray(core.width * core.height)
    private val pixels2 = partner?.let { IntArray(it.width * it.height) }
    private val shown2 = partner?.let { IntArray(it.width * it.height) }
    private val bitmap2 = partner?.let { Bitmap.createBitmap(it.width, it.height, Bitmap.Config.ARGB_8888) }
    private val colors2 = ColorProcessor()
    private val activePaint = Paint().apply {
        style = Paint.Style.STROKE
        strokeWidth = 6f
        color = Color.rgb(0xFF, 0xC1, 0x07)
    }

    /** Asks for the last frame to be drawn again (e.g. after screen options change while paused). */
    @Volatile var redrawRequested = false
    private val bitmap = Bitmap.createBitmap(core.width, core.height, Bitmap.Config.ARGB_8888)
    private val paint = Paint()
    private val gridPaint = Paint().apply { color = 0x000000; alpha = 70 }
    private val colors = ColorProcessor()
    private val systemName = core.systemName
    private val audioBuffer = ShortArray(8192)

    fun shutdown() {
        running = false
        interrupt()
        join(1000)
    }

    private var audio: AudioTrack? = null

    override fun run() {
        val audio = createAudioTrack()
        this.audio = audio
        audio?.play()
        val frameNanos = (1_000_000_000.0 / core.framesPerSecond).toLong()
        var next = System.nanoTime()
        try {
            while (running) {
                if (paused) {
                    if (redrawRequested) { redrawRequested = false; draw() }
                    sleep(16)
                    next = System.nanoTime()
                    continue
                }
                handleStateRequests()
                if (rewinding && partner == null && net == null) {
                    if (!core.rewindStep(pixels)) {
                        if (!rewindEndShown) mainHandler.post { onMessage("Can't rewind any further") }
                        rewindEndShown = true
                    }
                    playAudio(core, audio, false)
                    draw()
                    next += frameNanos
                    val wait = next - System.nanoTime()
                    if (wait > 0) sleep(wait / 1_000_000, (wait % 1_000_000).toInt())
                    else if (wait < -frameNanos * 5) next = System.nanoTime()
                    continue
                }
                rewindEndShown = false
                // Fast-forward runs several frames per displayed frame and drops their sound.
                val frames = if (fastForward && net == null) FAST_FORWARD_SPEED else 1
                if (net != null) {
                    if (!runNetFrame(net)) break
                    draw()
                    next += frameNanos
                    val wait = next - System.nanoTime()
                    if (wait > 0) sleep(wait / 1_000_000, (wait % 1_000_000).toInt())
                    else if (wait < -frameNanos * 5) next = System.nanoTime()
                    continue
                }
                for (i in 0 until frames) {
                    val p = partner
                    if (p == null) {
                        core.runFrame(buttons(), pixels)
                    } else {
                        val b = buttons()
                        val active = activePlayer
                        NativeCore.runLinkedFrame(core, p, if (active == 0) b else 0, if (active == 1) b else 0,
                            pixels, pixels2!!)
                    }
                    playAudio(core, audio, frames == 1 && (p == null || activePlayer == 0))
                    if (p != null) playAudio(p, audio, frames == 1 && activePlayer == 1)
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

    /**
     * One frame of network link play. Returns false when the link has ended (the
     * other phone left or the connection dropped); [NetPlay.onEnded] is told why.
     */
    private fun runNetFrame(n: NetPlay): Boolean {
        val link = n.link
        val frame = n.frame
        // Buttons pressed now count DELAY_FRAMES later on both phones.
        val pressed = buttons()
        link.sendInput(frame + NetLink.DELAY_FRAMES, pressed)
        n.pending.addLast(pressed)
        val local = if (frame >= NetLink.DELAY_FRAMES) n.pending.removeFirst() else 0
        var remote = 0
        if (frame >= NetLink.DELAY_FRAMES) {
            var waited = 0L
            while (true) {
                val r = try { link.takeInput(frame, 100) } catch (e: java.io.IOException) {
                    end(n, e.message ?: "The link broke"); return false
                }
                if (r != null) { remote = r; break }
                if (!running) return false
                if (link.closed) {
                    end(n, if (link.partnerLeft) "Your friend ended the link" else "Lost the connection to your friend")
                    return false
                }
                waited += 100
                if (waited == 2000L) mainHandler.post { onMessage("Waiting for your friend…") }
            }
        }
        val p = partner!!
        val b0 = if (n.localPlayer == 0) local else remote
        val b1 = if (n.localPlayer == 1) local else remote
        NativeCore.runLinkedFrame(core, p, b0, b1, pixels, pixels2!!)
        playAudio(core, audio, n.localPlayer == 0)
        playAudio(p, audio, n.localPlayer == 1)
        n.frame = frame + 1

        // Check now and then that both phones still see the same pictures.
        if (frame % NetLink.HASH_INTERVAL == 0) {
            var h = -0x340d631b7bdddcdbL
            for (px in pixels) h = (h xor px.toLong()) * 0x100000001b3L
            for (px in pixels2) h = (h xor px.toLong()) * 0x100000001b3L
            n.localHashes[frame] = h
            link.sendHash(frame, h)
        }
        val it = n.localHashes.entries.iterator()
        while (it.hasNext()) {
            val (f, h) = it.next()
            val theirs = link.takeHash(f) ?: continue
            it.remove()
            if (theirs != h && !n.desyncReported) {
                n.desyncReported = true
                mainHandler.post { onMessage("The two phones' games went out of step. Restart the link to fix it.") }
            }
        }
        return true
    }

    private fun end(n: NetPlay, reason: String) {
        running = false
        mainHandler.post { n.onEnded(reason) }
    }

    private fun handleStateRequests() {
        pendingRewind?.let {
            pendingRewind = null
            core.setRewind(it)
        }
        pendingCheats?.let { (target, codes) ->
            pendingCheats = null
            val error = target.setCheats(codes)
            if (error.isNotEmpty()) mainHandler.post { onMessage(error) }
        }
        pendingSave?.let { (file, label) ->
            pendingSave = null
            val message = try {
                file.parentFile?.mkdirs()
                file.writeBytes(core.saveState())
                savePicture(Saves.pictureFor(file))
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

    /**
     * Writes the last drawn frame (with the player's colour settings) as a PNG; shown in the
     * library and next to save slots. Call on this thread, or after [shutdown].
     */
    fun savePicture(file: File) {
        try {
            file.parentFile?.mkdirs()
            val mine = if (net?.localPlayer == 1) bitmap2 ?: bitmap else bitmap
            val tmp = File(file.path + ".tmp")
            tmp.outputStream().use { mine.compress(Bitmap.CompressFormat.PNG, 100, it) }
            tmp.renameTo(file)
        } catch (_: Exception) {
            // A missing screenshot only means the library shows a placeholder.
        }
    }

    /** Drains [c]'s sound; plays it if [play], otherwise drops it. */
    private fun playAudio(c: NativeCore, audio: AudioTrack?, play: Boolean) {
        var n = c.drainAudio(audioBuffer)
        while (n > 0) {
            if (play) audio?.write(audioBuffer, 0, n, AudioTrack.WRITE_NON_BLOCKING)
            n = if (n == audioBuffer.size) c.drainAudio(audioBuffer) else 0
        }
    }

    private fun draw() {
        colors.configure(systemName, screen)
        colors.process(pixels, shown)
        bitmap.setPixels(shown, 0, core.width, 0, 0, core.width, core.height)
        val p = partner
        if (p != null) {
            colors2.configure(p.systemName, screen)
            colors2.process(pixels2!!, shown2!!)
            bitmap2!!.setPixels(shown2, 0, p.width, 0, 0, p.width, p.height)
        }
        val filter = screen.filter
        val canvas: Canvas = holder.lockCanvas() ?: return
        try {
            canvas.drawColor(Ui.NAVY)
            paint.isFilterBitmap = filter == ScreenFilter.SMOOTH
            if (net != null) {
                // Network link: show only this phone's game.
                val mine = net.localPlayer == 1
                val dst = screenArea(canvas.width, canvas.height, net.localPlayer)
                canvas.drawBitmap(if (mine) bitmap2!! else bitmap, null, dst, paint)
                if (filter == ScreenFilter.LCD_GRID || filter == ScreenFilter.SCANLINES)
                    drawLines(canvas, dst, filter, if (mine) p!! else core)
                return
            }
            val dst = screenArea(canvas.width, canvas.height, 0)
            canvas.drawBitmap(bitmap, null, dst, paint)
            if (filter == ScreenFilter.LCD_GRID || filter == ScreenFilter.SCANLINES) drawLines(canvas, dst, filter, core)
            if (p != null) {
                val dst2 = screenArea(canvas.width, canvas.height, 1)
                canvas.drawBitmap(bitmap2!!, null, dst2, paint)
                if (filter == ScreenFilter.LCD_GRID || filter == ScreenFilter.SCANLINES) drawLines(canvas, dst2, filter, p)
                // Outline the game that has the controls.
                val a = if (activePlayer == 0) dst else dst2
                canvas.drawRect(a.left - 3f, a.top - 3f, a.right + 3f, a.bottom + 3f, activePaint)
            }
        } finally {
            holder.unlockCanvasAndPost(canvas)
        }
    }

    /** Dark lines between the game's pixels: rows only for scanlines, rows and columns for LCD grid. */
    private fun drawLines(canvas: Canvas, dst: Rect, filter: ScreenFilter, c: NativeCore) {
        val sy = dst.height().toFloat() / c.height
        val sx = dst.width().toFloat() / c.width
        if (sy < 3f) return  // too small to see; would only darken the picture
        val thick = maxOf(1f, sy / 4f)
        for (y in 1..c.height) {
            val py = dst.top + y * sy
            canvas.drawRect(dst.left.toFloat(), py - thick, dst.right.toFloat(), py, gridPaint)
        }
        if (filter == ScreenFilter.LCD_GRID) {
            val thickX = maxOf(1f, sx / 4f)
            for (x in 1..c.width) {
                val px = dst.left + x * sx
                canvas.drawRect(px - thickX, dst.top.toFloat(), px, dst.bottom.toFloat(), gridPaint)
            }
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

/**
 * State of a network link that outlives one [EmulatorThread] (the thread is restarted
 * when the app goes to the background and back). Player 1 is the host's game.
 */
class NetPlay(val link: NetLink, val localPlayer: Int, val onEnded: (String) -> Unit) {
    var frame = 0
    /** This phone's buttons waiting to take effect. */
    val pending = ArrayDeque<Int>()
    val localHashes = HashMap<Int, Long>()
    var desyncReported = false
}
