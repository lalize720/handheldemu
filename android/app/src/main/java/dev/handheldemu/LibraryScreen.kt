package dev.handheldemu

import android.app.Activity
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.text.Editable
import android.text.TextWatcher
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.BaseAdapter
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.ProgressBar
import android.widget.TextView
import java.text.DateFormat
import java.util.Date

/**
 * The start screen: a searchable list of the player's games, recently played first.
 * All actions go back to [MainActivity] through the callbacks.
 */
class LibraryScreen(
    private val activity: Activity,
    private val library: Library,
    private val onPlay: (Game) -> Unit,
    private val onLongPress: (Game) -> Unit,
    private val onAddFolder: () -> Unit,
    private val onOpenFile: () -> Unit,
    private val onMore: () -> Unit,
) {
    private val dp = activity.resources.displayMetrics.density
    private var query = ""
    private var shown: List<Game> = emptyList()
    private lateinit var list: ListView
    private lateinit var empty: TextView
    private lateinit var progress: ProgressBar
    private lateinit var count: TextView

    private val adapter = object : BaseAdapter() {
        override fun getCount() = shown.size
        override fun getItem(position: Int) = shown[position]
        override fun getItemId(position: Int) = position.toLong()
        override fun getView(position: Int, convertView: View?, parent: ViewGroup?): View {
            val row = (convertView as? LinearLayout) ?: makeRow()
            val g = shown[position]
            val badge = row.getChildAt(0) as TextView
            val texts = row.getChildAt(1) as LinearLayout
            badge.text = g.system
            (badge.background as GradientDrawable).setColor(systemColor(g.system))
            (texts.getChildAt(0) as TextView).text = g.title
            val played = if (g.lastPlayed > 0)
                "Played " + DateFormat.getDateInstance(DateFormat.MEDIUM).format(Date(g.lastPlayed)) else "Not played yet"
            (texts.getChildAt(1) as TextView).text = "$played  ·  ${g.fileName}"
            return row
        }
    }

    fun build(): View {
        val root = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(BG)
        }

        // Title bar
        val bar = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(px(16), px(12), px(8), px(4))
        }
        bar.addView(TextView(activity).apply {
            text = activity.getString(R.string.app_name)
            textSize = 24f
            setTypeface(typeface, Typeface.BOLD)
            setTextColor(Color.WHITE)
        }, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        count = TextView(activity).apply { setTextColor(Color.GRAY); textSize = 13f; setPadding(0, 0, px(8), 0) }
        bar.addView(count)
        progress = ProgressBar(activity).apply { visibility = View.GONE }
        bar.addView(progress, LinearLayout.LayoutParams(px(28), px(28)))
        bar.addView(smallButton("⋮") { onMore() })
        root.addView(bar)

        // Search
        root.addView(EditText(activity).apply {
            hint = "Search games"
            setSingleLine()
            setText(query)
            setTextColor(Color.WHITE)
            setHintTextColor(Color.GRAY)
            addTextChangedListener(object : TextWatcher {
                override fun beforeTextChanged(s: CharSequence?, a: Int, b: Int, c: Int) {}
                override fun onTextChanged(s: CharSequence?, a: Int, b: Int, c: Int) {}
                override fun afterTextChanged(s: Editable?) { query = s?.toString() ?: ""; refresh() }
            })
        }, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            setMargins(px(12), 0, px(12), 0)
        })

        // List, or a hint when it's empty
        list = ListView(activity).apply {
            adapter = this@LibraryScreen.adapter
            divider = null
            setOnItemClickListener { _, _, pos, _ -> onPlay(shown[pos]) }
            setOnItemLongClickListener { _, _, pos, _ -> onLongPress(shown[pos]); true }
        }
        empty = TextView(activity).apply {
            textSize = 15f
            setTextColor(Color.LTGRAY)
            gravity = Gravity.CENTER
            setPadding(px(32), px(32), px(32), px(32))
        }
        root.addView(list, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f))
        root.addView(empty, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f))

        // Bottom buttons
        val buttons = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(px(8), px(4), px(8), px(8))
        }
        val lp = { LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f) }
        buttons.addView(Button(activity).apply { text = "Add games folder"; setOnClickListener { onAddFolder() } }, lp())
        buttons.addView(Button(activity).apply { text = "Open one file"; setOnClickListener { onOpenFile() } }, lp())
        root.addView(buttons)

        refresh()
        return root
    }

    fun refresh() {
        shown = library.sorted(query)
        adapter.notifyDataSetChanged()
        val total = library.all().size
        count.text = if (total > 0) "$total games" else ""
        val isEmpty = shown.isEmpty()
        list.visibility = if (isEmpty) View.GONE else View.VISIBLE
        empty.visibility = if (isEmpty) View.VISIBLE else View.GONE
        empty.text = when {
            total == 0 -> activity.getString(R.string.library_empty)
            else -> "No games match \"$query\""
        }
    }

    fun setScanning(on: Boolean) {
        progress.visibility = if (on) View.VISIBLE else View.GONE
    }

    private fun makeRow(): LinearLayout = LinearLayout(activity).apply {
        orientation = LinearLayout.HORIZONTAL
        gravity = Gravity.CENTER_VERTICAL
        setPadding(px(16), px(10), px(16), px(10))
        addView(TextView(activity).apply {
            gravity = Gravity.CENTER
            textSize = 12f
            setTypeface(typeface, Typeface.BOLD)
            setTextColor(Color.WHITE)
            background = GradientDrawable().apply { cornerRadius = px(6).toFloat() }
        }, LinearLayout.LayoutParams(px(48), px(32)))
        addView(LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(px(14), 0, 0, 0)
            addView(TextView(activity).apply { textSize = 17f; setTextColor(Color.WHITE); setSingleLine() })
            addView(TextView(activity).apply { textSize = 12f; setTextColor(Color.GRAY); setSingleLine() })
        }, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
    }

    private fun smallButton(label: String, action: () -> Unit) = Button(activity).apply {
        text = label
        textSize = 20f
        setBackgroundColor(Color.TRANSPARENT)
        setTextColor(Color.WHITE)
        setOnClickListener { action() }
    }

    private fun px(v: Int) = (v * dp).toInt()

    companion object {
        private val BG = Color.rgb(0x1B, 0x22, 0x36)
        fun systemColor(system: String) = when (system) {
            "GBA" -> Color.rgb(0x5B, 0x3F, 0xB5)
            "GBC" -> Color.rgb(0x1E, 0x88, 0x6B)
            "GB" -> Color.rgb(0x6B, 0x7B, 0x3A)
            else -> Color.DKGRAY
        }
    }
}
