package dev.handheldemu

import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.DataInputStream
import java.io.DataOutputStream
import java.io.IOException
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.NetworkInterface
import java.net.ServerSocket
import java.net.Socket
import java.net.SocketTimeoutException
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit

/**
 * Link cable between two phones on the same Wi-Fi.
 *
 * Both phones run both games (the host's game is player 1, the joiner's is player 2),
 * linked exactly as on one phone. Only the buttons travel over the network, so the
 * two copies stay identical as long as they start the same: at the start each phone
 * sends the other its game and its save, and the host's clock is used for both.
 *
 * Connection steps (TCP):
 *  1. Both send a small [Header] and check that the games can link.
 *  2. The host sends its game and save, then the joiner sends its own (one at a
 *     time, so neither side blocks writing while the other is writing too).
 *  3. Each frame, both send their buttons [DELAY_FRAMES] frames ahead, and every
 *     [HASH_INTERVAL] frames a hash of the picture to catch the games drifting apart.
 */
class NetLink private constructor(private val socket: Socket) : AutoCloseable {

    /** What each phone says first. [family] is 0 for GB/GBC, 1 for GBA. */
    data class Header(val family: Int, val title: String, val fileName: String, val clock: Long)

    /** A phone's game, as sent in step 2. */
    class Game(val rom: ByteArray, val save: ByteArray)

    private val input = DataInputStream(BufferedInputStream(socket.getInputStream(), 1 shl 16))
    private val output = DataOutputStream(BufferedOutputStream(socket.getOutputStream(), 1 shl 16))
    private val inputs = LinkedBlockingQueue<Long>()  // frame shl 32 or buttons
    private val hashes = ConcurrentHashMap<Int, Long>()
    @Volatile var closed = false
        private set
    /** True when the other phone ended the link on purpose (rather than the connection dropping). */
    @Volatile var partnerLeft = false
        private set

    fun sendHeader(h: Header) = write {
        writeInt(MAGIC)
        writeInt(VERSION)
        writeByte(h.family)
        writeUTF(h.title.take(200))
        writeUTF(h.fileName.take(200))
        writeLong(h.clock)
    }

    /** Reads the other phone's header; throws with a readable message if it isn't this app. */
    fun readHeader(): Header {
        if (input.readInt() != MAGIC) throw IOException("That device isn't running this emulator")
        val v = input.readInt()
        if (v != VERSION) throw IOException("The other phone has a different version of the app. Update both to the same version.")
        return Header(input.readUnsignedByte(), input.readUTF(), input.readUTF(), input.readLong())
    }

    fun sendGame(g: Game) = write {
        writeInt(g.rom.size); write(g.rom)
        writeInt(g.save.size); write(g.save)
    }

    fun readGame(): Game {
        val rom = readBlock(MAX_ROM)
        val save = readBlock(MAX_SAVE)
        return Game(rom, save)
    }

    private fun readBlock(max: Int): ByteArray {
        val n = input.readInt()
        if (n < 0 || n > max) throw IOException("Bad data from the other phone")
        return ByteArray(n).also { input.readFully(it) }
    }

    /** After the game exchange: reads buttons and hashes in the background. */
    fun startPlaying() {
        socket.soTimeout = 0
        Thread({
            try {
                while (true) {
                    when (input.readUnsignedByte()) {
                        MSG_INPUT -> {
                            val frame = input.readInt()
                            val buttons = input.readInt()
                            inputs.put(frame.toLong() shl 32 or (buttons.toLong() and 0xFFFFFFFFL))
                        }
                        MSG_HASH -> {
                            val frame = input.readInt()
                            hashes[frame] = input.readLong()
                        }
                        MSG_BYE -> { partnerLeft = true; break }
                        else -> break
                    }
                }
            } catch (_: IOException) {
            } finally {
                closed = true
            }
        }, "netlink-reader").apply { isDaemon = true }.start()
    }

    fun sendInput(frame: Int, buttons: Int) = write { writeByte(MSG_INPUT); writeInt(frame); writeInt(buttons) }

    fun sendHash(frame: Int, hash: Long) = write { writeByte(MSG_HASH); writeInt(frame); writeLong(hash) }

    /**
     * The other phone's buttons for [frame], waiting up to [timeoutMs]. Null on timeout
     * or once the link is closed. Frames arrive in order, one per frame.
     */
    fun takeInput(frame: Int, timeoutMs: Long): Int? {
        val v = inputs.poll(timeoutMs, TimeUnit.MILLISECONDS) ?: return null
        val f = (v shr 32).toInt()
        if (f != frame) throw IOException("Link out of step (frame $f, expected $frame)")
        return v.toInt()
    }

