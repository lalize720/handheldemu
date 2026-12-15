package dev.handheldemu

import android.annotation.SuppressLint
import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.content.res.Configuration
import android.graphics.Color
import android.graphics.Rect
import android.net.Uri
import android.os.Bundle
import android.provider.OpenableColumns
import android.view.Gravity
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.widget.Button
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.SeekBar
import android.widget.TextView
import android.widget.Toast
import java.io.File
import java.text.DateFormat
import java.util.Date
import kotlin.math.min

/**
 * Single-activity app: a start screen with a ROM picker, then the game screen.
 * ROMs are opened through the system file picker; nothing is bundled.
 */
class MainActivity : Activity(), SurfaceHolder.Callback {

    private var core: NativeCore? = null
    private var thread: EmulatorThread? = null
    private var romName = ""
    private var surfaceReady = false
    private var surface: SurfaceView? = null
    private var gamepad: GamepadView? = null

    @Volatile private var touchButtons = 0
    @Volatile private var keyButtons = 0

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        showStartScreen()
    }

    // ------------------------------------------------------------ start screen

    private fun showStartScreen() {
        val layout = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER
            setPadding(64, 64, 64, 64)
            setBackgroundColor(Color.rgb(0x1B, 0x22, 0x36))
        }
        layout.addView(TextView(this).apply {
            text = getString(R.string.app_name)
            textSize = 32f
            setTextColor(Color.WHITE)
            gravity = Gravity.CENTER
        })
        layout.addView(TextView(this).apply {
            text = getString(R.string.intro)
            textSize = 16f
            setTextColor(Color.LTGRAY)
            gravity = Gravity.CENTER
            setPadding(0, 32, 0, 48)
        })
        layout.addView(Button(this).apply {
            text = getString(R.string.open_rom)
            setOnClickListener { pickRom() }
        })
        layout.addView(Button(this).apply {
            text = if (biosFile().exists()) getString(R.string.remove_bios) else getString(R.string.add_bios)
            setOnClickListener {
                if (biosFile().exists()) {
                    biosFile().delete()
                    showStartScreen()
                } else {
                    pickFile(REQUEST_BIOS)
                }
            }
        })
        layout.addView(TextView(this).apply {
            text = getString(R.string.bios_note)
            textSize = 12f
            setTextColor(Color.GRAY)
            gravity = Gravity.CENTER
            setPadding(0, 16, 0, 0)
        })
        setContentView(layout)
    }

    private fun pickRom() = pickFile(REQUEST_ROM)

    private fun pickFile(request: Int) {
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "*/*"  // .gb/.gbc/.gba have no standard MIME type
        }
        @Suppress("DEPRECATION")
        startActivityForResult(intent, request)
    }

    @Deprecated("Deprecated in Java")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        @Suppress("DEPRECATION")
        super.onActivityResult(requestCode, resultCode, data)
        val uri = data?.data
        if (resultCode != RESULT_OK || uri == null) return
        when (requestCode) {
            REQUEST_ROM -> openRom(uri)
            REQUEST_BIOS -> importBios(uri)
        }
    }

    private fun biosFile() = File(filesDir, "gba_bios.bin")

    private fun importBios(uri: Uri) {
        val bytes = contentResolver.openInputStream(uri)?.use { it.readBytes() }
        if (bytes == null || bytes.size != 16 * 1024) {
            Toast.makeText(this, getString(R.string.bios_bad), Toast.LENGTH_LONG).show()
            return
        }
        biosFile().writeBytes(bytes)
        Toast.makeText(this, getString(R.string.bios_ok), Toast.LENGTH_SHORT).show()
        showStartScreen()
    }

    private fun openRom(uri: Uri) {
        try {
            val name = displayName(uri)
            val bytes = contentResolver.openInputStream(uri)?.use { it.readBytes() }
                ?: throw IllegalArgumentException("Could not read the file")
            val newCore = NativeCore.open(bytes, name)
            // A GBA BIOS dump is optional; without one the built-in replacement is used.
            if (newCore.systemName.contains("Advance") && biosFile().exists()) newCore.loadBios(biosFile().readBytes())
            stopGame()
            core = newCore
            romName = name
            currentSlot = 1
            saveFile().takeIf { it.exists() }?.let { newCore.saveRam = it.readBytes() }
            showGameScreen(newCore)
        } catch (e: Exception) {
            Toast.makeText(this, e.message ?: "Could not load ROM", Toast.LENGTH_LONG).show()
        }
    }

    private fun displayName(uri: Uri): String {
        contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
            if (c.moveToFirst()) return c.getString(0)
        }
        return uri.lastPathSegment ?: "rom"
    }

    // ------------------------------------------------------------ game screen

    @SuppressLint("ClickableViewAccessibility")
    private fun showGameScreen(core: NativeCore) {
        val root = FrameLayout(this)
        val sv = SurfaceView(this).also { it.holder.addCallback(this) }
        val pad = GamepadView(this, settings).apply {
            showShoulders = core.systemName.contains("Advance")
            onButtonsChanged = { touchButtons = it }
            onAction = { action ->
                when (action) {
                    GamepadView.ACTION_SAVE -> showSlotPicker(save = true)
                    GamepadView.ACTION_LOAD -> showSlotPicker(save = false)
                    GamepadView.ACTION_FAST_FORWARD -> setFastForward(thread?.fastForward != true)
                    GamepadView.ACTION_MENU -> showMenu()
                }
            }
        }
        // Touching the screen brings hidden on-screen buttons back.
        sv.setOnTouchListener { _, _ ->
            if (pad.visibility != View.VISIBLE) pad.visibility = View.VISIBLE
            true
        }
        root.addView(sv, FrameLayout.LayoutParams(-1, -1))
        root.addView(pad, FrameLayout.LayoutParams(-1, -1))
        rootLayout = root
        editBar = null
        surface = sv
        gamepad = pad
        setContentView(root)
        window.decorView.systemUiVisibility = View.SYSTEM_UI_FLAG_FULLSCREEN or
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
        title = "$romName (${core.systemName})"
    }

    /** Where the game image goes: top of the screen in portrait, centred in landscape. */
    private fun screenArea(w: Int, h: Int): Rect {
        val c = core ?: return Rect(0, 0, w, h)
        val portrait = h > w
        val availH = if (portrait) (h * 0.55f).toInt() else h
        val scale = min(w.toFloat() / c.width, availH.toFloat() / c.height)
        // Integer scaling keeps pixels crisp when there is room for it.
        val s = if (scale >= 2f) scale.toInt().toFloat() else scale
        val dw = (c.width * s).toInt()
        val dh = (c.height * s).toInt()
        val left = (w - dw) / 2
        val top = if (portrait) (availH - dh) / 2 + 24 else (h - dh) / 2
        return Rect(left, top, left + dw, top + dh)
    }

    override fun surfaceCreated(holder: SurfaceHolder) {
        surfaceReady = true
        startGame()
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {}

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        surfaceReady = false
        stopThread()
    }

    private fun startGame() {
        val c = core ?: return
        if (!surfaceReady || thread != null) return
        thread = EmulatorThread(c, surface!!.holder, { touchButtons or keyButtons or stickButtons }, ::screenArea) { message ->
            Toast.makeText(this, message, Toast.LENGTH_SHORT).show()
        }.also { it.start() }
        gamepad?.fastForwardOn = false
    }

    private fun setFastForward(on: Boolean) {
        thread?.fastForward = on
        gamepad?.fastForwardOn = on
    }

    // ------------------------------------------------------------ save-state slots

    /** Slot used by the keyboard shortcuts: the one picked most recently. */
    private var currentSlot = 1

    private fun stateFile(slot: Int): File {
        val dir = File(filesDir, "states")
        val file = File(dir, "$romName.slot$slot.state")
        // States made before slots existed become slot 1.
        val legacy = File(dir, "$romName.state")
        if (slot == 1 && !file.exists() && legacy.exists()) legacy.renameTo(file)
        return file
    }

    private fun saveToSlot(slot: Int) {
        currentSlot = slot
        thread?.requestSaveState(stateFile(slot), "slot $slot")
    }

    private fun loadFromSlot(slot: Int) {
        currentSlot = slot
        thread?.requestLoadState(stateFile(slot), "slot $slot")
    }

    /** Pauses the game and lists the slots with the time each was saved. */
    private fun showSlotPicker(save: Boolean) {
        val t = thread ?: return
        t.paused = true
        val format = DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT)
        val labels = (1..STATE_SLOTS).map { slot ->
            val file = stateFile(slot)
            val detail = if (file.exists()) format.format(Date(file.lastModified())) else "empty"
            val marker = if (slot == currentSlot) "  ●" else ""
            "Slot $slot   $detail$marker"
        }
        AlertDialog.Builder(this)
            .setTitle(if (save) "Save state to…" else "Load state from…")
            .setItems(labels.toTypedArray()) { _, which ->
                if (save) saveToSlot(which + 1) else loadFromSlot(which + 1)
            }
            .setNegativeButton(android.R.string.cancel, null)
            .setOnDismissListener { t.paused = false }
            .show()
    }

    private fun stopThread() {
        thread?.shutdown()
        thread = null
        writeSave()
    }

    private fun stopGame() {
        stopThread()
        core?.close()
        core = null
    }

    private fun saveFile(): File = File(File(filesDir, "saves").apply { mkdirs() }, "$romName.sav")

    private fun writeSave() {
        val c = core ?: return
        val data = c.saveRam
        if (data.isNotEmpty()) saveFile().writeBytes(data)
    }

    override fun onPause() {
        super.onPause()
        stopThread()
    }

    override fun onResume() {
        super.onResume()
        startGame()
    }

    override fun onDestroy() {
        stopGame()
        super.onDestroy()
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        // Views re-layout themselves; the emulator keeps running.
    }

    @Deprecated("Deprecated in Java")
    override fun onBackPressed() {
        if (core != null) {
            stopGame()
            showStartScreen()
        } else {
            @Suppress("DEPRECATION")
            super.onBackPressed()
        }
    }

    // ------------------------------------------------------------ menu and control settings

    private val settings by lazy { ControlSettings(this) }
    private var rootLayout: FrameLayout? = null
    private var editBar: View? = null
    private var lastInputDevice: InputDevice? = null

    /** Pauses the game and offers the control options. */
    private fun showMenu() {
        val t = thread ?: return
        t.paused = true
        val items = arrayOf(
            "Move and resize on-screen buttons",
            "On-screen buttons opacity",
            (if (settings.autoHide) "✓ " else "    ") + "Hide on-screen buttons while using a controller",
            "Set up controller buttons",
            "Reset controller buttons",
        )
        var keepPaused = false
        AlertDialog.Builder(this)
            .setTitle("Menu")
            .setItems(items) { _, which ->
                when (which) {
                    0 -> { keepPaused = true; startLayoutEditor() }
                    1 -> { keepPaused = true; showOpacityDialog() }
                    2 -> {
                        settings.autoHide = !settings.autoHide
                        if (!settings.autoHide) gamepad?.visibility = View.VISIBLE
                    }
                    3 -> {
                        keepPaused = true
                        ControllerSetup(this, settings) { resume() }.start(lastInputDevice)
                    }
                    4 -> {
                        settings.resetMapping(lastInputDevice)
                        Toast.makeText(this, "Controller buttons reset to defaults", Toast.LENGTH_SHORT).show()
                    }
                }
            }
            .setNegativeButton("Back to game", null)
            .setOnDismissListener { if (!keepPaused) resume() }
            .show()
    }

    private fun resume() {
        keyButtons = 0
        thread?.paused = false
    }

    private fun showOpacityDialog() {
        val bar = SeekBar(this).apply {
            max = 90
            progress = settings.opacityPercent - 10
            setPadding(48, 48, 48, 48)
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(seekBar: SeekBar, value: Int, fromUser: Boolean) {
                    settings.opacityPercent = value + 10
                    gamepad?.applyOpacity()
                }
                override fun onStartTrackingTouch(seekBar: SeekBar) {}
                override fun onStopTrackingTouch(seekBar: SeekBar) {}
            })
        }
        AlertDialog.Builder(this)
            .setTitle("On-screen buttons opacity")
            .setView(bar)
            .setPositiveButton(android.R.string.ok, null)
            .setOnDismissListener { resume() }
            .show()
    }

    /** Edit mode: drag buttons, pinch or use Smaller/Bigger, Reset, Done. */
    private fun startLayoutEditor() {
        val pad = gamepad ?: return
        val root = rootLayout ?: return
        pad.visibility = View.VISIBLE
        pad.editMode = true
        val bar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setBackgroundColor(0xCC1B2236.toInt())
            setPadding(16, 8, 16, 8)
        }
        fun button(text: String, action: () -> Unit) = bar.addView(Button(this).apply {
            this.text = text
            setOnClickListener { action() }
        })
        button("Smaller") { pad.scaleSelected(0.9f) }
        button("Bigger") { pad.scaleSelected(1.1f) }
        button("Reset") { pad.resetLayout() }
        button("Done") {
            pad.editMode = false
            root.removeView(bar)
            editBar = null
            resume()
        }
        root.addView(bar, FrameLayout.LayoutParams(-2, -2, Gravity.TOP or Gravity.CENTER_HORIZONTAL))
        editBar = bar
        Toast.makeText(this, "Drag a button to move it. Pinch or use Smaller/Bigger to resize the selected one.", Toast.LENGTH_LONG).show()
    }

    // ------------------------------------------------------------ physical controllers / keyboards

    private fun usedController(event: android.view.InputEvent) {
        lastInputDevice = event.device
        val source = event.source
        val isPad = source and InputDevice.SOURCE_GAMEPAD == InputDevice.SOURCE_GAMEPAD ||
            source and InputDevice.SOURCE_JOYSTICK == InputDevice.SOURCE_JOYSTICK
        if (isPad && settings.autoHide && gamepad?.editMode != true) gamepad?.visibility = View.GONE
    }

    override fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean {
        if (core != null) {
            when (keyCode) {
                // F2 / F4 quick-save and quick-load the current slot; 1-5 on a keyboard pick the slot.
                KeyEvent.KEYCODE_F2 -> { if (event.repeatCount == 0) saveToSlot(currentSlot); return true }
                KeyEvent.KEYCODE_F4 -> { if (event.repeatCount == 0) loadFromSlot(currentSlot); return true }
                in KeyEvent.KEYCODE_1..KeyEvent.KEYCODE_5 -> {
                    currentSlot = keyCode - KeyEvent.KEYCODE_1 + 1
                    Toast.makeText(this, "Slot $currentSlot selected", Toast.LENGTH_SHORT).show()
                    return true
                }
            }
        }
        val bits = settings.mapping(event.device)[keyCode] ?: 0
        if (core == null || bits == 0) return super.onKeyDown(keyCode, event)
        usedController(event)
        if (bits and GamepadView.ACTION_FAST_FORWARD != 0) setFastForward(true)
        keyButtons = keyButtons or (bits and 0x3FF)
        return true
    }

    override fun onKeyUp(keyCode: Int, event: KeyEvent): Boolean {
        val bits = settings.mapping(event.device)[keyCode] ?: 0
        if (core == null || bits == 0) return super.onKeyUp(keyCode, event)
        if (bits and GamepadView.ACTION_FAST_FORWARD != 0) setFastForward(false)
        keyButtons = keyButtons and (bits and 0x3FF).inv()
        return true
    }

    // Analog sticks and hat switches act as the d-pad.
    @Volatile private var stickButtons = 0

    override fun onGenericMotionEvent(event: MotionEvent): Boolean {
        val joystick = event.source and InputDevice.SOURCE_JOYSTICK == InputDevice.SOURCE_JOYSTICK
        if (core == null || !joystick || event.action != MotionEvent.ACTION_MOVE) return super.onGenericMotionEvent(event)
        usedController(event)
        val x = event.getAxisValue(MotionEvent.AXIS_X) + event.getAxisValue(MotionEvent.AXIS_HAT_X)
        val y = event.getAxisValue(MotionEvent.AXIS_Y) + event.getAxisValue(MotionEvent.AXIS_HAT_Y)
        var m = 0
        if (x > STICK_DEAD_ZONE) m = m or NativeCore.RIGHT
        if (x < -STICK_DEAD_ZONE) m = m or NativeCore.LEFT
        if (y > STICK_DEAD_ZONE) m = m or NativeCore.DOWN
        if (y < -STICK_DEAD_ZONE) m = m or NativeCore.UP
        stickButtons = m
        return true
    }

    companion object {
        private const val REQUEST_ROM = 1
        private const val REQUEST_BIOS = 2
        private const val STATE_SLOTS = 5
        private const val STICK_DEAD_ZONE = 0.5f
    }
}
