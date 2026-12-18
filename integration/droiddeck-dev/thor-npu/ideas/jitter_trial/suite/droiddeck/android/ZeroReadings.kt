package com.droiddeck.launcher.session.zero

import android.os.SystemClock
import java.io.File
import java.io.RandomAccessFile

/** Read just the small fixed records owned by the Zero compositor and layer. */
internal object ZeroReadings {
    fun read(dir: File, since: Long, phaseSince: Long): ZeroLive {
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
        val layer = runCatching {
            val file = File(dir, "jitter-state.bin")
            if (!recent(file)) null else {
                val bytes = ByteArray(384)
                RandomAccessFile(file, "r").use { it.readFully(bytes) }
                ZeroLive.layer(bytes, System.nanoTime(), phaseSince)
            }
        }.getOrNull()
        val sr = line("sr.live")
        val fg = line("fg.live")
        val output = line("output.live")
        val ticks = SystemClock.elapsedRealtime()
        return ZeroLive(layer, ZeroLive.upscale(sr, ticks, since),
            ZeroLive.neuron(fg, ticks, since), ZeroLive.output(output, ticks, since))
    }
}
