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
        "any" -> "ZeroSR GPU"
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

    /** Reports ownership of the configured engine. The live counters report work and submissions. */
    fun sessionEngine(actual: ZeroSettings, paused: Boolean, available: Boolean): String? = when {
        actual.fg == "ui" -> null
        !available -> "Off · NPU unavailable"
        actual.fg == "off" -> "Off"
        paused -> "Paused"
        else -> "${fg(actual.fg)} ×${actual[ZeroKey.MULTIPLIER]}"
    }

    fun litePacing(value: String) = when (value) {
        "adaptive" -> "Adaptive"
        "1" -> "Fixed"
        else -> "Off"
    }

    fun selection(s: ZeroSettings): String {
        if (s.same(ZeroSettings.defaults)) return "DroidDeck settings"
        if (s.same(ZeroSettings.disabled)) return "Zero off · frame generation off"
        val mult = if (s.forcedGeneration) " ×${s[ZeroKey.MULTIPLIER]}" else ""
        val cap = if (s.wantsLayer && s[ZeroKey.CAP] != "0") " · ${s[ZeroKey.CAP]} fps cap" else ""
        val timing = if (!s.paired) "" else when (s[ZeroKey.SCHEDULE]) {
            "early" -> " · early start requested"
            "current" -> " · current frame requested"
            "parallel" -> " · parallel requested"
            else -> ""
        }
        val pacing = s[ZeroKey.LITE_PACING].takeUnless { it == "0" }?.let {
            val state = if (s.supportsLitePacing) "requested" else "paused"
            " · ${litePacing(it)} pacing $state"
        }.orEmpty()
        val fit = if (s.fg == "neuron" && s[ZeroKey.NEURON_FIT] == "auto") " · auto fit requested" else ""
        val jitter = when {
            s.sr == "off" -> ""
            s.effectivePattern == "rgss4" -> " · RGSS 4"
            s.effectivePattern == "grid2x2" -> " · Grid 2 × 2"
            s.requestsJitter -> " · jitter off (layer omitted)"
            else -> " · jitter off"
        }
        val wait = when (val us = s.queueWaitUs) {
            0 -> if (s.paired) " · queue wait off" else ""
            else -> " · queue wait ≤${us / 1000} ms"
        }
        val image = if (s.useNpuKnots) "ZeroSR NPU" else sr(s.sr)
        return "$image · ${fg(s.fg)}$mult$cap$jitter$wait$timing$pacing$fit"
    }

    fun timing(total: Int, split: Int, current: Int, timeline: Int): String? = when {
        current > 0 -> "Current source $current/$total · early start $split/$total" +
            if (timeline > 0) " · parallel $timeline/$total" else ""
        split > 0 -> "Early start $split/$total"
        else -> null
    }

    const val WAITING = "Waiting for layer activity. A game already running without the layer needs a restart."
    private const val SKIPPED = "The picture did not follow the jitter. Jitter paused. If the game has its own TAA, try turning it off."

    /** The layer's reason for not jittering, by its number (jitter_trial_layer.c, JT_WHY_*). */
    private fun layerReason(code: Int): String? = when (code) {
        2, 3, 4 -> "Jitter is off: this game's graphics setup does not allow it (reason $code)."
        1, 5, 6, 10 -> "Jitter is off: the graphics driver lacks a feature it needs (reason $code)."
        7 -> "Jitter is off: the graphics driver refused the layer's request (reason $code)."
        8, 9 -> "Jitter is off: the layer could not set itself up (reason $code)."
        11, 12 -> "Jitter is off: the game started without it. Restart the game (reason $code)."
        20 -> "Jitter is off: the layer's settings have it off (reason $code)."
        21 -> "Jitter is off: an upscaler is already on for this game (reason $code)."
        22 -> SKIPPED
        in 1 until ZeroLive.State.ACTIVE -> "Jitter is off (reason $code)."
        else -> null
    }

    /** The compositor's hold on frames the layer did jitter. The first bit that applies. */
    private fun holdReason(mask: Int): String? = when {
        mask == ZeroLive.Hold.UNMATCHED -> "Waiting for a matching game frame. If history stays at zero, try Fixed pacing."
        mask and ZeroLive.Hold.NOPROBE != 0 -> "The picture cannot be checked at this size or format. Jitter history is off."
        mask and ZeroLive.Hold.DEAD != 0 -> "The jitter does not show in the picture. Jitter history is off."
        mask and ZeroLive.Hold.SCREEN != 0 -> "The jitter does not show on this screen. Jitter history is off here."
        mask and ZeroLive.Hold.DRAWS != 0 -> "This screen draws too little for jitter history. It is paused here."
        mask and ZeroLive.Hold.UNVERIFIED != 0 -> "Checking that the picture follows the jitter."
        else -> null
    }

    /**
     * One line for a jitter history that is asked for and is not running, or null: when it
     * runs, when it is not asked for, and when nothing says why. The layer comes first, since
     * the compositor has nothing to check without jitter. Then the compositor's hold, which
     * names its game: a verdict left by another process says nothing about this one. A
     * compositor without that record has only one flag, and no game for it.
     * Every sentence is chosen by a number or a bit. No log text and no process id reaches it.
     */
    fun reason(live: ZeroLive): String? {
        val sr = live.sr
        if (sr != null && (!sr.temporal || sr.locked > 0)) return null
        live.state?.let { s -> layerReason(s.code)?.let { return it } }
        // Use the same four-pixel tolerance as jitter_sr_hook.h. Only an active
        // layer reports the render target that should match the compositor.
        val layer = live.layer
        if (sr != null && layer?.active == true &&
            (kotlin.math.abs(layer.w - sr.w) > 4 || kotlin.math.abs(layer.h - sr.h) > 4)) {
            return "Jitter target ${layer.w}×${layer.h} differs from the input. Set the game resolution to ${sr.w}×${sr.h}."
        }
        val hold = live.hold
        if (hold == null) {
            if (sr?.taaSkip == true) return SKIPPED
        } else if (hold.mine) {
            if (hold.skipped) return SKIPPED
            holdReason(hold.mask)?.let { return it }
        }
        if (live.state?.active == true && live.layer?.active == false)
            return "Jitter is ready, but nothing in this picture is being jittered."
        return null
    }

    /**
     * The note under the readings of a session that wants the layer. With a known [reason]
     * for a jitter the settings ask for ([jitter]): that reason, unless [lines] carries it
     * already, which needs the compositor's record. Without one: the wait, while the layer
     * shows no frames.
     */
    fun note(live: ZeroLive, jitter: Boolean): String? {
        val why = if (jitter) reason(live) else null
        return when {
            why == null -> WAITING.takeIf { live.layer == null }
            live.sr == null -> why
            else -> null
        }
    }

    fun fit(n: ZeroLive.Neuron): String? = n.fit?.let { f ->
        val how = if (f.scaled) "scaled to ${f.pw}×${f.ph}" else "padded"
        "Neuron+ input ${f.w}×${f.h} · $how on ${n.height * 16 / 9}×${n.height}"
    }

    /** A missing correction can be late, unsupported or skipped before dispatch.
     * Recommend a buffered comparison only for measured current-source windows. */
    fun correction(r: ZeroLive.Upscale, grid: Int = r.grid, total: Int = r.total, current: Int = r.current): String? =
        when {
            r.route == 0 -> null
            !r.supported && r.route in 4..5 && r.w == r.ow && r.h == r.oh ->
                "Already at output size. Lower the game resolution to upscale."
            !r.supported && r.route in 4..5 && (r.w > r.ow || r.h > r.oh) ->
                "Use a game resolution that fits within the output on both axes."
            !r.supported -> "Unsupported scale. Only the base image is available."
            !r.strength -> "Correction strength is zero."
            else -> "Correction applied on $grid/$total frames" +
                if (r.route == 3 && current == total && 2 * grid < total)
                    ". Compare with Normal under NPU frame timing." else ""
        }

    fun lines(live: ZeroLive): List<String> = buildList {
        live.output?.let { p ->
            val engine = when (p.engine) {
                ZeroLive.Engine.GPU -> "ZeroFG GPU"
                ZeroLive.Engine.READY -> "Neuron+"
                ZeroLive.Engine.OPENING -> "Neuron+ starting"
                ZeroLive.Engine.STOPPED -> "Neuron+ idle"
                ZeroLive.Engine.UNAVAILABLE -> "Neuron+ unavailable"
                ZeroLive.Engine.UNSUPPORTED -> "Neuron+ cannot use this size or format"
            }
            add("$engine · ${p.sourceRate} groups/s · ${p.outputRate} submitted fps")
            add("${p.sources} real + ${p.generated} extra frames in ${p.periodMs} ms")
        }
        live.sr?.let { r ->
            val model = listOf("Reconstruction", "Grid Lite", "Grid Full", "NPU SR", "ZeroSR GPU", "ZeroSR NPU")[r.route]
            val size = "${r.w}×${r.h} → ${r.ow}×${r.oh}"
            if (r.resizes == 0) add("$model · $size")
            else {
                add("$model · Last size $size")
                add(if (r.resizes == 1) "Game resolution changed once" else "Game resolution changed ${r.resizes} times")
            }
            timing(r.total, r.split, r.current, r.timeline)?.let { add(it) }
            correction(r)?.let { add(it) }
            if (r.resizes > 0 && r.route == 5 && r.strength && r.grid < r.total)
                add("Try ZeroSR GPU if the game keeps changing resolution.")
            if (r.temporal) {
                val extra = if (r.wantsDetail) " · Detail ${r.detail}/${r.total}" else ""
                add("Jitter history on ${r.locked}/${r.total} frames$extra")
                reason(live)?.let { add(it) }
            }
        }
        live.npu?.let { n ->
            fit(n)?.let { add(it) }
            val mean = if (n.completed == 0) "" else
                " · " + String.format(Locale.ROOT, "%.2f", n.meanUs / 1000.0) + " ms per pair"
            add("Neuron+ · ${n.height}p · mode ${n.mode} · ${n.completed}/${n.attempts} pairs$mean")
        }
        live.layer?.let { l ->
            val jitter = if (!l.active) "jitter idle" else if (l.draws == 1) "jitter on 1 draw" else "jitter on ${l.draws} draws"
            add("Vulkan layer · ${l.w}×${l.h} · $jitter")
        }
    }

    fun verdict(result: ZeroResult): String {
        val status = if (result.passed) "Passed" else "Failed"
        val elapsed = result.elapsedMs?.takeIf { it >= 0 }?.let {
            if (it < 100) " · <0.1 s" else String.format(Locale.ROOT, " · ~%.1f s", it / 1000.0)
        }.orEmpty()
        return "$status$elapsed · ${result.message}"
    }

    /** Rebuild a report from typed results. No logs, application IDs, paths, serials or screenshots. */
    fun report(
        build: String, api: Int, soc: String, target: String?, ready: Boolean,
        settings: ZeroSettings, live: ZeroLive, checks: Map<ZeroProbe, ZeroResult>,
        paused: Boolean = false, samples: List<ZeroSample> = emptyList(),
        running: Boolean = false, status: ZeroNotice = ZeroNotice.READY,
    ) = buildString {
        appendLine("$build · Android API $api")
        if (!ZeroProbe.gpuSupported(api)) appendLine(ZeroProbe.GPU_REQUIREMENT)
        appendLine("SoC $soc · package ${target ?: "GPU"} · compatible FastRPC detected $ready")
        if (status == ZeroNotice.PROFILE_ERROR) appendLine("Saved profile unreadable")
        else {
            appendLine("Saved · ${selection(settings)}")
            appendLine(settings.listed().map { (k, v) -> "$k=$v" }.joinToString(" "))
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
            appendLine((label ?: key.title) + " · " + (result?.let(::verdict) ?: "Not checked"))
        }
        for ((index, sample) in samples.take(2).withIndex()) {
            val label = if (index == 0) "Latest" else "Previous"
            appendLine("$label 15 s · ${selection(sample.settings)}")
            appendLine(sample.settings.listed().map { (k, v) -> "$k=$v" }.joinToString(" "))
            sample.lines.forEach { appendLine(it) }
        }
        appendLine("Recent compositor activity")
        val apart = if (settings.wantsLayer && settings.requestsJitter && live.sr == null) reason(live) else null
        val recent = if (running && !paused && status == ZeroNotice.READY) lines(live) + listOfNotNull(apart) else emptyList()
        if (recent.isEmpty()) append("No recent samples")
        else append(recent.joinToString("\n"))
    }
}
