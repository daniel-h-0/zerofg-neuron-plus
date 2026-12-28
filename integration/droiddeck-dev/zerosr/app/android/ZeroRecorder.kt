package com.droiddeck.launcher.session.zero

import android.content.Context
import android.os.SystemClock
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

/** Lives in the launcher process so the player can close the panel before the run. */
internal object ZeroRecorder {
    private val lock = Any()
    private var current: Any? = null
    @Volatile var samples = ZeroSamples()
        private set

    fun stop(clear: Boolean = false) = synchronized(lock) {
        current = null
        samples = if (clear) ZeroSamples() else samples.copy(progress = null, note = "Sample canceled.")
    }

    fun changed() = synchronized(lock) {
        if (current != null) finish(null, "Game or settings changed. Start a new sample.")
    }

    private fun finish(result: ZeroSample?, note: String?) {
        current = null
        val recent = if (result == null) samples.recent else listOf(result) + samples.recent.take(1)
        samples = ZeroSamples(note = note, recent = recent)
    }

    fun begin(c: Context, scope: CoroutineScope, settings: ZeroSettings, valid: () -> Boolean): Boolean {
        val ticket = Any()
        val app = c.applicationContext
        val dir = ZeroStorage(app).directory
        val lead = SystemClock.elapsedRealtime() + ZeroMeter.LEAD_MS
        synchronized(lock) {
            if (current != null) return false
            current = ticket
            samples = samples.copy(progress = "Return to play · starting in 5 s", note = null)
        }
        scope.launch {
            try {
                var from = 0L
                var fromNs = 0L
                var meter: ZeroMeter? = null
                while (true) {
                    val now = SystemClock.elapsedRealtime()
                    if (now >= lead && meter == null) {
                        from = now
                        fromNs = System.nanoTime()
                        meter = ZeroMeter(from, fromNs)
                    }
                    // Avoid taking the recorder lock while checking session identity or reading files.
                    val active = valid()
                    if (active && meter != null) meter.add(ZeroReadings.read(dir, from, fromNs))
                    synchronized(lock) {
                        if (current !== ticket) return@launch
                        if (!active) {
                            finish(null, "Game or settings changed. Start a new sample.")
                            return@launch
                        }
                        val left = if (meter == null) lead - now else from + ZeroMeter.DURATION_MS - now
                        if (left <= 0L && meter != null) {
                            val result = meter.finish(settings)
                            when {
                                meter.resized -> finish(null, "Game resolution changed. Use a fixed size to compare samples.")
                                result == null -> finish(null, "The source or engine changed. Start a new sample.")
                                result.lines.isEmpty() -> finish(null, "No complete samples. Check the game and active profile.")
                                else -> finish(result, null)
                            }
                            return@launch
                        }
                        val seconds = (left + 999) / 1000
                        samples = samples.copy(progress = if (meter == null) "Return to play · starting in $seconds s"
                            else "Measuring · $seconds s left")
                    }
                    delay(200)
                }
            } catch (_: Exception) {
                synchronized(lock) {
                    if (current === ticket) finish(null, "Could not finish the sample.")
                }
            }
        }
        return true
    }
}
