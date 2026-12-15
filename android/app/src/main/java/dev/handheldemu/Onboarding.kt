package dev.handheldemu

import android.app.Activity
import android.content.Context
import android.view.Gravity
import android.view.View
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout

/**
 * Help for the first few minutes: a three-page welcome on first launch and one-time tips.
 * Everything shown is remembered, so it appears once; Settings can show it all again.
 */
class Onboarding(private val activity: Activity) {
    private val prefs = activity.getSharedPreferences("onboarding", Context.MODE_PRIVATE)

    val welcomeSeen get() = prefs.getBoolean("welcome", false)

    fun reset() = prefs.edit().clear().apply()

    private class Page(val icon: Int, val title: String, val body: String)

    private val pages = listOf(
        Page(0, "Welcome to Mnemo Emu",
            "Play your own Game Boy, Game Boy Color and Game Boy Advance games on your phone."),
        Page(R.drawable.ic_folder, "Bring your own games",
            "Mnemo Emu doesn't come with any games. Put your .gb, .gbc and .gba files in one folder on " +
                "your phone, then choose that folder. Games you add there later show up by themselves."),
        Page(R.drawable.ic_rewind, "Pick up where you left off",
            "Leaving a game saves your spot, so Resume carries on from there. While playing, hold REW to " +
                "go back a few seconds and tap MENU to save, load, or change the controls and screen."),
    )

    /** Shows the welcome. [onChooseFolder] runs when the player taps the last page's main button. */
    fun showWelcome(onChooseFolder: () -> Unit) {
        prefs.edit().putBoolean("welcome", true).apply()
        val sheet = Ui.Sheet(activity)
        val content = LinearLayout(activity).apply { orientation = LinearLayout.VERTICAL }
        sheet.add(content)
        var page = 0
        fun render() {
            content.removeAllViews()
            val p = pages[page]
            val iconSize = Ui.dp(activity, 64f)
            if (p.icon == 0) {
                content.addView(ImageView(activity).apply {
                    setImageDrawable(activity.applicationInfo.loadIcon(activity.packageManager))
                }, LinearLayout.LayoutParams(iconSize, iconSize).apply { gravity = Gravity.CENTER_HORIZONTAL })
            } else {
                content.addView(Ui.icon(activity, p.icon, Ui.GOLD).apply {
                    val pad = Ui.dp(activity, 16f)
                    setPadding(pad, pad, pad, pad)
                    background = Ui.rounded(Ui.CARD, Ui.dp(activity, 18f).toFloat(), Ui.LINE, Ui.dp(activity, 1f))
                }, LinearLayout.LayoutParams(iconSize, iconSize).apply { gravity = Gravity.CENTER_HORIZONTAL })
            }
            content.addView(Ui.text(activity, p.title, 21f, bold = true).apply {
                gravity = Gravity.CENTER
                setPadding(0, Ui.dp(activity, 14f), 0, Ui.dp(activity, 8f))
            })
            content.addView(Ui.text(activity, p.body, 15f, Ui.LAVENDER).apply {
                gravity = Gravity.CENTER
                setLineSpacing(0f, 1.25f)
            })
            // Page dots
            content.addView(LinearLayout(activity).apply {
                gravity = Gravity.CENTER
                setPadding(0, Ui.dp(activity, 16f), 0, Ui.dp(activity, 16f))
                for (i in pages.indices) addView(View(activity).apply {
                    background = Ui.rounded(if (i == page) Ui.GOLD else Ui.LINE, Ui.dp(activity, 4f).toFloat())
                }, LinearLayout.LayoutParams(Ui.dp(activity, if (i == page) 18f else 8f), Ui.dp(activity, 8f)).apply {
                    leftMargin = Ui.dp(activity, 3f); rightMargin = Ui.dp(activity, 3f)
                })
            })
            val last = page == pages.size - 1
            content.addView(Ui.button(activity, if (last) "Choose games folder" else "Next") {
                if (last) { sheet.dismiss(); onChooseFolder() } else { page++; render() }
            })
            content.addView(Ui.button(activity, if (last) "Later" else if (page == 0) "Skip" else "Back", primary = false) {
                if (last || page == 0) sheet.dismiss() else { page--; render() }
            }, LinearLayout.LayoutParams(-1, -2).apply { topMargin = Ui.dp(activity, 8f) })
        }
        render()
        sheet.show()
    }

    /**
     * Shows a one-time tip card over [root] (once per [key]), with a "Got it" button.
     * [bottomMargin] keeps it clear of buttons at the bottom of the screen.
     */
    fun tip(root: FrameLayout, key: String, text: String, gravity: Int, bottomMargin: Float = 0f) {
        if (prefs.getBoolean("tip.$key", false)) return
        val card = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            val p = Ui.dp(activity, 16f)
            setPadding(p, p, p, Ui.dp(activity, 12f))
            background = Ui.rounded(0xF2171E45.toInt(), Ui.dp(activity, 18f).toFloat(), Ui.GOLD, Ui.dp(activity, 2f))
            elevation = Ui.dp(activity, 8f).toFloat()
            isClickable = true  // touches on the card don't reach the game or list behind it
        }
        card.addView(Ui.text(activity, "Tip", 12f, Ui.GOLD, bold = true))
        card.addView(Ui.text(activity, text, 15f).apply {
            setLineSpacing(0f, 1.25f)
            setPadding(0, Ui.dp(activity, 4f), 0, Ui.dp(activity, 10f))
        })
        card.addView(Ui.text(activity, "Got it", 14f, Ui.ON_GOLD, bold = true).apply {
            this.gravity = Gravity.CENTER
            setPadding(Ui.dp(activity, 18f), Ui.dp(activity, 8f), Ui.dp(activity, 18f), Ui.dp(activity, 8f))
            background = Ui.rounded(Ui.GOLD, Ui.dp(activity, 12f).toFloat())
            setOnClickListener {
                prefs.edit().putBoolean("tip.$key", true).apply()
                root.removeView(card)
            }
        }, LinearLayout.LayoutParams(-2, -2).apply { this.gravity = Gravity.END })
        val m = Ui.dp(activity, 18f)
        root.addView(card, FrameLayout.LayoutParams(minOf(activity.resources.displayMetrics.widthPixels - 2 * m, Ui.dp(activity, 420f)), -2, gravity).apply {
            setMargins(m, m, m, m + Ui.dp(activity, bottomMargin))
        })
    }
}
