package dev.handheldemu

import android.content.Context
import android.graphics.Rect
import kotlin.math.max
import kotlin.math.min
import kotlin.math.pow

/** How the game image is sized inside the space it has. */
enum class ScaleMode(val label: String) {
    PIXEL_PERFECT("Pixel perfect (whole-number scale)"),
    FIT("Fit (as big as possible, keep shape)"),
    STRETCH("Stretch (fill the space)"),
}

/** How the image is drawn when it's scaled up. */
enum class ScreenFilter(val label: String) {
    SHARP("Sharp pixels"),
    SMOOTH("Smooth"),
    LCD_GRID("LCD grid"),
    SCANLINES("Scanlines"),
}

/** Colours used for original Game Boy games (the 4 shades, lightest first). */
enum class GbPalette(val label: String, val shades: IntArray) {
    GREEN("Classic green", intArrayOf(0xFFE0F8D0.toInt(), 0xFF88C070.toInt(), 0xFF346856.toInt(), 0xFF081820.toInt())),
    DMG("Original screen", intArrayOf(0xFF9BBC0F.toInt(), 0xFF8BAC0F.toInt(), 0xFF306230.toInt(), 0xFF0F380F.toInt())),
    POCKET("Pocket (grey)", intArrayOf(0xFFC4CFA1.toInt(), 0xFF8B956D.toInt(), 0xFF4D533C.toInt(), 0xFF1F1F1F.toInt())),
    GREY("Black and white", intArrayOf(0xFFFFFFFF.toInt(), 0xFFAAAAAA.toInt(), 0xFF555555.toInt(), 0xFF000000.toInt())),
    LIGHT("Backlit teal", intArrayOf(0xFF00F0C8.toInt(), 0xFF00B49B.toInt(), 0xFF00695A.toInt(), 0xFF003228.toInt())),
}

/** Screen options, saved in SharedPreferences "screen". Read by the emulator thread each frame. */
class ScreenSettings(context: Context) {
    private val prefs = context.getSharedPreferences("screen", Context.MODE_PRIVATE)

    var scale: ScaleMode
        get() = enumOr(prefs.getString("scale", null), ScaleMode.PIXEL_PERFECT)
        set(v) = prefs.edit().putString("scale", v.name).apply()

    var filter: ScreenFilter
        get() = enumOr(prefs.getString("filter", null), ScreenFilter.SHARP)
        set(v) = prefs.edit().putString("filter", v.name).apply()

    /** Mimics the colours of the real GBC/GBA screens, which were darker and less saturated. */
    var colorCorrection: Boolean
        get() = prefs.getBoolean("colorCorrection", false)
        set(v) = prefs.edit().putBoolean("colorCorrection", v).apply()

    var gbPalette: GbPalette
        get() = enumOr(prefs.getString("gbPalette", null), GbPalette.GREEN)
        set(v) = prefs.edit().putString("gbPalette", v.name).apply()

    private inline fun <reified T : Enum<T>> enumOr(name: String?, default: T): T =
        enumValues<T>().firstOrNull { it.name == name } ?: default

    companion object {
        /**
         * Where an image of [imgW] x [imgH] goes inside the box [box], for [mode].
         * Pixel perfect falls back to Fit when there isn't room for at least 1x.
         */
        fun place(box: Rect, imgW: Int, imgH: Int, mode: ScaleMode): Rect {
            val bw = box.width()
            val bh = box.height()
            if (mode == ScaleMode.STRETCH) return Rect(box)
            val fit = min(bw.toFloat() / imgW, bh.toFloat() / imgH)
            val s = if (mode == ScaleMode.PIXEL_PERFECT && fit >= 1f) fit.toInt().toFloat() else fit
            val dw = (imgW * s).toInt()
            val dh = (imgH * s).toInt()
            val left = box.left + (bw - dw) / 2
            val top = box.top + (bh - dh) / 2
            return Rect(left, top, left + dw, top + dh)
        }
    }
}

