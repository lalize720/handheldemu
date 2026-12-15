package dev.handheldemu

import android.app.Activity
import android.app.AlertDialog
import android.view.InputDevice
import android.view.KeyEvent
import android.widget.Toast

/**
 * Walks the player through pressing each button on their controller. The
 * result is saved for that controller only, so several pads can differ.
 */
class ControllerSetup(
    private val activity: Activity,
    private val settings: ControlSettings,
    private val onDone: () -> Unit,
) {
    private val steps = listOf(
        "A" to NativeCore.A, "B" to NativeCore.B, "Select" to NativeCore.SELECT, "Start" to NativeCore.START,
        "Up" to NativeCore.UP, "Down" to NativeCore.DOWN, "Left" to NativeCore.LEFT, "Right" to NativeCore.RIGHT,
        "L" to NativeCore.L, "R" to NativeCore.R, "Fast-forward (hold)" to GamepadView.ACTION_FAST_FORWARD,
        "Rewind (hold)" to GamepadView.ACTION_REWIND,
    )

    fun start(lastDevice: InputDevice?) {
        showStep(0, settings.mapping(lastDevice).toMutableMap(), lastDevice)
    }

    private fun showStep(index: Int, map: MutableMap<Int, Int>, device: InputDevice?) {
        if (index == steps.size) {
            if (device != null) {
                settings.saveMapping(device, map)
                Toast.makeText(activity, "Saved buttons for ${device.name}", Toast.LENGTH_SHORT).show()
            }
            onDone()
            return
        }
        val (name, bits) = steps[index]
        val current = map.entries.filter { it.value == bits }.joinToString { KeyEvent.keyCodeToString(it.key).removePrefix("KEYCODE_") }
        val dialog = AlertDialog.Builder(activity)
            .setTitle("Controller setup (${index + 1} of ${steps.size})")
            .setMessage("Press the button you want for $name." + if (current.isNotEmpty()) "\n\nNow: $current" else "")
            .setPositiveButton("Skip") { _, _ -> showStep(index + 1, map, device) }
            .setNegativeButton("Stop") { _, _ -> showStep(steps.size, map, device) }
            .create()
        dialog.setCanceledOnTouchOutside(false)
        dialog.setOnCancelListener { onDone() }
        dialog.setOnKeyListener { d, keyCode, event ->
            val fromPad = event.source and InputDevice.SOURCE_GAMEPAD == InputDevice.SOURCE_GAMEPAD ||
                event.source and InputDevice.SOURCE_JOYSTICK == InputDevice.SOURCE_JOYSTICK
            // A plain Back press (not from a controller) leaves the setup.
            if (keyCode == KeyEvent.KEYCODE_BACK && !fromPad) return@setOnKeyListener false
            if (event.action != KeyEvent.ACTION_DOWN || event.repeatCount != 0) return@setOnKeyListener true
            map.entries.removeAll { it.value == bits || it.key == keyCode }
            map[keyCode] = bits
            d.dismiss()
            showStep(index + 1, map, device ?: event.device)
            true
        }
        dialog.show()
    }
}
