package dev.handheldemu

import android.app.Activity
import android.app.Dialog
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.BitmapDrawable
import android.graphics.drawable.Drawable
import android.graphics.drawable.GradientDrawable
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.view.WindowManager
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import java.io.File
import kotlin.math.min

/** The app's colours and small view helpers. Colours match the memory spiral icon. */
object Ui {
    val NAVY = Color.rgb(0x0F, 0x15, 0x32)
    val NAVY2 = Color.rgb(0x17, 0x1E, 0x45)
    val CARD = Color.rgb(0x1E, 0x25, 0x52)
    val LINE = Color.rgb(0x2C, 0x34, 0x70)
    val LAVENDER = Color.rgb(0xCE, 0xC6, 0xEE)
    val PURPLE = Color.rgb(0x8C, 0x5A, 0xE6)
    val GOLD = Color.rgb(0xF5, 0xC8, 0x50)
    val ON_GOLD = Color.rgb(0x20, 0x1A, 0x08)
    val TEXT = Color.rgb(0xF4, 0xEF, 0xFF)
    val DIM = Color.rgb(0x9A, 0x94, 0xC4)
    val DANGER = Color.rgb(0xF5, 0x9A, 0xB0)

    fun systemColor(system: String) = when (system) {
        "GBA" -> Color.rgb(0x5B, 0x3F, 0xB5)
        "GBC" -> Color.rgb(0x1E, 0x88, 0x6B)
        "GB" -> Color.rgb(0x6B, 0x7B, 0x3A)
        else -> Color.DKGRAY
    }

    /** The system font size setting (1.0 = default). Layouts use it to give big text more room. */
    fun fontScale(activity: Activity) = activity.resources.configuration.fontScale

    fun dp(view: View, v: Float) = (v * view.resources.displayMetrics.density).toInt()
    fun dp(activity: Activity, v: Float) = (v * activity.resources.displayMetrics.density).toInt()

    fun rounded(color: Int, radius: Float, stroke: Int = 0, strokeWidth: Int = 0): GradientDrawable =
        GradientDrawable().apply {
            setColor(color)
            cornerRadius = radius
            if (strokeWidth > 0) setStroke(strokeWidth, stroke)
        }

    fun text(activity: Activity, value: CharSequence, size: Float, color: Int = TEXT, bold: Boolean = false) =
        TextView(activity).apply {
            text = value
            textSize = size
            setTextColor(color)
            if (bold) setTypeface(typeface, Typeface.BOLD)
        }

    /** A big rounded button: gold ([primary]) or a card-coloured one. */
    fun button(activity: Activity, label: String, primary: Boolean = true, onClick: () -> Unit) =
        text(activity, label, 15f, if (primary) ON_GOLD else TEXT, bold = true).apply {
            gravity = Gravity.CENTER
            val p = dp(activity, 13f)
            setPadding(p, p, p, p)
            background = rounded(if (primary) GOLD else CARD, dp(activity, 14f).toFloat(), LINE, if (primary) 0 else dp(activity, 1f))
            minHeight = dp(activity, 52f)
            isClickable = true
            setOnClickListener { onClick() }
        }

    /** A square-ish tile with an icon line and a label, used in rows of quick actions. */
    /**
     * A vector icon from res/drawable tinted [color]. Icons are drawings, not text symbols,
     * because some phones' fonts lack symbols like ⏻ and show an empty box instead.
     */
    fun icon(activity: Activity, res: Int, color: Int) = ImageView(activity).apply {
        setImageResource(res)
        imageTintList = android.content.res.ColorStateList.valueOf(color)
        scaleType = ImageView.ScaleType.FIT_CENTER
    }

