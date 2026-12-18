package com.droiddeck.launcher.session.zero

import java.util.Locale

/** A usable GPU alone is insufficient when the host cannot reach its runtime. */
internal enum class ZeroInstallIssue(val message: String) {
    PROFILE("Zero requires Android's primary user. Open it there to run checks or change rendering settings."),
    LAB("DroidDeck controls rendering. Install the matching Zero Lab companion and restart DroidDeck, or disable Zero Lab under Updates → Lab builds."),
    APP("Zero's native runtime is unavailable. Reinstall the matching DroidDeck Zero APK.");

    companion object {
        fun detect(primary: Boolean, lab: Boolean, load: () -> Unit): ZeroInstallIssue? = when {
            !primary -> PROFILE
            runCatching(load).isSuccess -> null
            lab -> LAB
            else -> APP
        }
    }
}

internal enum class ZeroNotice { READY, UNAVAILABLE, PROFILE_ERROR, ASSET_ERROR, REFRESH_ERROR }

internal object ZeroSummary {
    fun sr(name: String) = when (name) {
        "off" -> "SR off"
        "hybrid" -> "Reconstruct"
        "lite" -> "Grid Lite"
        "full" -> "Grid Full"
        "npu" -> "NPU SR"
        else -> error("Invalid SR choice")
    }

    fun fg(name: String) = when (name) {
        "ui" -> "DroidDeck"
        "off" -> "FG off"
        "gpu" -> "ZeroFG GPU"
        "neuron" -> "Neuron+"
        else -> error("Invalid FG choice")
    }

    /** Reports ownership of the configured engine. Only the live counters prove delivery. */
    fun sessionEngine(actual: ZeroSettings, paused: Boolean, available: Boolean): String? = when {
        actual.fg == "ui" -> null
        !available -> "Off · NPU unavailable"
        actual.fg == "off" -> "Off"
        paused -> "Paused"
        else -> "${fg(actual.fg)} ×${actual[ZeroKey.MULTIPLIER]}"
    }

    fun selection(s: ZeroSettings): String {
        if (s == ZeroSettings.defaults) return "DroidDeck settings"
        if (s == ZeroSettings.disabled) return "Zero off · frame generation off"
        val mult = if (s.forcedGeneration) " ×${s[ZeroKey.MULTIPLIER]}" else ""
        val cap = if (s.wantsLayer && s[ZeroKey.CAP] != "0") " · ${s[ZeroKey.CAP]} fps cap" else ""
        val timing = if (!s.paired) "" else when (s[ZeroKey.SCHEDULE]) {
            "early" -> " · early start"
            "current" -> " · current frame"
            "parallel" -> " · parallel requested"
            else -> ""
        }
        return "${sr(s.sr)} · ${fg(s.fg)}$mult$cap$timing"
    }

    fun timing(total: Int, split: Int, current: Int, timeline: Int): String? = when {
        current > 0 -> "Current source $current/$total · early start $split/$total" +
            if (timeline > 0) " · parallel $timeline/$total" else ""
        split > 0 -> "Early start $split/$total"
        else -> null
    }

