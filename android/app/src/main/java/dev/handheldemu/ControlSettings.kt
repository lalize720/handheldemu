package dev.handheldemu

import android.content.Context
import android.view.InputDevice
import android.view.KeyEvent

/**
 * Stored control preferences: on-screen layout (separately for portrait and
 * landscape), opacity, auto-hide, and physical controller button mappings.
 */
class ControlSettings(context: Context) {
    private val prefs = context.getSharedPreferences("controls", Context.MODE_PRIVATE)

    // ------------------------------------------------------------ on-screen layout

    /** Position (0..1 of the view) and size multiplier of one on-screen control. */
    data class Placement(val cx: Float, val cy: Float, val scale: Float)

    fun placement(orientation: String, id: String): Placement? {
        val raw = prefs.getString("layout.$orientation.$id", null) ?: return null
        val parts = raw.split(",").mapNotNull { it.toFloatOrNull() }
        return if (parts.size == 3) Placement(parts[0], parts[1], parts[2]) else null
    }

    fun savePlacements(orientation: String, placements: Map<String, Placement>) {
        val edit = prefs.edit()
        for ((id, p) in placements) edit.putString("layout.$orientation.$id", "${p.cx},${p.cy},${p.scale}")
        edit.apply()
    }

    fun resetLayout(orientation: String) {
        val edit = prefs.edit()
        for (key in prefs.all.keys) if (key.startsWith("layout.$orientation.")) edit.remove(key)
        edit.apply()
    }

    /** Opacity of the on-screen controls, 10..100 percent. */
    var opacityPercent: Int
        get() = prefs.getInt("opacity", 35)
        set(value) = prefs.edit().putInt("opacity", value.coerceIn(10, 100)).apply()

    /** Hide the on-screen controls while a physical controller is being used. */
    var autoHide: Boolean
        get() = prefs.getBoolean("autoHide", true)
        set(value) = prefs.edit().putBoolean("autoHide", value).apply()

    /** Show SAVE and LOAD on screen (quick-save to the current slot) as well as in the menu. */
    var quickSaveButtons: Boolean
        get() = prefs.getBoolean("quickSaveButtons", false)
        set(value) = prefs.edit().putBoolean("quickSaveButtons", value).apply()

    /** A short buzz when an on-screen button is pressed (works even if system touch feedback is off). */
    var vibrate: Boolean
        get() = prefs.getBoolean("vibrate", true)
        set(value) = prefs.edit().putBoolean("vibrate", value).apply()

    /** How many seconds rewind can go back; 0 turns rewind off. */
    var rewindSeconds: Int
        get() = prefs.getInt("rewindSeconds", 10)
        set(value) = prefs.edit().putInt("rewindSeconds", value).apply()

    // ------------------------------------------------------------ controller mapping

    /** Key code -> button bits (NativeCore buttons, or GamepadView.ACTION_FAST_FORWARD / ACTION_REWIND). */
    fun mapping(device: InputDevice?): Map<Int, Int> {
        val raw = prefs.getString("map.${deviceKey(device)}", null) ?: return DEFAULT_MAPPING
        val map = mutableMapOf<Int, Int>()
        for (entry in raw.split(",")) {
            val kv = entry.split(":")
            val key = kv.getOrNull(0)?.toIntOrNull() ?: continue
            val bits = kv.getOrNull(1)?.toIntOrNull() ?: continue
            map[key] = bits
        }
        return map
    }

    fun saveMapping(device: InputDevice?, map: Map<Int, Int>) {
        prefs.edit().putString("map.${deviceKey(device)}", map.entries.joinToString(",") { "${it.key}:${it.value}" }).apply()
    }

    fun resetMapping(device: InputDevice?) = prefs.edit().remove("map.${deviceKey(device)}").apply()

    fun hasCustomMapping(device: InputDevice?) = prefs.contains("map.${deviceKey(device)}")

    private fun deviceKey(device: InputDevice?): String =
        device?.descriptor?.takeIf { it.isNotEmpty() } ?: "default"

    companion object {
        /** Works for most Bluetooth/USB controllers and keyboards out of the box. */
        val DEFAULT_MAPPING: Map<Int, Int> = mapOf(
            KeyEvent.KEYCODE_BUTTON_A to NativeCore.A,
            KeyEvent.KEYCODE_BUTTON_B to NativeCore.B,
            KeyEvent.KEYCODE_BUTTON_X to NativeCore.B,
            KeyEvent.KEYCODE_BUTTON_Y to NativeCore.A,
            KeyEvent.KEYCODE_BUTTON_SELECT to NativeCore.SELECT,
            KeyEvent.KEYCODE_BUTTON_START to NativeCore.START,
            KeyEvent.KEYCODE_DPAD_UP to NativeCore.UP,
            KeyEvent.KEYCODE_DPAD_DOWN to NativeCore.DOWN,
            KeyEvent.KEYCODE_DPAD_LEFT to NativeCore.LEFT,
            KeyEvent.KEYCODE_DPAD_RIGHT to NativeCore.RIGHT,
            KeyEvent.KEYCODE_BUTTON_L1 to NativeCore.L,
            KeyEvent.KEYCODE_BUTTON_R1 to NativeCore.R,
            KeyEvent.KEYCODE_BUTTON_R2 to GamepadView.ACTION_FAST_FORWARD,
            KeyEvent.KEYCODE_BUTTON_L2 to GamepadView.ACTION_REWIND,
            // Keyboard
            KeyEvent.KEYCODE_X to NativeCore.A,
            KeyEvent.KEYCODE_Z to NativeCore.B,
            KeyEvent.KEYCODE_DEL to NativeCore.SELECT,
            KeyEvent.KEYCODE_ENTER to NativeCore.START,
            KeyEvent.KEYCODE_A to NativeCore.L,
            KeyEvent.KEYCODE_S to NativeCore.R,
            KeyEvent.KEYCODE_SPACE to GamepadView.ACTION_FAST_FORWARD,
            KeyEvent.KEYCODE_R to GamepadView.ACTION_REWIND,
        )
    }
}
