package com.droiddeck.launcher.session.zero

import java.nio.ByteBuffer
import java.nio.ByteOrder

/** Native receipts are optional. A missing or old receipt is never evidence of success. */
internal data class ZeroLive(
    val layer: Layer? = null,
    val sr: Upscale? = null,
    val npu: Neuron? = null,
    val output: Output? = null,
    val state: State? = null,
    val hold: Hold? = null,
) {
    data class Layer(
        val w: Int, val h: Int, val active: Boolean, val draws: Int, val pattern: Int,
        val frame: Long, val atNs: Long, private val producer: Int,
    ) {
        fun sameSource(other: Layer) = producer == other.producer && w == other.w && h == other.h
        override fun toString() = "Layer(${w}x$h)"
    }
    /** Adjacent SR draws inside a single receipt. A gap is measured in missed corrections. */
    data class CorrectionOrder(val switches: Int, val longestGap: Int) {
        fun possible(total: Int, grid: Int): Boolean {
            val missed = total - grid
            if (switches == 0) return (grid == 0 || missed == 0) && longestGap == missed
            if (switches !in 1 until total || longestGap !in 1..missed) return false
            // Runs alternate. Their lengths must account for every hit
            // and miss, with at least one miss run of exactly longestGap.
            val runs = switches + 1
            return (runs / 2..(runs + 1) / 2).any { gaps ->
                runs - gaps <= grid && longestGap + gaps - 1 <= missed && missed <= longestGap * gaps
            }
        }
    }
    data class Upscale(
        val w: Int, val h: Int, val ow: Int, val oh: Int, val route: Int, val flags: Int,
        val total: Int, val grid: Int, val locked: Int, val detail: Int, val endMs: Long,
        val split: Int = 0, val current: Int = 0, val timeline: Int = 0,
        val resizes: Int = 0, val order: CorrectionOrder? = null,
    ) {
        val supported get() = flags and 1 != 0
        val temporal get() = flags and 2 != 0
        val strength get() = flags and 4 != 0
        val taaSkip get() = flags and 8 != 0
        val wantsDetail get() = flags and 16 != 0
    }
    /** FG copy into the worker canvas. Independent of the SR input and the panel. */
    data class Fit(val w: Int, val h: Int, val scaled: Boolean, val pw: Int, val ph: Int)

    data class Neuron(
        val height: Int, val mode: Int, val attempts: Int, val completed: Int,
        val requested: Int, val generated: Int, val meanUs: Int, val endMs: Long,
        val fit: Fit? = null,
    )
    enum class Engine { GPU, STOPPED, READY, OPENING, UNAVAILABLE, UNSUPPORTED }
    /** Each P2 group has one real endpoint. [sources] counts complete groups
     * and [generated] their extra slots. Neither counts distinct images. */
    data class Output(val engine: Engine, val periodMs: Int, val sources: Int, val generated: Int, val endMs: Long) {
        val neuron get() = engine != Engine.GPU
        val sourceRate get() = (sources * 1000 + periodMs / 2) / periodMs
        val outputRate get() = ((sources + generated) * 1000 + periodMs / 2) / periodMs
    }
    /**
     * The layer's own word on the game's process: [ACTIVE], or the number of the reason it does
     * not jitter. A number from the layer's fixed list, never its log text. Written once a
     * change, so it is no sample: [at] is when that state began.
     */
    data class State(val code: Int, val at: Long) {
        val active get() = code == ACTIVE
        companion object { const val ACTIVE = 100 }
    }
    /**
     * What held the temporal resolve in the compositor's last half second: its hold bits, and
     * the verdict of its check on the picture for each draw class. [mine] says they belong to
     * the process whose frames the ledger carries now. A verdict outlives its game.
     */
    data class Hold(val mask: Int, val verdict: Int, val low: Int, val mine: Boolean, val endMs: Long) {
        val skipped get() = verdict == VERDICT_SKIP || mask and SKIP != 0
        companion object {
            const val VERDICT_SKIP = 2
            /** The hold bits, as jitter_verify.h has them. */
            const val UNVERIFIED = 1
            const val DRAWS = 2
            const val DEAD = 4
            const val SKIP = 8
            const val NOPROBE = 16
            const val SCREEN = 32
            /** Separate from the verifier bits. No verdict exists for an unmatched tag. */
            const val UNMATCHED = 64
        }
    }
    /** [state] and [hold] explain missing frames. They are not frames. */
    val hasFrames get() = layer != null || sr != null || npu != null || output != null

    companion object {
        const val MAX_MS = 2200L
        /** layer.state holds eight short lines at most. */
        const val STATE_BYTES = 1024

        private fun dimensions(vararg values: Int) = values.all { it in 1..32768 }

        private class Fields(val at: Long, val numbers: List<Int>) {
            operator fun get(i: Int) = numbers[i]
        }

        /** Read only fields with a defined range. Logs and raw application strings never enter the panel. */
        private fun fields(raw: String?, tag: String, size: Int, now: Long, since: Long): Fields? {
            if (raw == null || raw.length !in 1..191) return null
            val parts = raw.split(' ')
            if (parts.size != size + 2 || parts.first() != tag) return null
            if (parts.drop(1).any { it.isEmpty() || it.any { c -> c !in '0'..'9' } }) return null
            val at = parts[1].toLongOrNull() ?: return null
            if (at <= 0 || at < since || at > now || now - at > MAX_MS) return null
            return Fields(at, parts.drop(2).map { it.toIntOrNull() ?: return null })
        }

        fun upscale(raw: String?, now: Long, since: Long = 0L): Upscale? {
            val changing = raw?.startsWith("S4 ") == true
            val ordered = raw?.startsWith("S5 ") == true
            val recent = ordered || changing || raw?.startsWith("S3 ") == true
            val f = when {
                ordered -> fields(raw, "S5", 15, now, since)
                changing -> fields(raw, "S4", 14, now, since)
                recent -> fields(raw, "S3", 13, now, since)
                else -> fields(raw, "S2", 10, now, since)
            } ?: return null
            val sr = Upscale(f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[8], f[9], f.at,
                if (recent) f[10] else 0, if (recent) f[11] else 0, if (recent) f[12] else 0,
                if (changing) f[13] else 0, if (ordered) CorrectionOrder(f[13], f[14]) else null)
            return sr.takeIf {
                dimensions(it.w, it.h, it.ow, it.oh) && (it.route in 0..4 || recent && it.route == 5) && it.flags in 0..31 &&
                    it.total in 1..4096 && it.grid <= it.total && it.locked <= it.total && it.detail <= it.locked &&
                    (it.grid == 0 || it.route != 0 && it.supported) && (it.locked == 0 || it.temporal) &&
                    (it.detail == 0 || it.wantsDetail) &&
                    it.current <= it.total && it.split <= it.total &&
                    it.timeline <= minOf(it.current, it.split) &&
                    (it.current + it.split == 0 || it.supported &&
                        (it.route == 3 || it.route == 5 && it.current == 0)) &&
                    (it.order == null || it.route == 5 && it.supported && it.strength &&
                        it.order.possible(it.total, it.grid)) &&
                    (!changing || it.route in 4..5 && it.supported && !it.temporal &&
                        it.w <= it.ow && it.h <= it.oh && (it.w < it.ow || it.h < it.oh) &&
                        it.resizes in 1 until it.total)
            }
        }

        // Validate the measured nfit::Plan, never infer a canvas from the requested profile.
        private fun fit(f: Fields): Fit? {
            val ch = f[0]
            if (ch != 720 && ch != 1080) return null
            val cw = ch * 16 / 9
            val w = f[7]
            val h = f[8]
            val pw = f[10]
            val ph = f[11]
            if (w !in 16..8192 || h !in 16..8192 || w > 4*h || h > 4*w ||
                (w == 1280 && h == 720) || (w == 1920 && h == 1080) ||
                pw !in 1..cw || ph !in 1..ch) return null
            when (f[9]) {
                1 -> if (pw != w || ph != h) return null
                2 -> {
                    if (pw > 4*w || ph > 4*h || 4*pw < w || 4*ph < h) return null
                    if (cw*h <= ch*w) {
                        if (pw != cw || ph != (2*h*cw + w)/(2*w)) return null
                    } else if (ph != ch || pw != (2*w*ch + h)/(2*h)) return null
                }
                else -> return null
            }
            return Fit(w, h, f[9] == 2, pw, ph)
        }

        fun neuron(raw: String?, now: Long, since: Long = 0L): Neuron? {
            val fitted = raw?.startsWith("N3 ") == true
            val f = (if (fitted) fields(raw, "N3", 12, now, since) else fields(raw, "N2", 7, now, since))
                ?: return null
            val fit = if (fitted) fit(f) ?: return null else null
            val n = Neuron(f[0], f[1], f[2], f[3], f[4], f[5], f[6], f.at, fit)
            return n.takeIf {
                (it.height == 720 || it.height == 1080) && it.mode in 1..255 &&
                    it.attempts in 1..4096 && it.completed <= it.attempts &&
                    it.requested in it.attempts..(3 * it.attempts) && it.generated <= it.requested &&
                    it.generated in it.completed..(3 * it.completed) &&
                    it.requested - it.generated in (it.attempts - it.completed)..(3 * (it.attempts - it.completed)) &&
                    it.meanUs <= 10_000_000 && (it.completed != 0 || it.meanUs == 0)
            }
        }

        fun output(raw: String?, now: Long, since: Long = 0L): Output? {
            val f = fields(raw, "P2", 4, now, since) ?: return null
            if (f[0] !in Engine.entries.indices || f[1] !in 500..2000 || f[2] !in 1..4096 || f[3] > f[2] * 3) return null
            return Output(Engine.entries[f[0]], f[1], f[2], f[3], f.at)
        }

        fun hold(raw: String?, now: Long, since: Long = 0L, producer: Int = 0): Hold? {
            val f = fields(raw, "H1", 4, now, since) ?: return null
            if (f[0] !in 0..Hold.UNMATCHED || f[1] !in 0..2 || f[2] !in 0..1) return null
            if (f[0] == Hold.UNMATCHED && (f[1] != 0 || f[2] != 0 || f[3] == 0)) return null
            return Hold(f[0], f[1], f[2], f[3] != 0 && f[3] == producer, f.at)
        }

        private class Record(val at: Long, val process: Int, val code: Int)

        /** One "L1 <ms> <process> <code>" line per process. Any other text and the file says nothing. */
        private fun records(raw: String?): List<Record>? {
            if (raw == null || raw.length !in 1..STATE_BYTES || !raw.endsWith('\n')) return null
            val lines = raw.dropLast(1).split('\n')
            if (lines.size > 16) return null
            val all = lines.map { line ->
                val parts = line.split(' ')
                if (parts.size != 4 || parts[0] != "L1") return null
                if (parts.drop(1).any { it.isEmpty() || it.any { c -> c !in '0'..'9' } }) return null
                val at = parts[1].toLongOrNull() ?: return null
                val process = parts[2].toIntOrNull() ?: return null
                val code = parts[3].toIntOrNull() ?: return null
                if (at <= 0 || process <= 0 || code !in 1..999) return null
                Record(at, process, code)
            }
            return all.takeIf { it.map { r -> r.process }.distinct().size == it.size }
        }

        /**
         * The game's line in layer.state. Helper processes load the layer too, so the file has a
         * line for each. The game is the process whose frames the ledger carries ([producer]):
         * only its line counts, if it was written in this session ([session], 0 when unknown).
         * Without a ledger no process presents through the layer, so a line that says its process
         * can jitter explains nothing. The game is then the process that last gave a reason
         * since this launch began ([launch], 0 when unknown: no line counts).
         * Times are CLOCK_BOOTTIME milliseconds.
         */
        fun state(raw: String?, producer: Int, now: Long, session: Long = 0L, launch: Long = 0L): State? {
            val all = records(raw) ?: return null
            if (producer > 0) {
                val own = all.firstOrNull { it.process == producer } ?: return null
                return if (own.at in session..now) State(own.code, own.at) else null
            }
            if (launch <= 0) return null
            val last = all.filter { it.at in launch..now && it.code < State.ACTIVE }.maxByOrNull { it.at }
            return last?.let { State(it.code, it.at) }
        }

        /** The ledger's newest frame. [at] is where its slot starts. */
        private class Slot(val buf: ByteBuffer, val process: Int, val frame: Long, val at: Int, val stamp: Long)

        /** Same 384-byte layout for both versions. Match jitter_ledger_format. */
        private fun ledgerFormat(buf: ByteBuffer): Boolean {
            val flags = buf.getInt(12)
            val wide = flags ushr 8
            val version = buf.getInt(8)
            if (version == 1) return wide == 0
            val tags = buf.getInt(380)
            if (version != 2 || wide == 0 || flags and 1 == 0 ||
                tags and Int.MIN_VALUE == 0 || tags and 0x3f000000 == 0) return false
            for (shift in 0..21 step 3) {
                if (wide ushr shift and 7 != 0 && tags ushr shift and 7 != 0) return false
            }
            return true
        }

        private fun slot(bytes: ByteArray, nowNs: Long): Slot? {
            if (bytes.size < 384) return null
            val buf = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
            val seq = buf.getInt(0)
            val frame = buf.getLong(48)
            val process = buf.getInt(40)
            if (seq == 0 || seq and 1 != 0 || seq != buf.getInt(376) ||
                buf.getInt(4) != 0x544a4954 || !ledgerFormat(buf) || frame < 0 || process <= 0) return null
            val at = 56 + (frame and 7L).toInt() * 40
            val stamp = buf.getLong(at + 8)
            if (buf.getLong(at) != frame || stamp <= 0 || stamp > nowNs ||
                nowNs - stamp > MAX_MS * 1_000_000) return null
            return Slot(buf, process, frame, at, stamp)
        }

        /**
         * The process whose frames the ledger carries now, or 0. Unlike [layer] this accepts a
         * device the layer could not jitter on: it has no swapchain size and no jitter, but the
         * layer still stamps each of its presents. Only the identity leaves this function.
         */
        fun producer(bytes: ByteArray, nowNs: Long): Int = slot(bytes, nowNs)?.process ?: 0

        /** The shared ledger uses CLOCK_MONOTONIC. The records above use CLOCK_BOOTTIME. */
        fun layer(bytes: ByteArray, nowNs: Long, sinceNs: Long = 0L): Layer? {
            val slot = slot(bytes, nowNs) ?: return null
            val buf = slot.buf
            val at = slot.at
            val flags = buf.getInt(12)
            val w = buf.getInt(32)
            val h = buf.getInt(36)
            if (!dimensions(w, h) || slot.stamp < sinceNs) return null
            val active = flags and 1 != 0
            val pattern = buf.getInt(20)
            val draws = buf.getInt(at + 36)
            if (draws < 0 || pattern !in 0..5) return null
            if (active && (draws == 0 || pattern !in listOf(1, 5) ||
                    buf.getInt(at + 20) != 4 || buf.getInt(at + 16) !in 0..3)) return null
            return Layer(w, h, active, draws, pattern, slot.frame, slot.stamp, slot.process)
        }
    }
}
