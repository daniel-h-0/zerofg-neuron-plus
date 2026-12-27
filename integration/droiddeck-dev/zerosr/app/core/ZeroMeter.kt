package com.droiddeck.launcher.session.zero

import java.util.Locale

/** Bounded, in-memory measurements. Only typed profile fields and aggregate text survive a run. */
internal data class ZeroSample(val settings: ZeroSettings, val lines: List<String>)
internal data class ZeroSamples(
    val progress: String? = null,
    val note: String? = null,
    val recent: List<ZeroSample> = emptyList(),
)

/**
 * Each native writer publishes independently. Never average per-window rates,
 * count the same file twice or reuse the first SR/worker batch, whose start
 * can precede the sample. P2 supplies its own elapsed time. A gap in polling
 * leaves a visible coverage gap. The layer's monotonic clock is separate.
 */
internal class ZeroMeter(private val startMs: Long, private val startNs: Long) {
    companion object {
        const val LEAD_MS = 5_000L
        const val DURATION_MS = 15_000L
        private fun decimal(value: Double) = String.format(Locale.ROOT, "%.2f", value)
    }

    private var first: ZeroLive.Layer? = null
    private var last: ZeroLive.Layer? = null
    private var upscale: ZeroLive.Upscale? = null
    private var neuron: ZeroLive.Neuron? = null
    private var output: ZeroLive.Output? = null
    private var incompatible = false
    var resized = false
        private set
    private var total = 0
    private var corrected = 0
    private var fullWindows = 0
    private var partialWindows = 0
    private var emptyWindows = 0
    private var orderedWindows = 0
    private var switches = 0
    private var longestGap = 0
    private var locked = 0
    private var detail = 0
    private var split = 0
    private var current = 0
    private var timeline = 0
    private var pairs = 0
    private var completed = 0
    private var requested = 0
    private var made = 0
    private var micros = 0L
    private var sources = 0
    private var generated = 0
    private var coveredMs = 0
    private var inactiveMs = 0

    fun add(live: ZeroLive) {
        live.layer?.let { cursor ->
            if (cursor.atNs < startNs || cursor.atNs - startNs > DURATION_MS * 1_000_000) return@let
            val prev = last
            if (prev == null) first = cursor
            else if (!cursor.sameSource(prev) || cursor.frame < prev.frame || cursor.atNs < prev.atNs ||
                (cursor.frame == prev.frame) != (cursor.atNs == prev.atNs)) incompatible = true
            last = cursor
        }
        live.output?.let { p ->
            if (p.endMs - p.periodMs < startMs || p.endMs - startMs > DURATION_MS) return@let
            val prev = output
            if (prev != null) {
                if (p == prev) return@let
                if (prev.endMs > p.endMs - p.periodMs || p.neuron != prev.neuron) incompatible = true
            }
            output = p
            sources += p.sources
            generated += p.generated
            coveredMs += p.periodMs
            if (p.neuron && p.engine != ZeroLive.Engine.READY) inactiveMs += p.periodMs
        }
        live.sr?.let { r ->
            if (r.endMs !in startMs..(startMs + DURATION_MS)) return@let
            val prev = upscale
            if (prev == r) return@let
            upscale = r
            if (prev == null) return@let
            if (r.resizes > 0 || r.w != prev.w || r.h != prev.h) resized = true
            if (r.endMs - prev.endMs < 500 ||
                r.ow != prev.ow || r.oh != prev.oh || r.route != prev.route ||
                r.supported != prev.supported || r.strength != prev.strength ||
                r.temporal != prev.temporal || r.wantsDetail != prev.wantsDetail) incompatible = true
            total += r.total
            corrected += r.grid
            when (r.grid) {
                r.total -> fullWindows++
                0 -> emptyWindows++
                else -> partialWindows++
            }
            r.order?.let {
                orderedWindows++
                switches += it.switches
                longestGap = maxOf(longestGap, it.longestGap)
            }
            if (orderedWindows != 0 && orderedWindows != fullWindows + partialWindows + emptyWindows)
                incompatible = true
            locked += r.locked
            detail += r.detail
            split += r.split
            current += r.current
            timeline += r.timeline
        }
        live.npu?.let { n ->
            if (n.endMs !in startMs..(startMs + DURATION_MS)) return@let
            val prev = neuron
            if (prev == n) return@let
            neuron = n
            if (prev == null) return@let
            if (n.endMs - prev.endMs < 500 || n.height != prev.height || n.mode != prev.mode || n.fit != prev.fit)
                incompatible = true
            pairs += n.attempts
            completed += n.completed
            requested += n.requested
            made += n.generated
            micros += n.meanUs.toLong() * n.completed
        }
    }

    /** Null means the measured sources changed and cannot form one comparison. */
    fun finish(settings: ZeroSettings): ZeroSample? {
        if (incompatible || resized) return null
        val lines = buildList {
            val a = first
            val b = last
            if (a != null && b != null && b.atNs - a.atNs >= 1_000_000_000 && b.frame > a.frame) {
                val seconds = (b.atNs - a.atNs) / 1e9
                add("Game · ${decimal((b.frame - a.frame) / seconds)} Vulkan presents/s over ${decimal(seconds)} s")
            }
            if (coveredMs > 0) {
                val seconds = coveredMs / 1000.0
                val partial = if (coveredMs < DURATION_MS - 2_000) "Partial " else ""
                add("${partial}DroidDeck · ${decimal(sources / seconds)} groups/s · " +
                    "${decimal((sources + generated) / seconds)} submitted fps over ${decimal(seconds)} s")
                add("$sources real + $generated extra frames")
                if (inactiveMs > 0) add("Neuron+ was unavailable or starting for ${decimal(inactiveMs / 1000.0)} s")
            }
            upscale?.takeIf { total > 0 }?.let { r ->
                add("${r.w}×${r.h} → ${r.ow}×${r.oh} · $total SR frames")
                ZeroSummary.correction(r, corrected, total, current)?.let { add(it) }
                if (r.route == 5 && r.supported && r.strength && corrected < total) {
                    add("NPU correction intervals · $fullWindows full · $partialWindows partial · $emptyWindows without correction")
                    if (orderedWindows > 0) {
                        val unit = if (longestGap == 1) "frame" else "frames"
                        val changes = if (total > orderedWindows)
                            "correction changed on $switches/${total - orderedWindows} adjacent pairs · " else ""
                        add("Within intervals · ${changes}longest gap $longestGap $unit")
                    }
                    if (partialWindows + emptyWindows >= 2) {
                        val gpu = if (r.temporal) "GPU + jitter" else "ZeroSR GPU"
                        add(if (corrected == 0) "If this continues, compare $gpu."
                            else "If fine detail flickers, compare $gpu.")
                    }
                }
                ZeroSummary.timing(total, split, current, timeline)?.let { add(it) }
                if (r.temporal) add("Jitter history $locked/$total" +
                    if (r.wantsDetail) " · Detail $detail/$total" else "")
            }
            if (pairs > 0) {
                neuron?.let { ZeroSummary.fit(it) }?.let { add(it) }
                val duration = if (completed == 0) "" else " · ${decimal(micros / 1000.0 / completed)} ms per completed pair"
                add("Neuron+ $completed/$pairs pairs · $made/$requested frames$duration")
            }
        }
        return ZeroSample(settings, lines)
    }
}
