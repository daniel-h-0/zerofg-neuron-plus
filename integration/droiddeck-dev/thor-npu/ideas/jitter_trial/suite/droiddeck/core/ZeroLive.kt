package com.droiddeck.launcher.session.zero

import java.nio.ByteBuffer
import java.nio.ByteOrder

/** Native receipts are optional. A missing or old receipt is never evidence of success. */
internal data class ZeroLive(
    val layer: Layer? = null,
    val sr: Upscale? = null,
    val npu: Neuron? = null,
    val output: Output? = null,
) {
    data class Layer(
        val w: Int, val h: Int, val active: Boolean, val draws: Int, val pattern: Int,
        val frame: Long, val atNs: Long, private val producer: Int,
    ) {
        fun sameSource(other: Layer) = producer == other.producer && w == other.w && h == other.h
        override fun toString() = "Layer(${w}x$h)"
    }
    data class Upscale(
        val w: Int, val h: Int, val ow: Int, val oh: Int, val route: Int, val flags: Int,
        val total: Int, val grid: Int, val locked: Int, val detail: Int, val endMs: Long,
        val split: Int = 0, val current: Int = 0, val timeline: Int = 0,
    ) {
        val supported get() = flags and 1 != 0
        val temporal get() = flags and 2 != 0
        val strength get() = flags and 4 != 0
        val taaSkip get() = flags and 8 != 0
        val wantsDetail get() = flags and 16 != 0
    }
    data class Neuron(
        val height: Int, val mode: Int, val attempts: Int, val completed: Int,
        val requested: Int, val generated: Int, val meanUs: Int, val endMs: Long,
    )
    enum class Engine { GPU, STOPPED, READY, OPENING, UNAVAILABLE, UNSUPPORTED }
    data class Output(val engine: Engine, val periodMs: Int, val sources: Int, val generated: Int, val endMs: Long) {
        val neuron get() = engine != Engine.GPU
        val sourceRate get() = (sources * 1000 + periodMs / 2) / periodMs
        val outputRate get() = ((sources + generated) * 1000 + periodMs / 2) / periodMs
    }
    val hasFrames get() = layer != null || sr != null || npu != null || output != null

    companion object {
        const val MAX_MS = 2200L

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
            val recent = raw?.startsWith("S3 ") == true
            val f = (if (recent) fields(raw, "S3", 13, now, since) else fields(raw, "S2", 10, now, since))
                ?: return null
            val sr = Upscale(f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[8], f[9], f.at,
                if (recent) f[10] else 0, if (recent) f[11] else 0, if (recent) f[12] else 0)
            return sr.takeIf {
                dimensions(it.w, it.h, it.ow, it.oh) && it.route in 0..3 && it.flags in 0..31 &&
                    it.total in 1..4096 && it.grid <= it.total && it.locked <= it.total && it.detail <= it.locked &&
                    (it.grid == 0 || it.route != 0 && it.supported) && (it.locked == 0 || it.temporal) &&
                    (it.detail == 0 || it.wantsDetail) &&
                    it.current <= it.total && it.split <= it.total &&
                    it.timeline <= minOf(it.current, it.split) &&
                    (it.current + it.split == 0 || it.route == 3 && it.supported)
            }
        }

        fun neuron(raw: String?, now: Long, since: Long = 0L): Neuron? {
            val f = fields(raw, "N2", 7, now, since) ?: return null
            val n = Neuron(f[0], f[1], f[2], f[3], f[4], f[5], f[6], f.at)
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

        /** The shared ledger uses CLOCK_MONOTONIC. The records above use CLOCK_BOOTTIME. */
        fun layer(bytes: ByteArray, nowNs: Long, sinceNs: Long = 0L): Layer? {
            if (bytes.size < 384) return null
            val buf = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
            val seq = buf.getInt(0)
            val frame = buf.getLong(48)
            val flags = buf.getInt(12)
            val w = buf.getInt(32)
            val h = buf.getInt(36)
            if (seq == 0 || seq and 1 != 0 || seq != buf.getInt(376) ||
                buf.getInt(4) != 0x544a4954 || buf.getInt(8) != 1 ||
                !dimensions(w, h) || frame < 0 || buf.getInt(40) <= 0) return null
            val at = 56 + (frame and 7L).toInt() * 40
            val stamp = buf.getLong(at + 8)
            if (buf.getLong(at) != frame || stamp <= 0 || stamp < sinceNs || stamp > nowNs ||
                nowNs - stamp > MAX_MS * 1_000_000) return null
            val active = flags and 1 != 0
            val pattern = buf.getInt(20)
            val draws = buf.getInt(at + 36)
            if (draws < 0 || pattern !in 0..5) return null
            if (active && (draws == 0 || pattern !in listOf(1, 5) ||
                    buf.getInt(at + 20) != 4 || buf.getInt(at + 16) !in 0..3)) return null
            return Layer(w, h, active, draws, pattern, frame, stamp, buf.getInt(40))
        }
    }
}