    /** The other phone's picture hash for [frame], if it has arrived (removes it). */
    fun takeHash(frame: Int): Long? = hashes.remove(frame)

    private inline fun write(block: DataOutputStream.() -> Unit) {
        if (closed) return
        try {
            synchronized(output) {
                output.block()
                output.flush()
            }
        } catch (_: IOException) {
            closed = true
        }
    }

    /** Ends the link, telling the other phone. */
    override fun close() {
        if (!closed) write { writeByte(MSG_BYE) }
        closed = true
        try { socket.close() } catch (_: IOException) {}
    }

    companion object {
        const val PORT = 47810
        const val BEACON_PORT = 47811
        /** Buttons are sent this many frames ahead, hiding up to ~50 ms of network delay. */
        const val DELAY_FRAMES = 3
        const val HASH_INTERVAL = 120
        private const val MAGIC = 0x48454D55  // "HEMU"
        private const val VERSION = 1
        private const val MSG_INPUT = 1
        private const val MSG_HASH = 2
        private const val MSG_BYE = 3
        private const val MAX_ROM = 64 shl 20
        private const val MAX_SAVE = 1 shl 20
        private const val HANDSHAKE_TIMEOUT_MS = 30_000

        /** Waits for one phone to join. Close [server] from another thread to cancel. */
        fun accept(server: ServerSocket): NetLink {
            val s = server.accept()
            s.tcpNoDelay = true
            s.soTimeout = HANDSHAKE_TIMEOUT_MS
            return NetLink(s)
        }

        fun connect(host: String, port: Int = PORT): NetLink {
            val s = Socket()
            s.connect(InetSocketAddress(host, port), 5000)
            s.tcpNoDelay = true
            s.soTimeout = HANDSHAKE_TIMEOUT_MS
            return NetLink(s)
        }

        /** This phone's address on the local network, for showing to the player. */
        fun localAddress(): String? = try {
            NetworkInterface.getNetworkInterfaces().toList()
                .filter { it.isUp && !it.isLoopback }
                .flatMap { it.inetAddresses.toList() }
                .firstOrNull { it is Inet4Address && it.isSiteLocalAddress }?.hostAddress
        } catch (_: Exception) { null }

        /** Local date and time as seconds, counted like Unix time, for the shared game clock. */
        fun localClock(): Long {
            val now = System.currentTimeMillis()
            return (now + java.util.TimeZone.getDefault().getOffset(now)) / 1000
        }
    }
}

/** A game being hosted on the network, as announced by [LanBeacon]. */
data class HostedGame(val address: String, val title: String, val family: Int)

/** Announces a hosted game on the local network once a second, so joiners can find it. */
class LanBeacon(private val title: String, private val family: Int) : Thread("lan-beacon") {
    @Volatile private var running = true
    init { isDaemon = true }

    override fun run() {
        try {
            DatagramSocket().use { s ->
                s.broadcast = true
                val data = "HEMU1|$family|${title.replace('|', ' ').take(80)}".toByteArray(Charsets.UTF_8)
                val target = InetAddress.getByName("255.255.255.255")
                while (running) {
                    try { s.send(DatagramPacket(data, data.size, target, NetLink.BEACON_PORT)) } catch (_: IOException) {}
                    sleep(1000)
                }
            }
        } catch (_: Exception) {
        }
    }

    fun shutdown() { running = false; interrupt() }
}

/** Listens for [LanBeacon]s and reports each host once. */
class LanScanner(private val onFound: (HostedGame) -> Unit) : Thread("lan-scanner") {
    @Volatile private var running = true
    private var socket: DatagramSocket? = null
    init { isDaemon = true }

    override fun run() {
        val seen = HashSet<String>()
        try {
            DatagramSocket(null).use { s ->
                socket = s
                s.reuseAddress = true
                s.broadcast = true
                s.bind(InetSocketAddress(NetLink.BEACON_PORT))
                s.soTimeout = 500
                val buf = ByteArray(512)
                while (running) {
                    val p = DatagramPacket(buf, buf.size)
                    try { s.receive(p) } catch (_: SocketTimeoutException) { continue }
                    val parts = String(p.data, 0, p.length, Charsets.UTF_8).split('|', limit = 3)
                    if (parts.size != 3 || parts[0] != "HEMU1") continue
                    val address = p.address.hostAddress ?: continue
                    if (seen.add(address)) onFound(HostedGame(address, parts[2], parts[1].toIntOrNull() ?: 0))
                }
            }
        } catch (_: Exception) {
        }
    }

    fun shutdown() { running = false; socket?.close() }
}
