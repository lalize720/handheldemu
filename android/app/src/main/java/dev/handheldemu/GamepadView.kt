package dev.handheldemu

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.DashPathEffect
import android.graphics.Paint
import android.graphics.RectF
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.min

/**
 * On-screen controls drawn over the game: d-pad, A/B, Start/Select, L/R (GBA)
 * and the REW / FF / MENU actions (plus SAVE / LOAD when quick-save buttons are on). Supports several fingers at once.
 *
 * In edit mode the player drags controls to move them and pinches (or uses the
 * Smaller/Bigger buttons) to resize the selected one. Layouts are stored
 * separately for portrait and landscape.
 */
class GamepadView(context: Context, private val settings: ControlSettings) : View(context) {

    var showShoulders = false
        set(value) { field = value; layoutControls(); invalidate() }

    /** Called with the new button mask whenever it changes. */
    var onButtonsChanged: (Int) -> Unit = {}

    /** Called when SAVE, LOAD, FF or MENU (one of the ACTION_ constants) is tapped. */
    var onAction: (Int) -> Unit = {}

    /** Draws the FF button as lit while fast-forward is on. */
    var fastForwardOn = false

    /** Called with true when REW is pressed and false when it is let go. */
    var onRewind: (Boolean) -> Unit = {}
        set(value) { field = value; invalidate() }

    var editMode = false
        set(value) {
            field = value
            selected = null
            touchButtons = 0
            onButtonsChanged(0)
            invalidate()
        }

    private enum class Shape { DPAD, ROUND, PILL }

    private class Control(
        val id: String, val mask: Int, val text: String, val shape: Shape,
        val baseW: Float, val baseH: Float,  // in layout units
        var cx: Float = 0f, var cy: Float = 0f, var scale: Float = 1f,
    ) {
        val rect = RectF()
    }

    private val controls = mutableListOf<Control>()
    private var unit = 1f
    private var touchButtons = 0
    private var selected: Control? = null

