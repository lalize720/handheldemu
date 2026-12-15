package dev.handheldemu

import android.app.Activity
import android.graphics.drawable.GradientDrawable
import android.text.Editable
import android.text.TextWatcher
import android.text.format.DateUtils
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.BaseAdapter
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.HorizontalScrollView
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.ProgressBar
import android.widget.TextView
import kotlin.math.max

/**
 * The start screen: a "Continue playing" card, then a grid of the player's games with the
 * screenshot of where they left each one. Search, system filters and favourites.
 * All actions go back to [MainActivity] through the callbacks.
 */
class LibraryScreen(
    private val activity: Activity,
    private val library: Library,
    private val onOpen: (Game) -> Unit,
    private val onResume: (Game) -> Unit,
    private val onAdd: () -> Unit,
    private val onSettings: () -> Unit,
    private val onPickFolder: () -> Unit,
    private val onOpenFile: () -> Unit,
) {
    /** The screen's root, so tips can be shown over it. */
    lateinit var root: FrameLayout
        private set
    private var query = ""
    private var filter = "All"
    private var shown: List<Game> = emptyList()
    private var columns = 2
    private lateinit var list: ListView
    private lateinit var header: LinearLayout
    private lateinit var empty: TextView
    private lateinit var welcome: View
    private lateinit var fab: View
    private lateinit var progress: ProgressBar
    private lateinit var search: EditText
    private lateinit var chips: LinearLayout

    private val adapter = object : BaseAdapter() {
        override fun getCount() = (shown.size + columns - 1) / columns
        override fun getItem(position: Int) = position
        override fun getItemId(position: Int) = position.toLong()
        override fun getView(position: Int, convertView: View?, parent: ViewGroup?): View {
            val row = LinearLayout(activity).apply {
                orientation = LinearLayout.HORIZONTAL
                setPadding(px(18), 0, px(18), px(12))
            }
            val width = (list.width.takeIf { it > 0 } ?: activity.resources.displayMetrics.widthPixels)
            val cell = (width - px(36) - px(12) * (columns - 1)) / columns
            for (i in 0 until columns) {
                val index = position * columns + i
                val lp = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply { if (i > 0) leftMargin = px(12) }
                if (index < shown.size) row.addView(card(shown[index], cell), lp)
                else row.addView(View(activity), lp)
            }
            return row
        }
    }

    fun build(): View {
        root = FrameLayout(activity).apply {
            background = GradientDrawable().apply {
                gradientType = GradientDrawable.RADIAL_GRADIENT
                gradientRadius = activity.resources.displayMetrics.widthPixels * 0.9f
                setGradientCenter(0.3f, 0f)
                colors = intArrayOf(0xFF3A2A7A.toInt(), Ui.NAVY)
            }
        }
        val column = LinearLayout(activity).apply { orientation = LinearLayout.VERTICAL }
        root.addView(column, FrameLayout.LayoutParams(-1, -1))

        // Title bar: icon, name, scan spinner, settings.
        val bar = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(px(18), px(14), px(14), px(6))
        }
        bar.addView(ImageView(activity).apply {
            setImageDrawable(activity.applicationInfo.loadIcon(activity.packageManager))
        }, LinearLayout.LayoutParams(px(36), px(36)))
        bar.addView(Ui.text(activity, activity.getString(R.string.app_name), 22f, bold = true).apply {
            setPadding(px(10), 0, 0, 0)
        }, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        progress = ProgressBar(activity).apply { visibility = View.GONE }
        bar.addView(progress, LinearLayout.LayoutParams(px(26), px(26)).apply { rightMargin = px(8) })
        bar.addView(Ui.icon(activity, R.drawable.ic_settings, Ui.LAVENDER).apply {
            setPadding(px(12), px(12), px(12), px(12))
            background = Ui.rounded(0x10FFFFFF, px(12).toFloat())
            contentDescription = "Settings"
            setOnClickListener { onSettings() }
        }, LinearLayout.LayoutParams(px(48), px(48)))
        column.addView(bar)

        search = EditText(activity).apply {
            hint = "Search games"
            setSingleLine()
            setText(query)
            textSize = 15f
            setTextColor(Ui.TEXT)
            setHintTextColor(Ui.DIM)
            background = Ui.rounded(Ui.NAVY2, px(12).toFloat(), Ui.LINE, px(1))
            setPadding(px(14), px(10), px(14), px(10))
            addTextChangedListener(object : TextWatcher {
                override fun beforeTextChanged(s: CharSequence?, a: Int, b: Int, c: Int) {}
                override fun onTextChanged(s: CharSequence?, a: Int, b: Int, c: Int) {}
                override fun afterTextChanged(s: Editable?) { query = s?.toString() ?: ""; refresh() }
            })
        }
        column.addView(search, LinearLayout.LayoutParams(-1, -2).apply { setMargins(px(18), px(8), px(18), 0) })

        chips = LinearLayout(activity).apply { orientation = LinearLayout.HORIZONTAL; setPadding(px(18), px(10), px(18), px(8)) }
        column.addView(HorizontalScrollView(activity).apply { isHorizontalScrollBarEnabled = false; addView(chips) })

        header = LinearLayout(activity).apply { orientation = LinearLayout.VERTICAL }
        list = ListView(activity).apply {
            divider = null
            selector = android.graphics.drawable.ColorDrawable(0)
            addHeaderView(header, null, false)
            adapter = this@LibraryScreen.adapter
            clipToPadding = false
            setPadding(0, 0, 0, px(90))  // room for the Add games button
            addOnLayoutChangeListener { v, l, _, r, _, ol, _, or_, _ -> if (r - l != or_ - ol) updateColumns(v.width) }
        }
        empty = Ui.text(activity, "", 15f, Ui.LAVENDER).apply {
            gravity = Gravity.CENTER
            setPadding(px(32), px(32), px(32), px(32))
        }
        welcome = emptyLibraryHelp()
        column.addView(list, LinearLayout.LayoutParams(-1, 0, 1f))
        column.addView(empty, LinearLayout.LayoutParams(-1, 0, 1f))
        column.addView(welcome, LinearLayout.LayoutParams(-1, 0, 1f))

        fab = Ui.text(activity, "＋  Add games", 15f, android.graphics.Color.WHITE, bold = true).apply {
            gravity = Gravity.CENTER
            setPadding(px(20), px(14), px(20), px(14))
            background = Ui.rounded(Ui.PURPLE, px(18).toFloat())
            elevation = px(6).toFloat()
            setOnClickListener { onAdd() }
        }
        root.addView(fab, FrameLayout.LayoutParams(-2, -2, Gravity.BOTTOM or Gravity.END).apply { setMargins(0, 0, px(18), px(22)) })

        refresh()
        return root
    }

    private fun updateColumns(width: Int) {
        val dpWidth = width / activity.resources.displayMetrics.density
        // Big system fonts get wider cards (one column on narrow phones) so titles stay readable.
        val fs = Ui.fontScale(activity)
        val c = max(if (fs >= 1.6f && dpWidth < 420) 1 else 2, (dpWidth / (170 * maxOf(1f, fs))).toInt())
        if (c != columns) { columns = c; adapter.notifyDataSetChanged() }
    }

    fun refresh() {
        val all = library.sorted(query)
        shown = when (filter) {
            "All" -> all
            "★ Favourites" -> all.filter { it.favourite }
            else -> all.filter { it.system == filter }
        }
        buildChips()
        buildHeader()
        adapter.notifyDataSetChanged()
        val total = library.all().size
        search.hint = if (total > 0) "Search $total games" else "Search games"
        val isEmpty = shown.isEmpty()
        list.visibility = if (isEmpty) View.GONE else View.VISIBLE
        // No games at all: step-by-step help instead of a blank list.
        welcome.visibility = if (total == 0) View.VISIBLE else View.GONE
        fab.visibility = if (total == 0) View.GONE else View.VISIBLE
        empty.visibility = if (isEmpty && total > 0) View.VISIBLE else View.GONE
        empty.text = when {
            filter == "★ Favourites" && query.isEmpty() -> "No favourites yet. Tap a game, then ★ Favourite."
            query.isNotEmpty() -> "No games match \"$query\""
            else -> "No $filter games"
        }
    }

    fun setScanning(on: Boolean) {
        progress.visibility = if (on) View.VISIBLE else View.GONE
    }

    private fun buildChips() {
        chips.removeAllViews()
        val options = listOf("All", "GB", "GBC", "GBA", "★ Favourites")
        for (o in options) {
            val on = o == filter
            chips.addView(Ui.text(activity, o, 13f, if (on) Ui.ON_GOLD else Ui.LAVENDER, bold = on).apply {
                setPadding(px(16), px(9), px(16), px(9))
                minHeight = px(40)
                gravity = Gravity.CENTER
                contentDescription = "Show " + when (o) { "All" -> "all games"; "★ Favourites" -> "favourites"; else -> "$o games" }
                background = Ui.rounded(if (on) Ui.GOLD else 0, px(20).toFloat(), if (on) Ui.GOLD else Ui.LINE, px(1))
                setOnClickListener { filter = o; refresh() }
            }, LinearLayout.LayoutParams(-2, -2).apply { rightMargin = px(8) })
        }
    }

    /** "Continue playing" (the last game played) and the "All games" label above the grid. */
    private fun buildHeader() {
        header.removeAllViews()
        val last = if (query.isEmpty() && filter == "All") shown.firstOrNull { it.lastPlayed > 0 } else null
        if (last != null) {
            header.addView(section("Continue playing"))
            val card = LinearLayout(activity).apply {
                orientation = LinearLayout.VERTICAL
                background = Ui.rounded(Ui.CARD, px(18).toFloat(), Ui.LINE, px(1))
                clipToOutline = true
                setOnClickListener { onOpen(last) }
            }
            val width = (list.width.takeIf { it > 0 } ?: activity.resources.displayMetrics.widthPixels) - px(36)
            card.addView(Ui.picture(activity, Saves.picture(activity, last.fileName), last.system, Ui.initials(last.title), 0f),
                LinearLayout.LayoutParams(-1, minOf((width * 0.42f).toInt(), px(220))))
            val info = LinearLayout(activity).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(px(12), px(10), px(12), px(10))
            }
            info.addView(LinearLayout(activity).apply {
                orientation = LinearLayout.VERTICAL
                addView(Ui.text(activity, last.title, 15f, bold = true).apply { setSingleLine() })
                addView(Ui.text(activity, "Played " + DateUtils.getRelativeTimeSpanString(last.lastPlayed), 12f, Ui.DIM))
            }, LinearLayout.LayoutParams(0, -2, 1f))
            val resume = Saves.resumeState(activity, last.fileName).exists()
            info.addView(Ui.text(activity, if (resume) "▶  Resume" else "▶  Play", 13f, Ui.ON_GOLD, bold = true).apply {
                setPadding(px(18), px(12), px(18), px(12))
                background = Ui.rounded(Ui.GOLD, px(12).toFloat())
                setOnClickListener { onResume(last) }
            })
            card.addView(info)
            header.addView(card, LinearLayout.LayoutParams(-1, -2).apply { setMargins(px(18), 0, px(18), px(6)) })
        }
        if (shown.isNotEmpty()) header.addView(section(if (last != null) "All games" else "${shown.size} games"))
    }

    /** Shown while the library is empty: what to do, in three steps, with big buttons. */
    private fun emptyLibraryHelp(): View {
        val box = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(px(24), px(24), px(24), px(24))
        }
        box.addView(Ui.text(activity, "No games yet", 22f, bold = true))
        box.addView(Ui.text(activity, "Mnemo Emu doesn't come with any games. Here's how to add yours:", 15f, Ui.LAVENDER).apply {
            setPadding(0, px(6), 0, px(16))
        })
        val steps = listOf(
            "Put your .gb, .gbc and .gba files in one folder on your phone, for example Download/Games.",
            "Tap \"Choose games folder\" below and pick that folder.",
            "Your games appear here. New ones you add to the folder later show up by themselves.",
        )
        steps.forEachIndexed { i, step ->
            box.addView(LinearLayout(activity).apply {
                orientation = LinearLayout.HORIZONTAL
                setPadding(0, 0, 0, px(12))
                addView(Ui.text(activity, "${i + 1}", 14f, Ui.ON_GOLD, bold = true).apply {
                    gravity = Gravity.CENTER
                    background = Ui.rounded(Ui.GOLD, px(13).toFloat())
                }, (px(26) * maxOf(1f, Ui.fontScale(activity))).toInt().let { LinearLayout.LayoutParams(it, it) })
                addView(Ui.text(activity, step, 15f).apply { setPadding(px(12), px(2), 0, 0) },
                    LinearLayout.LayoutParams(0, -2, 1f))
            })
        }
        box.addView(Ui.button(activity, "Choose games folder") { onPickFolder() },
            LinearLayout.LayoutParams(-1, -2).apply { topMargin = px(8) })
        box.addView(Ui.button(activity, "Open one file instead", primary = false) { onOpenFile() },
            LinearLayout.LayoutParams(-1, -2).apply { topMargin = px(8) })
        box.addView(Ui.text(activity, "No games or BIOS files are included.", 12f, Ui.DIM).apply {
            gravity = Gravity.CENTER
            setPadding(0, px(14), 0, 0)
        })
        return android.widget.ScrollView(activity).apply { addView(box) }
    }

    private fun section(label: String) = Ui.text(activity, label.uppercase(), 12f, Ui.DIM, bold = true).apply {
        letterSpacing = 0.08f
        setPadding(px(18), px(10), px(18), px(8))
    }

    private fun card(g: Game, width: Int): View = LinearLayout(activity).apply {
        orientation = LinearLayout.VERTICAL
        background = Ui.rounded(Ui.CARD, px(14).toFloat(), Ui.LINE, px(1))
        clipToOutline = true
        addView(Ui.picture(activity, Saves.picture(activity, g.fileName), g.system, Ui.initials(g.title), 0f),
            LinearLayout.LayoutParams(-1, (width * 0.66f).toInt()))
        addView(LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(px(9), px(7), px(9), px(9))
            addView(Ui.text(activity, (if (g.favourite) "★ " else "") + g.title, 13f, bold = true).apply {
                setSingleLine()
                ellipsize = android.text.TextUtils.TruncateAt.END
            })
            addView(LinearLayout(activity).apply {
                setPadding(0, px(4), 0, 0)
                addView(Ui.badge(activity, g.system))
            })
        })
        setOnClickListener { onOpen(g) }
        contentDescription = "${g.title}, ${g.system}" + if (g.favourite) ", favourite" else ""
        setOnLongClickListener { onOpen(g); true }
    }

    private fun px(v: Int) = (v * activity.resources.displayMetrics.density).toInt()
}
