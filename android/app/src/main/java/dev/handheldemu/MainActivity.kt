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
import kotlin.math.min

/**
 * Single-activity app: the game library (start screen), then the game screen.
 * ROMs come from folders or files the player picks through the system picker; nothing is bundled.
 */
class MainActivity : Activity(), SurfaceHolder.Callback {

    private var core: NativeCore? = null
    // Linked play: the second game (player 2) and the name its save file uses.
    private var core2: NativeCore? = null
    private var saveName2 = ""
    private var romName2 = ""  // player 2's ROM file name (its cheats are saved under it)
    // Network link play (two phones): the link and which player this phone is.
    private var netPlay: NetPlay? = null
    private var thread: EmulatorThread? = null
    private var romName = ""
    private var surfaceReady = false
    private var surface: SurfaceView? = null
    private var gamepad: GamepadView? = null

    @Volatile private var touchButtons = 0
    @Volatile private var keyButtons = 0

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        // Android 13+ delivers Back through this callback (Android 16 no longer calls onBackPressed).
        if (android.os.Build.VERSION.SDK_INT >= 33) {
            onBackInvokedDispatcher.registerOnBackInvokedCallback(android.window.OnBackInvokedDispatcher.PRIORITY_DEFAULT) {
                if (!goBack()) finish()
            }
        }
        showStartScreen()
    }

    // ------------------------------------------------------------ start screen

    private val library by lazy { Library(this) }
    private var libraryScreen: LibraryScreen? = null
    private var scanning = false

    private fun showStartScreen() {
        val screen = LibraryScreen(
            this, library,
            onOpen = { showGameCard(it) },
            onResume = { playGame(it, resume = true) },
            onAdd = { showAddGames() },
            onSettings = { showLibraryMenu() },
            onPickFolder = { pickFolder() },
            onOpenFile = { pickRom() },
        )
        libraryScreen = screen
        title = getString(R.string.app_name)
        setContentView(screen.build())
        rescanLibrary(quiet = true)
        if (!onboarding.welcomeSeen) onboarding.showWelcome { pickFolder() }
        else showLibraryTip()
    }

    private val onboarding by lazy { Onboarding(this) }

    private fun showLibraryTip() {
        val screen = libraryScreen ?: return
        if (library.all().isEmpty()) return
        onboarding.tip(screen.root, "library", "Tap a game to play it, link it with a friend, or mark it ★ favourite. " +
            "Your spot in each game is saved when you leave it.", Gravity.BOTTOM, bottomMargin = 70f)
    }

    /** Rescans the games folders on a background thread and refreshes the list. */
    private fun rescanLibrary(quiet: Boolean) {
        if (library.folders.isEmpty() || scanning) return
        scanning = true
        libraryScreen?.setScanning(true)
        Thread {
            val found = try { library.rescan() } catch (e: Exception) { -1 }
            runOnUiThread {
                scanning = false
                libraryScreen?.setScanning(false)
                libraryScreen?.refresh()
                showLibraryTip()
                if (!quiet) {
                    val msg = if (found < 0) "Could not read the games folder" else "Found $found games"
                    Toast.makeText(this, msg, Toast.LENGTH_SHORT).show()
                }
            }
        }.start()
    }

    private fun pickFolder() {
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT_TREE).apply {
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION)
        }
        @Suppress("DEPRECATION")
        startActivityForResult(intent, REQUEST_FOLDER)
    }

    /** Starts [game]; with [resume], carries on from where the player left it (if a resume state exists). */
    private fun playGame(game: Game, resume: Boolean = false) {
        val uri = Uri.parse(game.uri)
        val bytes = try {
            contentResolver.openInputStream(uri)?.use { it.readBytes() }
        } catch (e: Exception) { null }
        if (bytes == null) {
            AlertDialog.Builder(this)
                .setTitle(game.title)
                .setMessage(getString(R.string.game_missing))
                .setPositiveButton("Remove from list") { _, _ -> library.remove(game.uri); libraryScreen?.refresh() }
                .setNegativeButton("Cancel", null)
                .show()
            return
        }
        library.markPlayed(game.uri)
        startRom(bytes, game.fileName)
        val c = core ?: return
        val state = Saves.resumeState(this, game.fileName)
        // The game thread hasn't started yet (it waits for the surface), so loading here is safe.
        if (resume && state.exists() && !c.loadState(state.readBytes()))
            Toast.makeText(this, "Couldn't resume; starting from the in-game save", Toast.LENGTH_LONG).show()
    }

    /** The card shown when a game is tapped in the library: picture, Play/Resume, link options, saves. */
    private fun showGameCard(game: Game) {
        val hasSave = saveFileFor(game.fileName).exists() || saveFileFor(player2SaveName(game.fileName)).exists()
        val states = stateFilesFor(game.fileName)
        val canResume = Saves.resumeState(this, game.fileName).exists()
        val sheet = Ui.Sheet(this)
        val pic = Ui.picture(this, Saves.picture(this, game.fileName), game.system, Ui.initials(game.title), Ui.dp(this, 14f).toFloat())
        val m = resources.displayMetrics
        val picHeight = minOf((minOf(m.widthPixels, Ui.dp(this, 480f)) - Ui.dp(this, 36f)) * 0.5f, m.heightPixels * 0.25f).toInt()
        sheet.body.addView(pic, LinearLayout.LayoutParams(-1, picHeight).apply { bottomMargin = Ui.dp(this@MainActivity, 12f) })
        sheet.add(LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            addView(Ui.text(this@MainActivity, game.title, 18f, bold = true), LinearLayout.LayoutParams(0, -2, 1f))
            addView(Ui.badge(this@MainActivity, game.system))
        })
        val details = buildList {
            add(if (game.lastPlayed > 0) "Played " + android.text.format.DateUtils.getRelativeTimeSpanString(game.lastPlayed) else "Not played yet")
            val slots = Saves.slotCount(this@MainActivity, game.fileName)
            if (slots > 0) add("$slots save state" + if (slots > 1) "s" else "")
            if (hasSave) add("in-game save")
        }.joinToString("  ·  ")
        sheet.add(Ui.text(this, details, 12f, Ui.DIM), 2f)
        sheet.add(Ui.button(this, if (canResume) "▶  Resume" else "▶  Play") { sheet.dismiss(); playGame(game, resume = canResume) }, 14f)
        val tiles = listOf(
            Ui.tile(this, R.drawable.ic_link, "Link on\nthis phone") { sheet.dismiss(); pickLinkPartner(game) },
            Ui.tile(this, R.drawable.ic_wifi, "Link with\na friend") { sheet.dismiss(); showWifiLink(game) },
            Ui.tile(this, if (game.favourite) R.drawable.ic_star else R.drawable.ic_star_outline, if (game.favourite) "Favourite" else "Add to\nfavourites") {
                library.setFavourite(game.uri, !game.favourite)
                libraryScreen?.refresh()
                sheet.dismiss()
            },
        )
        sheet.add(Ui.row(this, tiles), 12f)
        sheet.add(Ui.divider(this), 14f)
        if (canResume) {
            sheet.add(Ui.listRow(this, R.drawable.ic_restart, "Start from the in-game save") { sheet.dismiss(); playGame(game, resume = false) })
            sheet.add(Ui.divider(this))
        }
        sheet.add(Ui.listRow(this, R.drawable.ic_remove, "Remove from list") {
            sheet.dismiss()
            library.remove(game.uri)
            libraryScreen?.refresh()
            if (library.folders.isNotEmpty())
                Toast.makeText(this, getString(R.string.removed_note), Toast.LENGTH_LONG).show()
        })
        if (hasSave || states.isNotEmpty()) {
            sheet.add(Ui.divider(this))
            sheet.add(Ui.listRow(this, R.drawable.ic_delete, "Delete save data…", color = Ui.DANGER) {
                sheet.dismiss()
                confirmDeleteSaves(game, hasSave, states)
            })
        }
        sheet.show()
    }

    /** The "Add games" button: a folder (scanned, kept up to date) or one file. */
    private fun showAddGames() {
        AlertDialog.Builder(this)
            .setTitle("Add games")
            .setItems(arrayOf("Choose a games folder", "Open one file")) { _, which ->
                if (which == 0) pickFolder() else pickRom()
            }
            .show()
    }

    private fun confirmDeleteSaves(game: Game, hasSave: Boolean, states: List<File>) {
        val slots = states.count { !it.name.endsWith(".resume.state") }
        val what = buildList {
            if (hasSave) add("the in-game save")
            if (slots > 0) add("$slots save state" + if (slots > 1) "s" else "")
            if (slots < states.size) add("the resume point")
        }.joinToString(" and ")
        AlertDialog.Builder(this)
            .setTitle("Delete save data?")
            .setMessage("This deletes $what for ${game.title}. It can't be undone.")
            .setPositiveButton("Delete") { _, _ ->
                saveFileFor(game.fileName).delete()
                saveFileFor(player2SaveName(game.fileName)).delete()
                states.forEach { it.delete(); Saves.pictureFor(it).delete() }
                Saves.picture(this, game.fileName).delete()
                libraryScreen?.refresh()
                Toast.makeText(this, "Save data deleted", Toast.LENGTH_SHORT).show()
            }
            .setNegativeButton("Cancel", null)
            .show()
    }

    private fun showLibraryMenu() {
        val bios = if (biosFile().exists()) getString(R.string.remove_bios) else getString(R.string.add_bios)
        val items = mutableListOf("Rescan games folders", "Games folders…", bios, "About", "Open one file…",
            "Show the welcome and tips again")
        AlertDialog.Builder(this)
            .setTitle("Settings")
            .setItems(items.toTypedArray()) { _, which ->
                when (which) {
                    0 -> if (library.folders.isEmpty()) pickFolder() else rescanLibrary(quiet = false)
                    1 -> showFolders()
                    2 -> if (biosFile().exists()) {
                        biosFile().delete()
                        Toast.makeText(this, "GBA BIOS removed", Toast.LENGTH_SHORT).show()
                    } else {
                        AlertDialog.Builder(this)
                            .setMessage(getString(R.string.bios_note))
                            .setPositiveButton("Choose file") { _, _ -> pickFile(REQUEST_BIOS) }
                            .setNegativeButton("Cancel", null)
                            .show()
                    }
                    3 -> AlertDialog.Builder(this).setTitle(getString(R.string.app_name))
                        .setMessage(getString(R.string.intro)).setPositiveButton("OK", null).show()
                    4 -> pickRom()
                    5 -> { onboarding.reset(); onboarding.showWelcome { pickFolder() } }
                }
            }
            .show()
    }

    private fun showFolders() {
        val folders = library.folders.toList()
        val names = folders.map { folderLabel(it) }.toTypedArray()
        AlertDialog.Builder(this)
            .setTitle("Games folders")
            .setItems(if (names.isEmpty()) arrayOf("No folders yet") else names) { _, which ->
                if (folders.isEmpty()) return@setItems
                AlertDialog.Builder(this)
                    .setMessage("Stop using ${names[which]}? Its games leave the list; your saves are kept.")
                    .setPositiveButton("Remove") { _, _ ->
                        library.removeFolder(folders[which])
                        libraryScreen?.refresh()
                    }
                    .setNegativeButton("Cancel", null)
                    .show()
            }
            .setPositiveButton("Add folder") { _, _ -> pickFolder() }
            .setNegativeButton("Close", null)
            .show()
    }

    /** "primary:Games/GBA" style tree ids become "Games/GBA". */
    private fun folderLabel(uri: String): String {
        val id = try { android.provider.DocumentsContract.getTreeDocumentId(Uri.parse(uri)) } catch (e: Exception) { uri }
        return id.substringAfter(':').ifEmpty { "Phone storage" }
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
            REQUEST_FOLDER -> {
                library.addFolder(uri)
                rescanLibrary(quiet = false)
            }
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
    }

    /** A file chosen with the single-file picker: add it to the library, then play it. */
    private fun openRom(uri: Uri) {
        val name = displayName(uri)
        val bytes = try {
            contentResolver.openInputStream(uri)?.use { it.readBytes() }
        } catch (e: Exception) { null }
        if (bytes == null) {
            Problems.show(this, "Couldn't open the file", Problems.UNREADABLE)
            return
        }
        val header = bytes.copyOf(min(bytes.size, Library.HEADER_BYTES))
        library.addFile(uri, name, header, bytes.size.toLong())
        library.markPlayed(uri.toString())
        startRom(bytes, name)
    }

    private fun startRom(bytes: ByteArray, name: String) {
        Problems.archiveMessage(name)?.let { Problems.show(this, "Unzip the game first", it); return }
        try {
            val newCore = NativeCore.open(bytes, name)
            // A GBA BIOS dump is optional; without one the built-in replacement is used.
            if (newCore.systemName.contains("Advance") && biosFile().exists()) newCore.loadBios(biosFile().readBytes())
            stopGame()
            core = newCore
            romName = name
            currentSlot = 1
            saveFile().takeIf { it.exists() }?.let { newCore.saveRam = it.readBytes() }
            applyCheatsNow(newCore, name)
            showGameScreen(newCore)
        } catch (e: Exception) {
            Problems.show(this, "Couldn't start the game", Problems.romMessage(name, e.message))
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
                    GamepadView.ACTION_SAVE -> saveToSlot(currentSlot)
                    GamepadView.ACTION_LOAD -> loadFromSlot(currentSlot)
                    GamepadView.ACTION_FAST_FORWARD -> setFastForward(thread?.fastForward != true)
                    GamepadView.ACTION_MENU -> showMenu()
                }
            }
            onRewind = { setRewinding(it) }
        }
        // Touching the screen brings hidden on-screen buttons back.
        sv.setOnTouchListener { v, e ->
            if (pad.visibility != View.VISIBLE) pad.visibility = View.VISIBLE
            // Linked play: tapping a game gives it the controls.
            if (core2 != null && netPlay == null && e.action == MotionEvent.ACTION_DOWN) {
                val player = if (screenArea(v.width, v.height, 1).contains(e.x.toInt(), e.y.toInt())) 1 else 0
                if (thread?.activePlayer != player) switchPlayer()
            }
            true
        }
        root.addView(sv, FrameLayout.LayoutParams(-1, -1))
        root.addView(pad, FrameLayout.LayoutParams(-1, -1))
        rootLayout = root
        editBar = null
        // Auto-hide (on by default): a controller that is already connected hides the touch buttons
        // from the start; touching the screen brings them back.
        if (settings.autoHide && controllerConnected()) pad.visibility = View.GONE
        if (netPlay == null) onboarding.tip(root, "game",
            "Hold REW to go back a few seconds. Tap FF for 4× speed. " +
                "Tap MENU to save, load, change the controls or screen, and quit.", Gravity.CENTER)
        surface = sv
        gamepad = pad
        setContentView(root)
        window.decorView.systemUiVisibility = View.SYSTEM_UI_FLAG_FULLSCREEN or
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
        title = "$romName (${core.systemName})"
        if (netPlay != null) Toast.makeText(this, getString(R.string.wifi_link_started), Toast.LENGTH_LONG).show()
        else if (core2 != null) Toast.makeText(this, getString(R.string.link_started), Toast.LENGTH_LONG).show()
    }

    // ------------------------------------------------------------ linked play (two games, one phone)

    private fun switchPlayer() {
        val t = thread ?: return
        t.activePlayer = 1 - t.activePlayer
        t.redrawRequested = true
        Toast.makeText(this, "Controls: player ${t.activePlayer + 1}", Toast.LENGTH_SHORT).show()
    }

    /** Player 2's save file: its own game's save, or a separate one when both run the same game. */
    private fun player2SaveName(fileName: String) = "$fileName.player2"

    private fun isGbFamily(system: String) = system != "GBA"

    private fun pickLinkPartner(first: Game) {
        val partners = library.sorted().filter { isGbFamily(it.system) == isGbFamily(first.system) }
        val labels = partners.map { if (it.uri == first.uri) "${it.title} (same game, second save)" else it.title }
        AlertDialog.Builder(this)
            .setTitle("Link ${first.title} with…")
            .setItems(labels.toTypedArray()) { _, which -> startLinked(first, partners[which]) }
            .setNegativeButton("Cancel", null)
            .show()
    }

    private fun startLinked(a: Game, b: Game) {
        val bytesA = readGame(a) ?: return
        val bytesB = if (b.uri == a.uri) bytesA else readGame(b) ?: return
        var c1: NativeCore? = null
        var c2: NativeCore? = null
        try {
            c1 = NativeCore.open(bytesA, a.fileName)
            c2 = NativeCore.open(bytesB, b.fileName)
            if (!c1.link(c2)) throw IllegalArgumentException(getString(R.string.link_mismatch))
            for (c in listOf(c1, c2)) {
                if (c.systemName.contains("Advance") && biosFile().exists()) c.loadBios(biosFile().readBytes())
            }
            stopGame()
            library.markPlayed(a.uri)
            library.markPlayed(b.uri)
            core = c1
            core2 = c2
            romName = a.fileName
            saveName2 = if (b.uri == a.uri) player2SaveName(b.fileName) else b.fileName
            currentSlot = 1
            saveFile().takeIf { it.exists() }?.let { c1.saveRam = it.readBytes() }
            saveFileFor(saveName2).takeIf { it.exists() }?.let { c2.saveRam = it.readBytes() }
            romName2 = b.fileName
            applyCheatsNow(c1, a.fileName)
            applyCheatsNow(c2, b.fileName)
            showGameScreen(c1)
        } catch (e: Exception) {
            c2?.close()
            c1?.close()
            Problems.show(this, "Couldn't link the games", Problems.romMessage("one of the games", e.message))
        }
    }

    // ------------------------------------------------------------ link over Wi-Fi (two phones)

    private var linkDialog: AlertDialog? = null
    private var hostServer: java.net.ServerSocket? = null
    private var beacon: LanBeacon? = null
    private var scanner: LanScanner? = null
    @Volatile private var pendingLink: NetLink? = null
    @Volatile private var linkCancelled = false
    private var multicastLock: android.net.wifi.WifiManager.MulticastLock? = null

    private fun showWifiLink(game: Game) {
        AlertDialog.Builder(this)
            .setTitle("Link ${game.title} over Wi‑Fi")
            .setMessage(getString(R.string.wifi_link_intro))
            .setPositiveButton("Host") { _, _ -> hostWifiLink(game) }
            .setNeutralButton("Join") { _, _ -> joinWifiLink(game) }
            .setNegativeButton("Cancel", null)
            .show()
    }

    private fun family(game: Game) = if (isGbFamily(game.system)) 0 else 1

    private fun hostWifiLink(game: Game) {
        linkCancelled = false
        val rom = readGame(game) ?: return
        val save = saveFileFor(game.fileName).takeIf { it.exists() }?.readBytes() ?: ByteArray(0)
        val server = try {
            java.net.ServerSocket().apply { reuseAddress = true; bind(java.net.InetSocketAddress(NetLink.PORT)) }
        } catch (e: Exception) {
            Problems.show(this, "Couldn't start hosting", Problems.networkMessage(e))
            return
        }
        hostServer = server
        beacon = LanBeacon(game.title, family(game)).also { it.start() }
        val address = NetLink.localAddress() ?: "unknown (are you on Wi‑Fi?)"
        linkDialog = AlertDialog.Builder(this)
            .setTitle("Waiting for a friend…")
            .setMessage(getString(R.string.wifi_host_waiting, address))
            .setNegativeButton("Cancel") { _, _ -> cancelWifiLink() }
            .setCancelable(false)
            .show()
        Thread({
            try {
                val link = NetLink.accept(server)
                pendingLink = link
                runOnUiThread { stopAnnouncing() }
                val clock = NetLink.localClock()
                link.sendHeader(NetLink.Header(family(game), game.title, game.fileName, clock))
                val theirs = link.readHeader()
                if (theirs.family != family(game)) throw java.io.IOException(getString(R.string.link_mismatch))
                runOnUiThread { linkDialog?.setMessage("Linking with ${theirs.title}…") }
                link.sendGame(NetLink.Game(rom, save))
                val friend = link.readGame()
                runOnUiThread {
                    linkDialog?.dismiss()
                    startWifiLinked(link, 0, game.fileName, rom, save, theirs.fileName, friend.rom, friend.save, clock)
                }
            } catch (e: Exception) {
                wifiLinkFailed(e)
            }
        }, "wifi-host").start()
    }

    private fun joinWifiLink(game: Game) {
        linkCancelled = false
        val rom = readGame(game) ?: return
        val found = mutableListOf<HostedGame>()
        val adapter = android.widget.ArrayAdapter<String>(this, android.R.layout.simple_list_item_1)
        val wifi = applicationContext.getSystemService(WIFI_SERVICE) as? android.net.wifi.WifiManager
        multicastLock = wifi?.createMulticastLock("handheldemu-link")?.apply { setReferenceCounted(false); acquire() }
        scanner = LanScanner { host ->
            runOnUiThread {
                if (host.family != family(game)) return@runOnUiThread
                found += host
                adapter.add("${host.title}  (${host.address})")
            }
        }.also { it.start() }
        linkDialog = AlertDialog.Builder(this)
            .setTitle("Looking for games on this Wi‑Fi…")
            .setAdapter(adapter) { _, which -> connectWifiLink(game, rom, found[which].address) }
            .setPositiveButton("Enter address") { _, _ -> askHostAddress(game, rom) }
            .setNegativeButton("Cancel") { _, _ -> cancelWifiLink() }
            .setCancelable(false)
            .show()
    }

    private fun askHostAddress(game: Game, rom: ByteArray) {
        stopAnnouncing()
        val input = android.widget.EditText(this).apply {
            hint = "192.168.1.23"
            inputType = android.text.InputType.TYPE_CLASS_PHONE
        }
        AlertDialog.Builder(this)
            .setTitle("Host's address")
            .setMessage("Shown on your friend's phone while it waits.")
            .setView(input)
            .setPositiveButton("Join") { _, _ -> connectWifiLink(game, rom, input.text.toString().trim()) }
            .setNegativeButton("Cancel", null)
            .show()
    }

    private fun connectWifiLink(game: Game, rom: ByteArray, address: String) {
        stopAnnouncing()
        val save = saveFileFor(game.fileName).takeIf { it.exists() }?.readBytes() ?: ByteArray(0)
        linkDialog = AlertDialog.Builder(this)
            .setTitle("Joining…")
            .setMessage("Connecting to $address")
            .setNegativeButton("Cancel") { _, _ -> cancelWifiLink() }
            .setCancelable(false)
            .show()
        Thread({
            try {
                val link = NetLink.connect(address)
                pendingLink = link
                val host = link.readHeader()
                link.sendHeader(NetLink.Header(family(game), game.title, game.fileName, 0))
                if (host.family != family(game)) throw java.io.IOException(getString(R.string.link_mismatch))
                runOnUiThread { linkDialog?.setMessage("Linking with ${host.title}…") }
                val friend = link.readGame()
                link.sendGame(NetLink.Game(rom, save))
                runOnUiThread {
                    linkDialog?.dismiss()
                    startWifiLinked(link, 1, host.fileName, friend.rom, friend.save, game.fileName, rom, save, host.clock)
                }
            } catch (e: Exception) {
                wifiLinkFailed(e)
            }
        }, "wifi-join").start()
    }

    private fun wifiLinkFailed(e: Exception) {
        val cancelled = linkCancelled
        pendingLink?.close()
        pendingLink = null
        runOnUiThread {
            stopAnnouncing()
            linkDialog?.dismiss()
            if (!cancelled)
                Problems.show(this, "Wi‑Fi link didn't start", Problems.networkMessage(e))
        }
    }

    private fun stopAnnouncing() {
        beacon?.shutdown(); beacon = null
        scanner?.shutdown(); scanner = null
        try { hostServer?.close() } catch (_: Exception) {}
        hostServer = null
        multicastLock?.release(); multicastLock = null
    }

    private fun cancelWifiLink() {
        linkCancelled = true
        stopAnnouncing()
        pendingLink?.close()
        pendingLink = null
    }

    /**
     * Both phones build the same pair: player 1 is the host's game, player 2 the joiner's.
     * The built-in BIOS and the host's clock are used on both so the copies match exactly.
     */
    private fun startWifiLinked(link: NetLink, localPlayer: Int, name1: String, rom1: ByteArray, save1: ByteArray,
                                name2: String, rom2: ByteArray, save2: ByteArray, clock: Long) {
        pendingLink = null
        var c1: NativeCore? = null
        var c2: NativeCore? = null
        try {
            c1 = NativeCore.open(rom1, name1)
            c2 = NativeCore.open(rom2, name2)
            if (!c1.link(c2)) throw IllegalArgumentException(getString(R.string.link_mismatch))
            for ((c, s) in listOf(c1 to save1, c2 to save2)) {
                c.setFixedClock(clock)
                if (s.isNotEmpty()) c.saveRam = s
            }
            stopGame()
            core = c1
            core2 = c2
            romName = if (localPlayer == 0) name1 else name2
            saveName2 = ""
            currentSlot = 1
            link.startPlaying()
            netPlay = NetPlay(link, localPlayer) { reason ->
                if (netPlay?.link === link) {
                    stopGame()
                    showStartScreen()
                    Problems.show(this, "Link ended", "$reason. Anything either of you saved in the game is kept " +
                        "on your own phone.")
                }
            }
            showGameScreen(if (localPlayer == 0) c1 else c2)
        } catch (e: Exception) {
            link.close()
            c2?.close()
            c1?.close()
            Problems.show(this, "Couldn't link the games", Problems.romMessage("one of the games", e.message))
        }
    }

    // ------------------------------------------------------------ cheats

    private fun cheatList(name: String) = CheatList(File(filesDir, "cheats"), name)

    /** Before the emulator thread starts: turns on the game's saved cheats. */
    private fun applyCheatsNow(c: NativeCore, name: String) {
        val codes = cheatList(name).activeCodes
        if (codes.isEmpty()) return
        val error = c.setCheats(codes)
        if (error.isNotEmpty()) Toast.makeText(this, Problems.cheatMessage(error), Toast.LENGTH_LONG).show()
    }

    /** The game the cheats menu works on: the one with the controls. */
    private fun cheatTarget(): Pair<NativeCore, String>? {
        val c = core ?: return null
        val c2 = core2
        return if (c2 != null && thread?.activePlayer == 1) c2 to romName2 else c to romName
    }

    private fun showCheats() {
        val (target, name) = cheatTarget() ?: return resume()
        val list = cheatList(name)
        val cheats = list.cheats
        val builder = AlertDialog.Builder(this).setTitle("Cheats")
        if (cheats.isEmpty()) {
            builder.setMessage(getString(R.string.cheats_empty))
        } else {
            builder.setMultiChoiceItems(cheats.map { it.name }.toTypedArray(), cheats.map { it.enabled }.toBooleanArray()) {
                _, which, on -> cheats[which].enabled = on
            }
        }
        var next: (() -> Unit)? = null
        builder.setPositiveButton("Done", null)
            .setNeutralButton("Add cheat") { _, _ -> next = { editCheat(target, list, null) } }
        if (cheats.isNotEmpty()) builder.setNegativeButton("Edit or delete") { _, _ -> next = { pickCheatToEdit(target, list) } }
        builder.setOnDismissListener {
            list.save()
            thread?.requestCheats(target, list.activeCodes)
            next?.invoke() ?: resume()
        }.show()
    }

    private fun pickCheatToEdit(target: NativeCore, list: CheatList) {
        var picked = false
        AlertDialog.Builder(this)
            .setTitle("Edit which cheat?")
            .setItems(list.cheats.map { it.name }.toTypedArray()) { _, which -> picked = true; editCheat(target, list, which) }
            .setOnDismissListener { if (!picked) showCheats() }
            .show()
    }

    /** Adds a cheat ([index] null) or edits one, then goes back to the cheat list. */
    private fun editCheat(target: NativeCore, list: CheatList, index: Int?, draftName: String? = null, draftCode: String? = null) {
        val existing = index?.let { list.cheats[it] }
        val isGba = target.systemName.contains("Advance")
        val nameField = android.widget.EditText(this).apply {
            hint = "Name, e.g. Infinite money"
            setSingleLine()
            setText(draftName ?: existing?.name ?: "")
        }
        val codeField = android.widget.EditText(this).apply {
            hint = if (isGba) "82025BC4 0063\n(one code per line)" else "010138CD or 00A-17B-C49\n(one code per line)"
            minLines = 3
            typeface = android.graphics.Typeface.MONOSPACE
            inputType = android.text.InputType.TYPE_CLASS_TEXT or android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE or
                android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS or android.text.InputType.TYPE_TEXT_FLAG_CAP_CHARACTERS
            setText(draftCode ?: existing?.code ?: "")
        }
        val box = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(48, 16, 48, 0)
            addView(nameField)
            addView(codeField)
            addView(TextView(this@MainActivity).apply {
                text = getString(if (isGba) R.string.cheats_formats_gba else R.string.cheats_formats_gb)
                textSize = 12f
                setPadding(0, 12, 0, 0)
            })
        }
        var next: () -> Unit = { showCheats() }
        val builder = AlertDialog.Builder(this)
            .setTitle(if (existing == null) "Add cheat" else "Edit cheat")
            .setView(box)
            .setPositiveButton("Save") { _, _ ->
                val code = codeField.text.toString().trim()
                val name = nameField.text.toString().trim().ifEmpty { code.lineSequence().first() }
                val error = if (code.isEmpty()) "Type the cheat's code" else target.checkCheat(code)
                if (error.isNotEmpty()) {
                    Toast.makeText(this, if (code.isEmpty()) error else Problems.cheatMessage(error), Toast.LENGTH_LONG).show()
                    next = { editCheat(target, list, index, nameField.text.toString(), codeField.text.toString()) }
                } else if (existing == null) {
                    list.cheats.add(Cheat(name, code, enabled = true))
                } else {
                    existing.name = name
                    existing.code = code
                }
            }
            .setNegativeButton("Cancel", null)
        if (existing != null) builder.setNeutralButton("Delete") { _, _ -> list.cheats.removeAt(index) }
        builder.setOnDismissListener { list.save(); next() }.show()
    }

    private fun readGame(game: Game): ByteArray? {
        val bytes = try {
            contentResolver.openInputStream(Uri.parse(game.uri))?.use { it.readBytes() }
        } catch (e: Exception) { null }
        if (bytes == null) Toast.makeText(this, getString(R.string.game_missing), Toast.LENGTH_LONG).show()
        return bytes
    }

    /** Where the game image goes: top of the screen in portrait, centred in landscape. */
    private fun screenArea(w: Int, h: Int, player: Int): Rect {
        val c = core ?: return Rect(0, 0, w, h)
        val portrait = h > w
        val c2 = core2
        if (c2 != null && netPlay != null) {
            // Network link: only this phone's game, laid out like a single game.
            val g = if (player == 1) c2 else c
            val box = if (portrait) Rect(0, 24, w, (h * 0.55f).toInt() + 24) else Rect(0, 0, w, h)
            return ScreenSettings.place(box, g.width, g.height, screenSettings.scale)
        }
        if (c2 != null) {
            // Two linked games: stacked in portrait, side by side in landscape.
            val box = when {
                portrait && player == 0 -> Rect(0, 24, w, 24 + (h * 0.6f).toInt() / 2)
                portrait -> Rect(0, 24 + (h * 0.6f).toInt() / 2, w, 24 + (h * 0.6f).toInt())
                player == 0 -> Rect(0, 0, w / 2, h)
                else -> Rect(w / 2, 0, w, h)
            }
            val g = if (player == 0) c else c2
            return ScreenSettings.place(box.apply { inset(6, 6) }, g.width, g.height, screenSettings.scale)
        }
        val box = if (portrait) Rect(0, 24, w, (h * 0.55f).toInt() + 24) else Rect(0, 0, w, h)
        return ScreenSettings.place(box, c.width, c.height, screenSettings.scale)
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
        thread = EmulatorThread(c, surface!!.holder, { touchButtons or keyButtons or stickButtons }, ::screenArea,
            screenSettings, core2, netPlay) { message ->
            Toast.makeText(this, message, Toast.LENGTH_SHORT).show()
        }.also { it.start() }
        gamepad?.fastForwardOn = false
        if (rewindSetFor !== c) {
            rewindSetFor = c
            thread?.requestRewind(if (core2 != null) 0.0 else settings.rewindSeconds.toDouble())
        }
    }

    // Rewind keeps its history in the game's native session, so it is set up once per game.
    private var rewindSetFor: NativeCore? = null

    private fun setRewinding(on: Boolean) {
        val t = thread ?: return
        if (on && (core2 != null || netPlay != null)) {
            Toast.makeText(this, getString(R.string.rewind_linked), Toast.LENGTH_SHORT).show()
            return
        }
        if (on && settings.rewindSeconds == 0) {
            Toast.makeText(this, getString(R.string.rewind_off), Toast.LENGTH_SHORT).show()
            return
        }
        t.rewinding = on
    }

    private fun setFastForward(on: Boolean) {
        if (on && netPlay != null) {
            Toast.makeText(this, getString(R.string.wifi_no_ff), Toast.LENGTH_SHORT).show()
            return
        }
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

    private fun linkedStatesOff(): Boolean {
        if (core2 == null) return false
        Toast.makeText(this, getString(R.string.link_no_states), Toast.LENGTH_SHORT).show()
        return true
    }

    private fun saveToSlot(slot: Int) {
        if (linkedStatesOff()) return
        currentSlot = slot
        thread?.requestSaveState(stateFile(slot), "slot $slot")
    }

    private fun loadFromSlot(slot: Int) {
        if (linkedStatesOff()) return
        currentSlot = slot
        thread?.requestLoadState(stateFile(slot), "slot $slot")
    }

    private fun stopThread() {
        val t = thread
        t?.shutdown()
        thread = null
        writeSave()
        val c = core
        if (t != null && c != null) {
            t.savePicture(Saves.picture(this, romName))
            val resume = Saves.resumeState(this, romName)
            if (core2 == null && netPlay == null) {
                try { resume.parentFile?.mkdirs(); resume.writeBytes(c.saveState()) } catch (_: Exception) { resume.delete() }
            } else {
                // Linked play changed the in-game save, so an older resume point would undo that.
                resume.delete()
                if (core2 != null && netPlay == null) Saves.resumeState(this, romName2).delete()
            }
        }
    }

    private fun stopGame() {
        stopThread()
        netPlay?.link?.close()
        netPlay = null
        val a = core
        val b = core2
        if (a != null && b != null) a.unlink(b)
        b?.close()
        core2 = null
        a?.close()
        core = null
    }

    private fun saveFile(): File = saveFileFor(romName)

    private fun saveFileFor(name: String): File = Saves.saveFile(this, name)

    private fun stateFilesFor(name: String): List<File> = Saves.stateFiles(this, name)

    private fun writeSave() {
        val c = core ?: return
        val n = netPlay
        if (n != null) {
            // Network link: only this phone's own game is saved; the friend's copy is thrown away.
            val mine = (if (n.localPlayer == 0) c else core2)?.saveRam ?: return
            if (mine.isNotEmpty()) saveFile().writeBytes(mine)
            return
        }
        val data = c.saveRam
        if (data.isNotEmpty()) saveFile().writeBytes(data)
        val c2 = core2 ?: return
        val data2 = c2.saveRam
        if (data2.isNotEmpty()) saveFileFor(saveName2).writeBytes(data2)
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
        if (!goBack()) {
            @Suppress("DEPRECATION")
            super.onBackPressed()
        }
    }

    /** Back from a game returns to the library. False when there is nothing to go back from. */
    private fun goBack(): Boolean {
        if (core == null) return false
        stopGame()
        showStartScreen()
        return true
    }

    // ------------------------------------------------------------ menu and control settings

    private val settings by lazy { ControlSettings(this) }
    private val screenSettings by lazy { ScreenSettings(this) }
    private var rootLayout: FrameLayout? = null
    private var editBar: View? = null
    private var lastInputDevice: InputDevice? = null

    /** Pauses the game and shows the pause sheet: back, save/load with slot pictures, settings, quit. */
    private fun showMenu() {
        val t = thread ?: return
        t.paused = true
        var keepPaused = false
        val sheet = Ui.Sheet(this)
        fun then(action: () -> Unit) { keepPaused = true; sheet.dismiss(); action() }
        val title = library.all().firstOrNull { it.fileName == romName }?.title ?: romName
        sheet.add(LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            addView(Ui.text(this@MainActivity, title, 17f, bold = true).apply { setSingleLine() }, LinearLayout.LayoutParams(0, -2, 1f))
            addView(Ui.text(this@MainActivity, "Paused", 12f, Ui.DIM))
        })
        sheet.add(Ui.button(this, "▶  Back to game") { sheet.dismiss() }, 12f)
        if (core2 == null) {
            sheet.add(Ui.row(this, listOf(
                Ui.tile(this, R.drawable.ic_save, "Save") { sheet.dismiss(); saveToSlot(currentSlot) },
                Ui.tile(this, R.drawable.ic_load, "Load") { sheet.dismiss(); loadFromSlot(currentSlot) },
                Ui.tile(this, R.drawable.ic_rewind, "Rewind\n" + rewindLabel(settings.rewindSeconds)) { then { showRewindOptions() } },
                Ui.tile(this, R.drawable.ic_screen, "Screen") { then { showScreenOptions() } },
            )), 12f)
            val slots = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL }
            fun fillSlots() {
                slots.removeAllViews()
                for (slot in 1..STATE_SLOTS) {
                    val current = slot == currentSlot
                    val cell = LinearLayout(this).apply {
                        orientation = LinearLayout.VERTICAL
                        background = Ui.rounded(Ui.CARD, Ui.dp(this@MainActivity, 10f).toFloat(),
                            if (current) Ui.GOLD else Ui.LINE, Ui.dp(this@MainActivity, if (current) 2f else 1f))
                        clipToOutline = true
                        setOnClickListener { currentSlot = slot; fillSlots() }
                    }
                    val state = stateFile(slot)
                    val pic = Ui.screenshot(this, Saves.pictureFor(state))
                    val h = Ui.dp(this, 42f)
                    if (state.exists() && pic != null) cell.addView(android.widget.ImageView(this).apply {
                        setImageDrawable(pic); scaleType = android.widget.ImageView.ScaleType.CENTER_CROP
                    }, LinearLayout.LayoutParams(-1, h))
                    else cell.addView(Ui.text(this, if (state.exists()) "●" else "＋", 15f, Ui.LINE).apply { gravity = Gravity.CENTER },
                        LinearLayout.LayoutParams(-1, h))
                    cell.addView(Ui.text(this, "Slot $slot", 10f, if (current) Ui.GOLD else Ui.DIM).apply {
                        gravity = Gravity.CENTER; setPadding(0, Ui.dp(this@MainActivity, 3f), 0, Ui.dp(this@MainActivity, 4f))
                    })
                    slots.addView(cell, LinearLayout.LayoutParams(0, -2, 1f).apply { if (slot > 1) leftMargin = Ui.dp(this@MainActivity, 6f) })
                }
            }
            fillSlots()
            sheet.add(slots, 10f)
            sheet.add(Ui.text(this, "Tap a slot, then Save or Load.", 11f, Ui.DIM).apply { gravity = Gravity.CENTER }, 6f)
        } else {
            val tiles = mutableListOf<View>()
            if (netPlay == null) tiles += Ui.tile(this, R.drawable.ic_link, "Switch\ncontrols") { sheet.dismiss(); switchPlayer() }
            tiles += Ui.tile(this, R.drawable.ic_screen, "Screen") { then { showScreenOptions() } }
            sheet.add(Ui.row(this, tiles), 12f)
        }
        sheet.add(Ui.divider(this), 12f)
        sheet.add(Ui.listRow(this, R.drawable.ic_controls, "Controls", "Layout, controller") { then { showControlsMenu() } })
        if (netPlay == null) {
            val on = cheatTarget()?.let { cheatList(it.second).cheats.count { c -> c.enabled } } ?: 0
            sheet.add(Ui.divider(this))
            sheet.add(Ui.listRow(this, R.drawable.ic_cheats, "Cheats", if (on > 0) "$on on" else "") { then { showCheats() } })
        }
        sheet.add(Ui.divider(this))
        sheet.add(Ui.listRow(this, R.drawable.ic_quit, if (netPlay != null) "End the Wi‑Fi link" else "Quit to library", color = Ui.DANGER) {
            keepPaused = true
            sheet.dismiss()
            goBack()
        })
        sheet.dialog.setOnDismissListener { if (!keepPaused) resume() }
        sheet.show()
    }

    /** On-screen buttons and physical controller settings. */
    private fun showControlsMenu() {
        var keepPaused = false
        val rows = mutableListOf<Pair<String, () -> Unit>>()
        rows += "Move and resize on-screen buttons" to { keepPaused = true; startLayoutEditor() }
        rows += "On-screen buttons opacity" to { keepPaused = true; showOpacityDialog() }
        rows += ((if (settings.quickSaveButtons) "✓ " else "    ") + "Quick SAVE / LOAD buttons on screen") to {
            settings.quickSaveButtons = !settings.quickSaveButtons
            gamepad?.relayout()
        }
        rows += ((if (settings.vibrate) "✓ " else "    ") + "Vibrate when on-screen buttons are pressed") to {
            settings.vibrate = !settings.vibrate
        }
        rows += ((if (settings.autoHide) "✓ " else "    ") + "Hide on-screen buttons while using a controller") to {
            settings.autoHide = !settings.autoHide
            if (!settings.autoHide) gamepad?.visibility = View.VISIBLE
        }
        rows += "Set up controller buttons" to {
            keepPaused = true
            ControllerSetup(this, settings) { resume() }.start(lastInputDevice)
        }
        rows += "Reset controller buttons" to {
            settings.resetMapping(lastInputDevice)
            Toast.makeText(this, "Controller buttons reset to defaults", Toast.LENGTH_SHORT).show()
        }
        AlertDialog.Builder(this)
            .setTitle("Controls")
            .setItems(rows.map { it.first }.toTypedArray()) { _, which -> rows[which].second() }
            .setNegativeButton("Back to game", null)
            .setOnDismissListener { if (!keepPaused) resume() }
            .show()
    }

    /**
     * Screen options. The game stays paused and the last frame is redrawn after each change,
     * so the effect is visible behind the dialog.
     */
    private fun rewindLabel(seconds: Int) = if (seconds == 0) "off" else "$seconds seconds"

    private fun showRewindOptions() {
        val choices = listOf(0, 5, 10, 20, 30)
        AlertDialog.Builder(this)
            .setTitle("Rewind: hold REW to go back")
            .setSingleChoiceItems(choices.map { rewindLabel(it) }.toTypedArray(), choices.indexOf(settings.rewindSeconds)) { d, which ->
                settings.rewindSeconds = choices[which]
                thread?.requestRewind(if (core2 != null) 0.0 else choices[which].toDouble())
                d.dismiss()
            }
            .setOnDismissListener { resume() }
            .show()
    }

    private fun showScreenOptions() {
        val system = core?.systemName ?: ""
        val isGb = !system.contains("Color") && !system.contains("Advance")
        val s = screenSettings
        val rows = mutableListOf<Pair<String, () -> Unit>>()
        rows += "Size: ${s.scale.label}" to {
            choose("Size", ScaleMode.values().map { it.label }, s.scale.ordinal) { s.scale = ScaleMode.values()[it] }
        }
        rows += "Filter: ${s.filter.label}" to {
            choose("Filter", ScreenFilter.values().map { it.label }, s.filter.ordinal) { s.filter = ScreenFilter.values()[it] }
        }
        if (isGb) {
            rows += "Game Boy colours: ${s.gbPalette.label}" to {
                choose("Game Boy colours", GbPalette.values().map { it.label }, s.gbPalette.ordinal) { s.gbPalette = GbPalette.values()[it] }
            }
        } else {
            rows += ((if (s.colorCorrection) "✓ " else "    ") + "Colour correction (looks like the real screen)") to {
                s.colorCorrection = !s.colorCorrection
                screenChanged()
                showScreenOptions()
            }
        }
        var reopening = false
        AlertDialog.Builder(this)
            .setTitle("Screen options")
            .setItems(rows.map { it.first }.toTypedArray()) { _, which -> reopening = true; rows[which].second() }
            .setPositiveButton("Back to game", null)
            .setOnDismissListener { if (!reopening) resume() }
            .show()
    }

    /** A single-choice list; applies the pick, redraws, and goes back to Screen options. */
    private fun choose(title: String, labels: List<String>, current: Int, apply: (Int) -> Unit) {
        AlertDialog.Builder(this)
            .setTitle(title)
            .setSingleChoiceItems(labels.toTypedArray(), current) { d, which ->
                apply(which)
                screenChanged()
                d.dismiss()
            }
            .setOnDismissListener { showScreenOptions() }
            .show()
    }

    private fun screenChanged() {
        thread?.redrawRequested = true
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
            background = Ui.rounded(0xEE171E45.toInt(), Ui.dp(this@MainActivity, 14f).toFloat())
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

    private fun controllerConnected(): Boolean = InputDevice.getDeviceIds().any { id ->
        val d = InputDevice.getDevice(id) ?: return@any false
        !d.isVirtual && (d.sources and InputDevice.SOURCE_GAMEPAD == InputDevice.SOURCE_GAMEPAD ||
            d.sources and InputDevice.SOURCE_JOYSTICK == InputDevice.SOURCE_JOYSTICK)
    }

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
        if (bits and GamepadView.ACTION_REWIND != 0 && event.repeatCount == 0) setRewinding(true)
        keyButtons = keyButtons or (bits and 0x3FF)
        return true
    }

    override fun onKeyUp(keyCode: Int, event: KeyEvent): Boolean {
        val bits = settings.mapping(event.device)[keyCode] ?: 0
        if (core == null || bits == 0) return super.onKeyUp(keyCode, event)
        if (bits and GamepadView.ACTION_FAST_FORWARD != 0) setFastForward(false)
        if (bits and GamepadView.ACTION_REWIND != 0) setRewinding(false)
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
        private const val REQUEST_FOLDER = 3
        private const val STATE_SLOTS = 5
        private const val STICK_DEAD_ZONE = 0.5f
    }
}