    fun lines(live: ZeroLive): List<String> = buildList {
        live.output?.let { p ->
            val engine = when (p.engine) {
                ZeroLive.Engine.GPU -> "ZeroFG GPU"
                ZeroLive.Engine.READY -> "Neuron+"
                ZeroLive.Engine.OPENING -> "Neuron+ starting"
                ZeroLive.Engine.STOPPED -> "Neuron+ idle"
                ZeroLive.Engine.UNAVAILABLE -> "Neuron+ unavailable"
                ZeroLive.Engine.UNSUPPORTED -> "Neuron+ needs 720p or 1080p RGBA8"
            }
            add("$engine · ${p.sourceRate} source → ${p.outputRate} output fps")
            add("${p.generated} generated for ${p.sources} sources in ${p.periodMs} ms")
        }
        live.sr?.let { r ->
            val model = listOf("Reconstruction", "Grid Lite", "Grid Full", "NPU SR")[r.route]
            add("$model · ${r.w}×${r.h} → ${r.ow}×${r.oh}")
            timing(r.total, r.split, r.current, r.timeline)?.let { add(it) }
            when {
                r.route == 0 -> Unit
                !r.supported -> add("Unsupported scale. Only the base image is available.")
                !r.strength -> add("Correction strength is zero.")
                r.grid == 0 -> add("No corrections arrived for these ${r.total} frames.")
                else -> add("Correction applied on ${r.grid}/${r.total} frames")
            }
            if (r.temporal) {
                val extra = if (r.wantsDetail) " · Detail ${r.detail}/${r.total}" else ""
                add("Four-step jitter history on ${r.locked}/${r.total} frames$extra")
                if (r.taaSkip) add("The game appears to use temporal anti-aliasing. Jitter paused.")
            }
        }
        live.npu?.let { n ->
            val mean = if (n.completed == 0) "" else
                " · " + String.format(Locale.ROOT, "%.2f", n.meanUs / 1000.0) + " ms per pair"
            add("Neuron+ · ${n.height}p · mode ${n.mode} · ${n.completed}/${n.attempts} pairs$mean")
        }
        live.layer?.let { l ->
            val jitter = if (!l.active) "jitter idle" else if (l.draws == 1) "jitter on 1 draw" else "jitter on ${l.draws} draws"
            add("Vulkan layer · ${l.w}×${l.h} · $jitter")
        }
    }

    /** Rebuild a report from typed results. No logs, application IDs, paths, serials or screenshots. */
    fun report(
        build: String, api: Int, soc: String, target: String?, ready: Boolean,
        settings: ZeroSettings, live: ZeroLive, checks: Map<ZeroProbe, ZeroResult>,
        paused: Boolean = false, samples: List<ZeroSample> = emptyList(),
        running: Boolean = false, status: ZeroNotice = ZeroNotice.READY,
    ) = buildString {
        appendLine("$build · Android API $api")
        appendLine("SoC $soc · package ${target ?: "GPU"} · compatible FastRPC detected $ready")
        if (status == ZeroNotice.PROFILE_ERROR) appendLine("Saved profile unreadable")
        else {
            appendLine("Saved · ${selection(settings)}")
            appendLine(settings.entries().map { (k, v) -> "$k=$v" }.joinToString(" "))
        }
        val state = when {
            status == ZeroNotice.ASSET_ERROR -> "Setup failed"
            status == ZeroNotice.REFRESH_ERROR -> "Game environment unconfirmed"
            status == ZeroNotice.PROFILE_ERROR -> "Profile unavailable"
            status == ZeroNotice.UNAVAILABLE || settings.usesNpu && !ready -> "NPU unavailable"
            paused -> "Paused outside gameplay"
            !running -> "No game session"
            !live.hasFrames -> "No recent samples"
            else -> "Session running"
        }
        appendLine("Status · $state")
        for (key in ZeroProbe.entries) {
            val result = checks[key]
            val tested = if (key == ZeroProbe.TURNIP) result?.driver else null
            val label = tested?.let { (if (it.bundled) "Bundled " else "") + it.label }
            appendLine((label ?: key.title) + " · " + (result?.message ?: "Not checked"))
        }
        for ((index, sample) in samples.take(2).withIndex()) {
            val label = if (index == 0) "Latest" else "Previous"
            appendLine("$label 15 s · ${selection(sample.settings)}")
            appendLine(sample.settings.entries().map { (k, v) -> "$k=$v" }.joinToString(" "))
            sample.lines.forEach { appendLine(it) }
        }
        appendLine("Recent compositor activity")
        val recent = if (running && !paused && status == ZeroNotice.READY) lines(live) else emptyList()
        if (recent.isEmpty()) append("No recent samples")
        else append(recent.joinToString("\n"))
    }
}