    fun tile(activity: Activity, icon: Int, label: String, onClick: () -> Unit) =
        LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER
            val p = dp(activity, 10f)
            setPadding(dp(activity, 4f), p, dp(activity, 4f), p)
            background = rounded(CARD, dp(activity, 14f).toFloat(), LINE, dp(activity, 1f))
            addView(icon(activity, icon, TEXT), LinearLayout.LayoutParams(dp(activity, 24f), dp(activity, 24f)).apply {
                gravity = Gravity.CENTER_HORIZONTAL
                bottomMargin = dp(activity, 5f)
            })
            addView(text(activity, label, 12f, LAVENDER).apply { gravity = Gravity.CENTER })
            minimumHeight = dp(activity, 72f)
            contentDescription = label.replace('\n', ' ')
            isClickable = true
            setOnClickListener { onClick() }
        }

    /** A row of equal-width views with gaps. */
    fun row(activity: Activity, views: List<View>, gap: Float = 8f) = LinearLayout(activity).apply {
        orientation = LinearLayout.HORIZONTAL
        views.forEachIndexed { i, v ->
            addView(v, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f).apply {
                if (i > 0) leftMargin = dp(activity, gap)
            })
        }
    }

    /** A list row: icon, label, optional value on the right. */
    fun listRow(activity: Activity, icon: Int, label: String, value: String = "", color: Int = TEXT, onClick: () -> Unit) =
        LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            val p = dp(activity, 12f)
            setPadding(dp(activity, 4f), p, dp(activity, 4f), p)
            addView(icon(activity, icon, if (color == TEXT) LAVENDER else color),
                LinearLayout.LayoutParams(dp(activity, 22f), dp(activity, 22f)).apply { leftMargin = dp(activity, 3f); rightMargin = dp(activity, 3f) })
            addView(text(activity, label, 15f, color).apply { setPadding(dp(activity, 10f), 0, 0, 0) },
                LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
            if (value.isNotEmpty()) addView(text(activity, value, 13f, DIM).apply { maxWidth = dp(activity, 160f) })
            minimumHeight = dp(activity, 52f)
            isClickable = true
            setOnClickListener { onClick() }
        }

    fun divider(activity: Activity) = View(activity).apply {
        setBackgroundColor(LINE)
        minimumHeight = dp(activity, 1f)  // Sheet.add gives views wrap_content height
        layoutParams = LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(activity, 1f))
    }

    fun badge(activity: Activity, system: String) = text(activity, system, 10f, Color.WHITE, bold = true).apply {
        background = rounded(systemColor(system), dp(activity, 5f).toFloat())
        setPadding(dp(activity, 6f), dp(activity, 1f), dp(activity, 6f), dp(activity, 1f))
    }

    /** A pixel-sharp image of a saved screenshot, or null when there is none. */
    fun screenshot(activity: Activity, file: File): Drawable? {
        val bmp = loadBitmap(file) ?: return null
        return BitmapDrawable(activity.resources, bmp).apply { isFilterBitmap = false }
    }

    private val cache = HashMap<String, Pair<Long, Bitmap>>()

    /** Screenshots are tiny (at most 240x160), so decoding them on the UI thread is fine; they are cached. */
    fun loadBitmap(file: File): Bitmap? {
        if (!file.exists()) return null
        val key = file.path
        val stamp = file.lastModified()
        cache[key]?.let { if (it.first == stamp) return it.second }
        val bmp = BitmapFactory.decodeFile(file.path) ?: return null
        if (cache.size > 200) cache.clear()
        cache[key] = stamp to bmp
        return bmp
    }

    /** An ImageView showing [file] cropped to fill, or a coloured placeholder with [fallback] text. */
    fun picture(activity: Activity, file: File, system: String, fallback: String, radius: Float): View {
        val image = screenshot(activity, file)
        if (image != null) return ImageView(activity).apply {
            setImageDrawable(image)
            scaleType = ImageView.ScaleType.CENTER_CROP
            clipToOutline = true
            background = rounded(Color.BLACK, radius)
        }
        val g = GradientDrawable(GradientDrawable.Orientation.TL_BR, intArrayOf(systemColor(system), NAVY2)).apply { cornerRadius = radius }
        return text(activity, fallback, 26f, Color.argb(200, 255, 255, 255), bold = true).apply {
            gravity = Gravity.CENTER
            background = g
        }
    }

    /** Up to two letters for a game without a screenshot yet. */
    fun initials(title: String): String =
        title.split(' ', '-', ':').filter { it.isNotEmpty() && it[0].isLetterOrDigit() }.take(2)
            .joinToString("") { it.substring(0, 1).uppercase() }.ifEmpty { "?" }

    /**
     * A bottom sheet: rounded top, scrolls when taller than the screen, at most 480dp wide
     * (centred in landscape). Add content to [body], then [show].
     */
    class Sheet(private val activity: Activity) {
        val dialog = Dialog(activity, R.style.MnemoSheet)
        val body = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            val p = dp(activity, 18f)
            setPadding(p, dp(activity, 10f), p, dp(activity, 20f))
            background = GradientDrawable().apply {
                setColor(NAVY2)
                val r = dp(activity, 26f).toFloat()
                cornerRadii = floatArrayOf(r, r, r, r, 0f, 0f, 0f, 0f)
            }
            addView(View(activity).apply { background = rounded(LINE, dp(activity, 2f).toFloat()) },
                LinearLayout.LayoutParams(dp(activity, 42f), dp(activity, 4f)).apply {
                    gravity = Gravity.CENTER_HORIZONTAL
                    bottomMargin = dp(activity, 12f)
                })
        }

        fun add(view: View, gapAbove: Float = 0f): Sheet {
            body.addView(view, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                topMargin = dp(activity, gapAbove)
            })
            return this
        }

        fun show(): Sheet {
            dialog.setContentView(ScrollView(activity).apply { isFillViewport = false; addView(body) })
            dialog.window?.let { w ->
                val m = activity.resources.displayMetrics
                w.setGravity(Gravity.BOTTOM)
                w.setLayout(min(m.widthPixels, dp(activity, 480f)), WindowManager.LayoutParams.WRAP_CONTENT)
                w.addFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND)
            }
            dialog.show()
            return this
        }

        fun dismiss() = dialog.dismiss()
    }
}