    // Colours from the app icon: lavender d-pad and small buttons, gold A/B. Opacity is the player's setting.
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG)          // d-pad
    private val pressedFill = Paint(Paint.ANTI_ALIAS_FLAG)
    private val goldFill = Paint(Paint.ANTI_ALIAS_FLAG)      // A / B
    private val goldPressed = Paint(Paint.ANTI_ALIAS_FLAG)
    private val pillFill = Paint(Paint.ANTI_ALIAS_FLAG)      // Start, Select, L, R, REW, FF, MENU...
    private val pillPressed = Paint(Paint.ANTI_ALIAS_FLAG)
    private val label = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        textAlign = Paint.Align.CENTER
        isFakeBoldText = true
    }
    private val pillLabel = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        textAlign = Paint.Align.CENTER
        isFakeBoldText = true
    }
    private val outline = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = 3f
        color = 0xFFFFD54F.toInt()
        pathEffect = DashPathEffect(floatArrayOf(12f, 8f), 0f)
    }

    init { applyOpacity() }

    fun applyOpacity() {
        val a = settings.opacityPercent * 255 / 100
        val lit = minOf(255, a + 90)
        fun argb(alpha: Int, rgb: Int) = (alpha shl 24) or (rgb and 0xFFFFFF)
        fill.color = argb(a, Ui.LAVENDER)
        pressedFill.color = argb(lit, 0xFFFFFF)
        goldFill.color = argb(a, Ui.GOLD)
        goldPressed.color = argb(lit, 0xFFE58A)
        pillFill.color = argb(a * 2 / 3, Ui.LAVENDER)
        pillPressed.color = argb(lit, Ui.LAVENDER)
        label.color = argb(minOf(255, a + 140), 0x3A2C00)
        pillLabel.color = argb(minOf(255, a + 150), Ui.NAVY)
        invalidate()
    }

    private val orientationKey get() = if (height > width) "portrait" else "landscape"

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) = layoutControls()

    /** Rebuilds the controls, e.g. after the quick-save buttons are turned on or off. */
    fun relayout() {
        layoutControls()
        invalidate()
    }

    /** Builds the controls with their default places, then applies saved placements. */
    private fun layoutControls() {
        controls.clear()
        val w = width.toFloat()
        val h = height.toFloat()
        if (w == 0f || h == 0f) return
        unit = min(w, h) / 9f
        val portrait = h > w
        val baseY = if (portrait) h * 0.78f else h * 0.62f

        fun add(id: String, mask: Int, text: String, shape: Shape, bw: Float, bh: Float, x: Float, y: Float) {
            controls += Control(id, mask, text, shape, bw, bh, x / w, y / h)
        }
        add("dpad", 0, "", Shape.DPAD, 3.2f, 3.2f, unit * 0.6f + unit * 1.6f, baseY)
        val ax = w - unit * 1.1f
        add("a", NativeCore.A, "A", Shape.ROUND, 1.5f, 1.5f, ax, baseY - unit * 0.9f)
        add("b", NativeCore.B, "B", Shape.ROUND, 1.5f, 1.5f, ax - unit * 1.9f, baseY + unit * 0.1f)
        val sy = if (portrait) h - unit * 0.9f else h - unit * 0.7f
        add("select", NativeCore.SELECT, "SELECT", Shape.PILL, 1.6f, 0.55f, w / 2 - unit * 1.0f, sy)
        add("start", NativeCore.START, "START", Shape.PILL, 1.6f, 0.55f, w / 2 + unit * 1.0f, sy)
        val ay = if (portrait) h * 0.58f else unit * 0.7f
        val step = unit * 1.5f
        if (settings.quickSaveButtons) {
            add("rewind", ACTION_REWIND, "REW", Shape.PILL, 1.3f, 0.5f, w / 2 - step * 2f, ay)
            add("save", ACTION_SAVE, "SAVE", Shape.PILL, 1.3f, 0.5f, w / 2 - step * 1f, ay)
            add("load", ACTION_LOAD, "LOAD", Shape.PILL, 1.3f, 0.5f, w / 2, ay)
            add("ff", ACTION_FAST_FORWARD, "FF", Shape.PILL, 1.3f, 0.5f, w / 2 + step * 1f, ay)
            add("menu", ACTION_MENU, "MENU", Shape.PILL, 1.3f, 0.5f, w / 2 + step * 2f, ay)
        } else {
            add("rewind", ACTION_REWIND, "⟲ REW", Shape.PILL, 1.6f, 0.55f, w / 2 - step * 1.15f, ay)
            add("ff", ACTION_FAST_FORWARD, "FF 4×", Shape.PILL, 1.6f, 0.55f, w / 2, ay)
            add("menu", ACTION_MENU, "☰ MENU", Shape.PILL, 1.6f, 0.55f, w / 2 + step * 1.15f, ay)
        }
        if (showShoulders) {
            val ly = if (portrait) baseY - unit * 2.8f else unit * 0.8f
            add("l", NativeCore.L, "L", Shape.PILL, 2.2f, 0.55f, unit * 0.4f + unit * 1.1f, ly)
            add("r", NativeCore.R, "R", Shape.PILL, 2.2f, 0.55f, w - unit * 0.4f - unit * 1.1f, ly)
        }
        for (c in controls) {
            settings.placement(orientationKey, c.id)?.let { c.cx = it.cx; c.cy = it.cy; c.scale = it.scale }
            updateRect(c)
        }
    }

    private fun updateRect(c: Control) {
        val hw = c.baseW * unit * c.scale / 2
        val hh = c.baseH * unit * c.scale / 2
        val x = c.cx * width
        val y = c.cy * height
        c.rect.set(x - hw, y - hh, x + hw, y + hh)
    }

    /** Resizes the selected control (edit mode). */
    fun scaleSelected(factor: Float) {
        val c = selected ?: return
        c.scale = (c.scale * factor).coerceIn(0.5f, 2.5f)
        updateRect(c)
        saveLayout()
        invalidate()
    }

    fun resetLayout() {
        settings.resetLayout(orientationKey)
        layoutControls()
        selected = null
        invalidate()
    }

    private fun saveLayout() {
        settings.savePlacements(orientationKey, controls.associate { it.id to ControlSettings.Placement(it.cx, it.cy, it.scale) })
    }

    override fun onDraw(canvas: Canvas) {
        for (c in controls) {
            val r = c.rect
            when (c.shape) {
                Shape.DPAD -> {
                    val third = r.width() / 3
                    canvas.drawRect(r.left + third, r.top + third, r.right - third, r.bottom - third, fill)
                    val arms = listOf(
                        NativeCore.UP to RectF(r.left + third, r.top, r.right - third, r.top + third),
                        NativeCore.DOWN to RectF(r.left + third, r.bottom - third, r.right - third, r.bottom),
                        NativeCore.LEFT to RectF(r.left, r.top + third, r.left + third, r.bottom - third),
                        NativeCore.RIGHT to RectF(r.right - third, r.top + third, r.right, r.bottom - third),
                    )
                    for ((mask, arm) in arms) canvas.drawRect(arm, if (touchButtons and mask != 0) pressedFill else fill)
                }
                else -> {
                    val lit = touchButtons and c.mask != 0 || (c.mask == ACTION_FAST_FORWARD && fastForwardOn)
                    val round = c.shape == Shape.ROUND
                    val p = if (round) (if (lit) goldPressed else goldFill) else (if (lit) pillPressed else pillFill)
                    if (round) canvas.drawOval(r, p)
                    else canvas.drawRoundRect(r, r.height() / 2, r.height() / 2, p)
                    val l = if (round) label else pillLabel
                    l.textSize = unit * (if (round) 0.55f else 0.36f) * min(c.scale, 1.6f)
                    canvas.drawText(c.text, r.centerX(), r.centerY() - (l.ascent() + l.descent()) / 2, l)
                }
            }
            if (editMode) {
                outline.color = if (c === selected) 0xFFFFD54F.toInt() else 0x88FFFFFF.toInt()
                canvas.drawRect(r, outline)
            }
        }
    }

    // ------------------------------------------------------------ touch

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (editMode) return onEditTouch(event)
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
            if (pressed != 0 && settings.vibrate) buzz()
            val gameBits = mask and GAME_BUTTONS
            if (gameBits != touchButtons and GAME_BUTTONS) onButtonsChanged(gameBits)
            if ((mask xor touchButtons) and ACTION_REWIND != 0) onRewind(mask and ACTION_REWIND != 0)
            touchButtons = mask
            for (a in listOf(ACTION_SAVE, ACTION_LOAD, ACTION_FAST_FORWARD, ACTION_MENU)) {
                if (pressed and a != 0) onAction(a)
            }
            invalidate()
        }
        return true
    }

    @Suppress("DEPRECATION")
    private val vibrator = context.getSystemService(Context.VIBRATOR_SERVICE) as? android.os.Vibrator

    /** A very short tick, like a real button. */
    private fun buzz() {
        val v = vibrator
        if (v == null || !v.hasVibrator()) {
            performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY)
            return
        }
        when {
            android.os.Build.VERSION.SDK_INT >= 29 ->
                v.vibrate(android.os.VibrationEffect.createPredefined(android.os.VibrationEffect.EFFECT_TICK))
            android.os.Build.VERSION.SDK_INT >= 26 ->
                v.vibrate(android.os.VibrationEffect.createOneShot(12, android.os.VibrationEffect.DEFAULT_AMPLITUDE))
            else -> @Suppress("DEPRECATION") v.vibrate(12)
        }
    }

    private fun hit(x: Float, y: Float): Int {
        // Check the topmost (last drawn) controls first so overlapping placements behave.
        for (c in controls.asReversed()) {
            val slop = RectF(c.rect).apply { inset(-c.rect.width() * 0.15f, -c.rect.height() * 0.15f) }
            if (!slop.contains(x, y)) continue
            if (c.shape != Shape.DPAD) return c.mask
            // D-pad: pick direction(s) from the angle to its centre; diagonals allowed.
            val dx = x - c.rect.centerX()
            val dy = y - c.rect.centerY()
            val dead = c.rect.width() * 0.12f
            if (hypot(dx, dy) < dead) return 0
            var m = 0
            if (abs(dx) > dead && abs(dx) > abs(dy) * 0.4f) m = m or if (dx > 0) NativeCore.RIGHT else NativeCore.LEFT
            if (abs(dy) > dead && abs(dy) > abs(dx) * 0.4f) m = m or if (dy > 0) NativeCore.DOWN else NativeCore.UP
            return m
        }
        return 0
    }

    // Edit mode: one finger drags, two fingers pinch to resize.
    private var dragOffsetX = 0f
    private var dragOffsetY = 0f
    private var pinchStart = 0f
    private var pinchScale = 1f

    private fun onEditTouch(event: MotionEvent): Boolean {
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                val x = event.x
                val y = event.y
                selected = controls.asReversed().firstOrNull { RectF(it.rect).apply { inset(-20f, -20f) }.contains(x, y) }
                selected?.let { dragOffsetX = x - it.cx * width; dragOffsetY = y - it.cy * height }
                invalidate()
            }
            MotionEvent.ACTION_POINTER_DOWN -> {
                if (event.pointerCount == 2) {
                    pinchStart = hypot(event.getX(0) - event.getX(1), event.getY(0) - event.getY(1))
                    pinchScale = selected?.scale ?: 1f
                }
            }
            MotionEvent.ACTION_MOVE -> {
                val c = selected ?: return true
                if (event.pointerCount >= 2 && pinchStart > 0f) {
                    val d = hypot(event.getX(0) - event.getX(1), event.getY(0) - event.getY(1))
                    c.scale = (pinchScale * d / pinchStart).coerceIn(0.5f, 2.5f)
                } else if (event.pointerCount == 1) {
                    c.cx = ((event.x - dragOffsetX) / width).coerceIn(0f, 1f)
                    c.cy = ((event.y - dragOffsetY) / height).coerceIn(0f, 1f)
                }
                updateRect(c)
                invalidate()
            }
            MotionEvent.ACTION_POINTER_UP -> pinchStart = 0f
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                pinchStart = 0f
                if (selected != null) saveLayout()
            }
        }
        return true
    }

    companion object {
        private const val GAME_BUTTONS = 0x3FF
        const val ACTION_SAVE = 1 shl 16
        const val ACTION_LOAD = 1 shl 17
        const val ACTION_FAST_FORWARD = 1 shl 18
        const val ACTION_MENU = 1 shl 19
        /** Held, not tapped: the game runs backwards while it is down. */
        const val ACTION_REWIND = 1 shl 20
    }
}