/**
 * Turns the core's frame into what's shown: GB palette swap and GBC/GBA colour correction.
 * Works on 15-bit colours (the cores expand 5-bit channels to 8-bit, so this is lossless)
 * through a 32768-entry table, so it costs one lookup per pixel.
 */
class ColorProcessor {
    private var builtFor: String? = null
    private var table: IntArray? = null
    private val dmgMap = HashMap<Int, Int>(8)
    private var mode = Mode.NONE

    private enum class Mode { NONE, TABLE, DMG }

    /** Picks the processing for [system] ("Game Boy", "Game Boy Color", "Game Boy Advance"). */
    fun configure(system: String, settings: ScreenSettings) {
        val palette = settings.gbPalette
        val correct = settings.colorCorrection
        val key = "$system|$palette|$correct"
        if (key == builtFor) return
        builtFor = key
        when {
            system.contains("Advance") && correct -> { table = buildTable(::gbaColor); mode = Mode.TABLE }
            system.contains("Color") && correct -> { table = buildTable(::gbcColor); mode = Mode.TABLE }
            !system.contains("Advance") && !system.contains("Color") && palette != GbPalette.GREEN -> {
                dmgMap.clear()
                for (i in 0 until 4) dmgMap[GbPalette.GREEN.shades[i]] = palette.shades[i]
                mode = Mode.DMG
            }
            else -> mode = Mode.NONE
        }
    }

    /** Writes the processed [src] frame into [dst]; [src] is left untouched. */
    fun process(src: IntArray, dst: IntArray) {
        val t = table
        when {
            mode == Mode.TABLE && t != null -> for (i in src.indices) {
                val p = src[i]
                dst[i] = t[((p shr 9) and 0x7C00) or ((p shr 6) and 0x3E0) or ((p shr 3) and 0x1F)]
            }
            mode == Mode.DMG -> for (i in src.indices) dst[i] = dmgMap[src[i]] ?: src[i]
            else -> System.arraycopy(src, 0, dst, 0, src.size)
        }
    }

    private fun buildTable(f: (Int, Int, Int) -> Int): IntArray =
        IntArray(32768) { c -> f((c shr 10) and 31, (c shr 5) and 31, c and 31) }

    companion object {
        private fun argb(r: Double, g: Double, b: Double): Int {
            fun ch(v: Double) = max(0, min(255, (v * 255.0 + 0.5).toInt()))
            return (0xFF shl 24) or (ch(r) shl 16) or (ch(g) shl 8) or ch(b)
        }

        /**
         * GBC screen: colours bleed into each other and the brightest values look washed out.
         * Mixing matrix after the one commonly used by GBC emulators.
         */
        fun gbcColor(r: Int, g: Int, b: Int): Int {
            val rr = min(960, r * 26 + g * 4 + b * 2)
            val gg = min(960, g * 24 + b * 8)
            val bb = min(960, r * 6 + g * 4 + b * 22)
            return argb(rr / 1023.0, gg / 1023.0, bb / 1023.0)
        }

        /** GBA screen: a dark, high-gamma panel. Converted to linear light, mixed, and re-encoded. */
        fun gbaColor(r: Int, g: Int, b: Int): Int {
            val lcdGamma = 4.0
            val outGamma = 2.2
            val lr = (r / 31.0).pow(lcdGamma)
            val lg = (g / 31.0).pow(lcdGamma)
            val lb = (b / 31.0).pow(lcdGamma)
            val k = 255.0 / 280.0
            val rOut = ((255 * lr + 50 * lg + 0 * lb) / 255).pow(1 / outGamma) * k
            val gOut = ((10 * lr + 230 * lg + 30 * lb) / 255).pow(1 / outGamma) * k
            val bOut = ((50 * lr + 10 * lg + 220 * lb) / 255).pow(1 / outGamma) * k
            return argb(rOut, gOut, bOut)
        }
    }
}
