package com.droiddeck.launcher.session.zero

import android.os.SystemClock
import java.io.File
import java.io.RandomAccessFile

/** Read just the small fixed records owned by the Zero compositor and layer. */
internal object ZeroReadings {
    /**
     * [session] and [launch] are when this session and this game launch began, for the layer's
     * state lines (ZeroLive.state). 0 is unknown: the sample recorder has no use for them.
     */
    fun read(dir: File, since: Long, phaseSince: Long, session: Long = 0L, launch: Long = 0L): ZeroLive {
        val now = System.currentTimeMillis()
        fun recent(file: File) = file.isFile && now - file.lastModified() in 0..ZeroLive.MAX_MS
        fun line(name: String) = runCatching {
            val file = File(dir, name)
            if (!recent(file) || file.length() !in 1..191L) null else {
                val bytes = ByteArray(192)
                val n = file.inputStream().use { it.read(bytes) }
                if (n in 1..191) String(bytes, 0, n, Charsets.US_ASCII) else null
            }
        }.getOrNull()
        val ledger = runCatching {
            val file = File(dir, "jitter-state.bin")
            if (!recent(file)) null else {
                val bytes = ByteArray(384)
                RandomAccessFile(file, "r").use { it.readFully(bytes) }
                bytes
            }
        }.getOrNull()
        val phase = System.nanoTime()
        val layer = ledger?.let { ZeroLive.layer(it, phase, phaseSince) }
        val producer = ledger?.let { ZeroLive.producer(it, phase) } ?: 0
        // The layer writes its state once a change. The file's age says nothing: its stamps do.
        val state = runCatching {
            val file = File(dir, "layer.state")
            if (!file.isFile || file.length() !in 1..ZeroLive.STATE_BYTES.toLong()) null else {
                val bytes = ByteArray(ZeroLive.STATE_BYTES + 1)
                val n = file.inputStream().use { it.read(bytes) }
                if (n in 1..ZeroLive.STATE_BYTES) String(bytes, 0, n, Charsets.US_ASCII) else null
            }
        }.getOrNull()
        val sr = line("sr.live")
        val fg = line("fg.live")
        val output = line("output.live")
        val hold = line("hold.live")
        val ticks = SystemClock.elapsedRealtime()
        return ZeroLive(layer, ZeroLive.upscale(sr, ticks, since),
            ZeroLive.neuron(fg, ticks, since), ZeroLive.output(output, ticks, since),
            ZeroLive.state(state, producer, ticks, session, launch),
            ZeroLive.hold(hold, ticks, since, producer))
    }
}
