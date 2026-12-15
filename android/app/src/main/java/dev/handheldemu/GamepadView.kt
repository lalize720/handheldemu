package dev.handheldemu

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.min

/**
 * On-screen controls drawn over the game: d-pad, A/B, Start/Select and, for
 * GBA games, L/R shoulder buttons. Supports several fingers at once.
 */
class GamepadView(context: Context) : View(context) {

    var showShoulders = false
        set(value) { field = value; layoutControls(); invalidate() }

    /** Called with the new button mask whenever it changes. */
    var onButtonsChanged: (Int) -> Unit = {}

    /** Called when SAVE, LOAD or FF (one of the ACTION_ constants) is tapped. */
    var onAction: (Int) -> Unit = {}

    /** Draws the FF button as lit while fast-forward is on. */
    var fastForwardOn = false
        set(value) { field = value; invalidate() }

    private var touchButtons = 0
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0x55FFFFFF }
    private val pressedFill = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0xAAFFFFFF.toInt() }
    private val label = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = 0xDD000000.toInt()
        textAlign = Paint.Align.CENTER
        isFakeBoldText = true
    }

    private data class Control(val mask: Int, val text: String, val rect: RectF, val round: Boolean)
    private val controls = mutableListOf<Control>()
    private val dpad = RectF()

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) = layoutControls()

    private fun layoutControls() {
        controls.clear()
        val w = width.toFloat()
        val h = height.toFloat()
        if (w == 0f || h == 0f) return
        val unit = min(w, h) / 9f
        label.textSize = unit * 0.45f
        val portrait = h > w
        val baseY = if (portrait) h * 0.78f else h * 0.62f

        // D-pad on the left.
        val dpadSize = unit * 3.2f
        val dx = unit * 0.6f + dpadSize / 2
        dpad.set(dx - dpadSize / 2, baseY - dpadSize / 2, dx + dpadSize / 2, baseY + dpadSize / 2)

        // A and B on the right, diagonal like the original hardware.
        val r = unit * 0.75f
        val ax = w - unit * 1.1f
        val bx = ax - unit * 1.9f
        controls += Control(NativeCore.A, "A", RectF(ax - r, baseY - unit * 0.9f - r, ax + r, baseY - unit * 0.9f + r), true)
        controls += Control(NativeCore.B, "B", RectF(bx - r, baseY + unit * 0.1f - r, bx + r, baseY + unit * 0.1f + r), true)

        // Start / Select along the bottom centre.
        val sy = if (portrait) h - unit * 0.9f else h - unit * 0.7f
        val sw = unit * 1.6f
        val sh = unit * 0.55f
        controls += Control(NativeCore.SELECT, "SELECT", RectF(w / 2 - sw - unit * 0.2f, sy - sh / 2, w / 2 - unit * 0.2f, sy + sh / 2), false)
        controls += Control(NativeCore.START, "START", RectF(w / 2 + unit * 0.2f, sy - sh / 2, w / 2 + sw + unit * 0.2f, sy + sh / 2), false)

        // Emulator actions: save state, load state, fast-forward toggle.
        val ay = if (portrait) h * 0.58f else unit * 0.7f
        val aw = unit * 1.3f
        val ah = unit * 0.5f
        val labels = listOf(ACTION_SAVE to "SAVE", ACTION_LOAD to "LOAD", ACTION_FAST_FORWARD to "FF")
        for ((i, pair) in labels.withIndex()) {
            val cx = w / 2 + (i - 1) * (aw + unit * 0.2f)
            controls += Control(pair.first, pair.second, RectF(cx - aw / 2, ay - ah / 2, cx + aw / 2, ay + ah / 2), false)
        }

        if (showShoulders) {
            val ly = if (portrait) baseY - unit * 2.8f else unit * 0.8f
            val lw = unit * 2.2f
            controls += Control(NativeCore.L, "L", RectF(unit * 0.4f, ly - sh / 2, unit * 0.4f + lw, ly + sh / 2), false)
            controls += Control(NativeCore.R, "R", RectF(w - unit * 0.4f - lw, ly - sh / 2, w - unit * 0.4f, ly + sh / 2), false)
        }
    }

    override fun onDraw(canvas: Canvas) {
        // D-pad as a plus shape.
        val third = dpad.width() / 3
        val arms = listOf(
            NativeCore.UP to RectF(dpad.left + third, dpad.top, dpad.right - third, dpad.top + third),
            NativeCore.DOWN to RectF(dpad.left + third, dpad.bottom - third, dpad.right - third, dpad.bottom),
            NativeCore.LEFT to RectF(dpad.left, dpad.top + third, dpad.left + third, dpad.bottom - third),
            NativeCore.RIGHT to RectF(dpad.right - third, dpad.top + third, dpad.right, dpad.bottom - third),
        )
        canvas.drawRect(dpad.left + third, dpad.top + third, dpad.right - third, dpad.bottom - third, fill)
        for ((mask, rect) in arms) canvas.drawRect(rect, if (touchButtons and mask != 0) pressedFill else fill)

        for (c in controls) {
            val lit = touchButtons and c.mask != 0 || (c.mask == ACTION_FAST_FORWARD && fastForwardOn)
            val p = if (lit) pressedFill else fill
            if (c.round) canvas.drawOval(c.rect, p)
            else canvas.drawRoundRect(c.rect, c.rect.height() / 2, c.rect.height() / 2, p)
            canvas.drawText(c.text, c.rect.centerX(), c.rect.centerY() - (label.ascent() + label.descent()) / 2, label)
        }
    }

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(event: MotionEvent): Boolean {
        var mask = 0
        val action = event.actionMasked
        for (i in 0 until event.pointerCount) {
            val lifted = (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP) &&
                i == event.actionIndex
            if (lifted || action == MotionEvent.ACTION_CANCEL) continue
            mask = mask or hit(event.getX(i), event.getY(i))
        }
        if (mask != touchButtons) {
            val pressed = mask and touchButtons.inv()
            if (pressed != 0) performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY)
            val gameBits = mask and GAME_BUTTONS
            if (gameBits != touchButtons and GAME_BUTTONS) onButtonsChanged(gameBits)
            touchButtons = mask
            for (action in listOf(ACTION_SAVE, ACTION_LOAD, ACTION_FAST_FORWARD)) {
                if (pressed and action != 0) onAction(action)
            }
            invalidate()
        }
        return true
    }

    private fun hit(x: Float, y: Float): Int {
        // D-pad: pick direction(s) from the angle to its centre; diagonals allowed.
        val pad = RectF(dpad).apply { inset(-dpad.width() * 0.2f, -dpad.height() * 0.2f) }
        if (pad.contains(x, y)) {
            val cx = x - dpad.centerX()
            val cy = y - dpad.centerY()
            val dead = dpad.width() * 0.12f
            if (hypot(cx, cy) < dead) return 0
            var m = 0
            if (abs(cx) > dead && abs(cx) > abs(cy) * 0.4f) m = m or if (cx > 0) NativeCore.RIGHT else NativeCore.LEFT
            if (abs(cy) > dead && abs(cy) > abs(cx) * 0.4f) m = m or if (cy > 0) NativeCore.DOWN else NativeCore.UP
            return m
        }
        for (c in controls) {
            val slop = RectF(c.rect).apply { inset(-c.rect.width() * 0.15f, -c.rect.height() * 0.15f) }
            if (slop.contains(x, y)) return c.mask
        }
        return 0
    }

    companion object {
        private const val GAME_BUTTONS = 0x3FF
        const val ACTION_SAVE = 1 shl 16
        const val ACTION_LOAD = 1 shl 17
        const val ACTION_FAST_FORWARD = 1 shl 18
    }
}
