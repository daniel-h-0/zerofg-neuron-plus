package com.droiddeck.launcher.session.zero

/** Plain JVM entrypoint. Neither Android nor an active NPU is required. */
private fun String.fields(): Map<String, String> {
    val lines = trimEnd().lines()
    return lines.associate {
        check(it.count { c -> c == '=' } == 1)
        it.substringBefore('=') to it.substringAfter('=')
    }.also { check(it.size == lines.size) }
}

// Digest fixtures cover exactly the historical profiles. The additions below
// have explicit route and on-device configuration checks.
private val spatialPresets = setOf(ZeroPreset.SPATIAL_GPU, ZeroPreset.SPATIAL_NPU)
private val temporalPresets = setOf(ZeroPreset.TEMPORAL_GPU, ZeroPreset.TEMPORAL_NPU)
private val originalPresets = ZeroPreset.entries - spatialPresets - temporalPresets -
    setOf(ZeroPreset.GPU_ONLY, ZeroPreset.LITE_120, ZeroPreset.PAIRED_120)

private fun settingsTest() {
    val base = ZeroSettings.defaults
    check(base.encode().compositor.fields()["enable"] == "0")
    check(base.encode().compositor.fields()["fg"] == "ui")
    check(!base.wantsLayer && !base.usesNpu)
    check(ZeroSettings.disabled.encode().compositor.fields()["fg"] == "off")
    check(base.entries().size == ZeroKey.entries.size)
    val gpu = ZeroPreset.SPATIAL_GPU.settings()
    val npu = ZeroPreset.SPATIAL_NPU.settings()
    for (s in listOf(gpu, npu)) {
        check(!s.requestsJitter && !s.wantsLayer && s.fg == "off" && s.queueWaitUs == 0)
        check(s[ZeroKey.STRENGTH] == "1.0" && s[ZeroKey.DIRECT_WAIT] == "0")
        check(s.encode().compositor.fields()["temporal"] == "0")
        check("center_on_resize" !in s.encode().layer.fields())
        check(s.encode().compositor.fields()["sharp"] == "0")
    }
    check(gpu.sr == "any" && !gpu.usesNpu && gpu[ZeroKey.SHARP] == "0")
    val previousGpu = gpu.with(ZeroKey.SHARP, "0.10")
    check(!previousGpu.same(gpu) && previousGpu.encode().compositor.fields()["sharp"] == "0.10")
    check(npu.useNpuKnots && npu.usesNpu && npu[ZeroKey.SHARP] == "0")
    check(ZeroSummary.selection(npu).startsWith("ZeroSR NPU"))
    check(ZeroSummary.selection(gpu).startsWith("ZeroSR GPU"))
    check(!npu.same(npu.with(ZeroKey.NPU_KNOTS, "0")))
    check(npu.with(ZeroKey.FG, "neuron").let { !it.useNpuKnots && it.paired && it.same(it.with(ZeroKey.NPU_KNOTS, "0")) })
    for (timing in ZeroKey.SCHEDULE.values) for (fg in ZeroKey.FG.values) {
        val old = ZeroPreset.TEMPORAL_NPU.settings().with(ZeroKey.FG, fg).with(ZeroKey.SCHEDULE, timing)
        val next = old.with(ZeroKey.PAIRED_KNOTS, "1")
        val pairedModel = fg == "neuron" && timing in setOf("normal", "early")
        check(next.canPairKnots == pairedModel)
        check(next.useNpuKnots == (fg == "off" || pairedModel))
        check(next.same(old) == !pairedModel)
        check(ZeroSettings.decode(next.profile()) == next)
        check(ZeroSettings.decode(next.profile() - "paired_knots") == old)
        check(ZeroPreset.PAIRED_120.settings(next)[ZeroKey.PAIRED_KNOTS] == "0")
        val (comp, layer) = next.encode()
        check(comp.fields() == if (pairedModel) old.encode().compositor.fields() + ("npu_knots" to "1")
            else old.encode().compositor.fields())
        check(layer == old.encode().layer)
        check(next.resolve(false) == ZeroSettings.disabled)
    }
    check(ZeroPreset.AUTO.settings(npu) == ZeroPreset.AUTO.settings())
    for (preset in temporalPresets) {
        val onNpu = preset == ZeroPreset.TEMPORAL_NPU
        val s = preset.settings(npu)
        check(s.fg == "off" && !s.paired && !s.forcedGeneration)
        check(s.usesNpu == onNpu && s.useNpuKnots == onNpu)
        check(s.wantsLayer && s.detectTaa && s.effectivePattern == "rgss4")
        val c = s.encode().compositor.fields()
        check(c["grid"] == (if (onNpu) "npu" else "any"))
        check(c["npu_knots"] == (if (onNpu) "1" else null))
        check(c["temporal"] == "1" && c["sharp"] == "0.20" && c["grid_strength"] == "1.0")
        check(c["auto_skip_taa"] == "1" && c["npu_sync"] == "0")
        check(s.encode().layer.fields()["pattern"] == "rgss4")
        check(s.encode().layer.fields()["center_on_resize"] == "1")
        val omitted = preset.settings(npu.with(ZeroKey.LAYER, "never"))
        check(!omitted.wantsLayer && omitted.encode().compositor.fields()["temporal"] == "0")
        check(!s.same(if (onNpu) npu else gpu))
        check(!s.same(ZeroPreset.NPU_UPSCALE.settings()))
        check(ZeroPreset.NPU_UPSCALE.settings(s)[ZeroKey.NPU_KNOTS] == "0")
    }
    check(ZeroSettings.decode(npu.profile() - "npu_knots") == npu.with(ZeroKey.NPU_KNOTS, "0"))
    for (preset in temporalPresets) {
        val baseMotion = preset.settings()
        val motion = baseMotion.with(ZeroKey.POST_MOTION, "1")
        check(motion.usePostMotion && !baseMotion.usePostMotion && !motion.same(baseMotion))
        check(motion.encode().compositor.fields() == baseMotion.encode().compositor.fields() + ("post_motion" to "1"))
        check(motion.encode().layer == baseMotion.encode().layer)
        check(ZeroSettings.decode(motion.profile() - "post_motion") == baseMotion)
        val overrides = listOf(ZeroKey.PATTERN to "off", ZeroKey.PATTERN to "grid2x2", ZeroKey.SR to "lite",
            ZeroKey.LAG to "1", ZeroKey.SIGN to "-1", ZeroKey.FLIP to "0", ZeroKey.LAYER to "never",
            ZeroKey.VIEW to "2", ZeroKey.VIEW to "3")
        for ((key, value) in overrides) {
            val paused = motion.with(key, value)
            val other = baseMotion.with(key, value)
            check(!paused.usePostMotion && paused.same(other) && paused.encode() == other.encode())
            check(ZeroSettings.decode(paused.profile()).with(key, motion[key]) == motion)
        }
        val both = motion.with(ZeroKey.PIPELINE_CACHE, "1")
        check(both.usePipelineCache && !motion.same(both) && preset.settings(both) == baseMotion)
        check(both.encode().compositor.fields() == motion.encode().compositor.fields() + ("pipeline_cache" to "1"))
        check(ZeroSettings.decode(both.profile()) == both)
    }
    for (schedule in ZeroKey.SCHEDULE.values) {
        val trial = ZeroPreset.TEMPORAL_NPU.settings().with(ZeroKey.FG, "neuron")
            .with(ZeroKey.SCHEDULE, schedule).with(ZeroKey.PAIRED_KNOTS, "1").with(ZeroKey.POST_MOTION, "1")
        check(trial.usePostMotion == (schedule in listOf("normal", "early")))
        check(trial.usePostMotion == ("post_motion" in trial.encode().compositor.fields()))
    }
    val idle = ZeroSettings.disabled.with(ZeroKey.PIPELINE_CACHE, "1")
    check(idle.same(ZeroSettings.disabled) && !idle.usePipelineCache)
    check(idle.with(ZeroKey.FG, "gpu").usePipelineCache)
    for (engine in ZeroKey.FG.values) for (grid in ZeroKey.SR.values) {
        val off = ZeroSettings.disabled.with(ZeroKey.FG, engine).with(ZeroKey.SR, grid)
        val full = off.with(ZeroKey.PIPELINE_CACHE, "1")
        val limited = off.with(ZeroKey.PIPELINE_CACHE, "fg")
        val oldTrial = limited.profile() + (ZeroKey.PIPELINE_CACHE.id to "system")
        check(ZeroSettings.decode(oldTrial) == off)
        check(ZeroSettings.decode(oldTrial).profile() == off.profile())
        check(ZeroSettings.decode(limited.profile()) == limited)
        check(limited.usePipelineCache == (engine == "gpu"))
        check(limited.same(off) == (engine != "gpu"))
        check(limited.encode().compositor.fields()["pipeline_cache"] == if (engine == "gpu") "fg" else null)
        check(full.pipelinePolicy == if (off.canCache) "1" else "0")
        check(limited.same(full) == !off.canCache)
        check(limited.with(ZeroKey.FG, "gpu").pipelinePolicy == "fg")
    }
    var cases = 0
    val deferred = mutableSetOf<String>()
    for (profile in ZeroPreset.entries) {
        val cfg = profile.settings()
        check(cfg.usesNpu == profile.usesNpu)
        check(cfg.resolve(true) == cfg)
        check(cfg.resolve(false) == if (profile.usesNpu) ZeroSettings.disabled else cfg)
        for (key in ZeroKey.entries) {
            check(key.initial in key.values)
            check(key.values.toSet().size == key.values.size)
            check(runCatching { cfg.with(key, "1\nfg=gpu") }.isFailure)
            for (value in key.values) {
                val s = cfg.with(key, value)
                val restored = ZeroSettings.decode(s.entries())
                check(s == restored && s.hashCode() == restored.hashCode())
                check(s == ZeroSettings.decode(s.profile()))
                val (c, l) = s.encode()
                val comp = c.fields()
                val layer = l.fields()
                val continuous = s.sr == "any" || s.useNpuKnots
                check(comp["post_motion"] == if (s.usePostMotion) "1" else null)
                check(comp["pipeline_cache"] == if (s.usePipelineCache) s.pipelinePolicy else null)
                val center = s.fg == "off" && continuous && layer["pattern"] == "rgss4"
                check(layer["center_on_resize"] == if (center) "1" else null)
                check(comp["fg"] == s.fg)
                check(comp["npu_knots"] == if (s.useNpuKnots) "1" else null)
                check(comp["grid"] == if (s.sr == "hybrid") "off" else s.sr)
                check(comp["fg_force_mult"] == if (s.forcedGeneration) s[ZeroKey.MULTIPLIER] else "0")
                if (s.paired) check(comp["npu_sync"] == "0")
                val timing = s[ZeroKey.SCHEDULE]
                check(comp["early_fold"] == when {
                    !s.paired -> null
                    timing == "normal" -> "0"
                    else -> "1"
                })
                check(comp["same_source"] == if (s.paired && timing in listOf("current", "parallel")) "1" else null)
                check(comp["async_source"] == if (s.paired && timing == "parallel") "1" else null)
                check((comp["temporal"] == "1") == (layer["mode"] == "spirv"))
                check((layer["arm"] == "1") == s.wantsLayer)
                check(layer["pattern"] in listOf("off", "rgss4", "grid2x2"))
                if (!s.wantsLayer || !s.requestsJitter) {
                    check(layer["pattern"] == "off" && comp["temporal_detail"] == "0")
                    check(layer["queue_us"] == "0" && "queue_next" !in layer)
                }
                // The layer cannot identify a paired route. It must never be told to defer there.
                if (s.sr == "npu" && s.fg == "neuron") check("queue_next" !in l)
                if ("queue_next" in layer) {
                    deferred += "${profile.name} ${key.id}=$value"
                    check(layer["queue_next"] == "2" && layer["queue_us"] == "25000")
                    check(layer["pace_fps"] == "60" && layer["mode"] == "spirv")
                    check(comp["grid"] == "lite" && comp["fg"] in listOf("neuron", "gpu"))
                } else if (!s.paired) check(layer["queue_us"] == "0")
                if (!s.wantsLayer) check(layer["pace_fps"] == "0")
                if (layer["pattern"] != "rgss4") check(comp["auto_skip_taa"] == "0")
                if (s.usesNpu) {
                    val blocked = s.resolve(false).encode().compositor.fields()
                    check(blocked["fg"] == "off" && blocked["enable"] == "0" && blocked["grid"] == "off")
                }
                cases++
            }
        }
    }
    // One change away from a preset, only these reach a measured route at an explicit 60.
    check(deferred == setOf("LITE_NEURON pace_fps=60", "GPU pace_fps=60", "PAIRED_60 sr=lite", "LITE_120 pace_fps=60"))
    for (bad in listOf("1\nfg=gpu", "nan", "0.401", "1e3", "")) {
        check(runCatching { ZeroSettings.decode(base.entries() + ("sharp" to bad)) }.isFailure)
    }
    check(runCatching { ZeroSettings.decode(base.entries() - "mult") }.isFailure)
    val pair = ZeroPreset.PAIRED_60.settings()
    val prior = pair.profile() - "early_fold"
    check(ZeroSettings.decode(prior) == pair)
    check(ZeroSettings.decode(prior + ("early_fold" to "1"))[ZeroKey.SCHEDULE] == "early")
    check(runCatching { ZeroSettings.decode(pair.entries() + ("early_fold" to "1")) }.isFailure)
    check(runCatching { ZeroSettings.decode(prior + ("npu_schedule" to "1")) }.isFailure)
    check(runCatching { ZeroSettings.decode(prior - "queue_us") }.isFailure)
    check(runCatching { ZeroSettings.decode(prior + ("early_fold" to "2")) }.isFailure)
    check(ZeroSettings.decode(prior + ("early_fold" to "1"), legacy = true)[ZeroKey.SCHEDULE] == "normal")
    check(runCatching { ZeroSettings.decode(base.entries() + ("bogus" to "1")) }.isFailure)
    for (old in listOf("halton8", "diag2")) {
        val recovered = ZeroSettings.decode(mapOf("sr" to "npu", "pattern" to old), true, false)
        check(recovered.usesNpu && !recovered.wantsLayer && recovered[ZeroKey.PATTERN] == "off")
        check(recovered[ZeroKey.LAYER] == "never")
    }
    val capped = base.with(ZeroKey.CAP, "45")
    check(capped.wantsLayer && capped.encode().layer.fields()["pace_fps"] == "45")
    check(capped.encode().layer.fields()["mode"] == "off")
    val omitted = base.with(ZeroKey.LAYER, "never")
    check(!ZeroPreset.AUTO.settings(omitted).wantsLayer)
    val adaptive = ZeroPreset.AUTO.settings().encode().layer.fields()
    check(adaptive["queue_us"] == "25000" && "queue_next" !in adaptive)
    check(ZeroPreset.STOCK.settings(ZeroPreset.AUTO.settings()) == base)
    println("PASS settings cases=$cases")
}

/**
 * Sharpening went from 0.40 to 0.20 and the filter from Standard to Detail on 2026-12-22. Digests in
 * these tests are of files with the earlier two values: with those put back, nothing else may differ.
 */
private fun ZeroSettings.earlier() = with(ZeroKey.SHARP, "0.40").with(ZeroKey.DETAIL, "0")

/** The layer's file of a deferred route at 60. */
private val complete = """
    arm=1
    mode=spirv
    pattern=rgss4
    pace_fps=60
    queue_us=25000
    flip_y=auto
    w_guard=1
    require_depth=1
    require_depth_state=1
    auto_skip_upscale=1
    auto_skip_scaled=1
    log_every=0
    queue_next=2
""".trimIndent() + "\n"

/**
 * The layer's deferred receipt and cap was measured on Grid Lite with Neuron+ or GPU
 * generation at an explicit 60. Those two routes get the files that ran. Nothing else changes.
 */
private fun deferredCapTest() {
    // SHA-256 of the files on the Thor during the measured runs of 2026-12-18: one compositor
    // file per route, and the same layer file for both.
    val measured = mapOf(
        ZeroPreset.LITE_NEURON to "572311b5ad0eead3bfb27fef3aa013f6d5e8995d2dd1e803e07e1b2a79c99a1c",
        ZeroPreset.GPU to "d7fba475bb11ffeecbd619e61276b4f1c173490dcf73497f8b01927aa276ef36",
    )
    check(sha256(complete) == "fba841803fcc158ba42d76decbc5ac15746f3db98d6cf60d8e713ba7346bafa7")
    for ((preset, compositor) in measured) {
        val files = preset.settings().earlier().with(ZeroKey.CAP, "60").encode()
        check(files.layer == complete && sha256(files.compositor) == compositor) { preset.name }
    }

    // SHA-256, first 16 digits, of both files at caps 0, 30, 40, 60 and 120 for each preset,
    // taken from the writer as it was before this selection existed (b7c4e28d).
    val before = mapOf(
        "STOCK" to "99349f894f4b2bc3",
        "OFF" to "96412890d9c7c6cd",
        "AUTO" to "d53bb47c744425e0",
        "PAIRED_60" to "d53bb47c744425e0",
        "PAIRED_40" to "d87adbb8af82d9f9",
        "PAIRED_30" to "d87adbb8af82d9f9",
        "LIGHT" to "eb3058629418051d",
        "LITE_NEURON" to "8abd7802c0c76d39",
        "GPU" to "41bd15b4a59d9a2f",
        "NPU_GPU" to "ec97948a9f8903d2",
        "NPU_UPSCALE" to "6326d2e640c89d9f",
        "GPU_UPSCALE" to "5234d689b8d32ff4",
        "NEURON_ONLY" to "00d4ea056d09ecc7",
        "UNCAPPED" to "d87adbb8af82d9f9",
    )
    check(before.keys == originalPresets.map { it.name }.toSet())
    var changed = 0
    for (preset in originalPresets) {
        val text = StringBuilder()
        for (cap in listOf("0", "30", "40", "60", "120")) {
            val (comp, layer) = preset.settings().earlier().with(ZeroKey.CAP, cap).encode()
            val expected = preset in measured && cap == "60"
            check(("queue_next" in layer) == expected) { "${preset.name} at $cap" }
            if (expected) {
                check(layer == complete) { "${preset.name} at $cap" }
                changed++
            }
            // Undo the one permitted edit. The rest must be what the writer produced before.
            text.append(comp).append(if (!expected) layer else
                layer.replace("queue_us=25000\n", "queue_us=0\n").removeSuffix("queue_next=2\n"))
        }
        val now = sha256(text.toString()).take(16)
        check(now == before.getValue(preset.name)) { "${preset.name} files changed: $now" }
    }
    check(changed == 2)

    // From either measured preset at 60, each of these single changes leaves the measured setup.
    val leaves = mapOf(
        ZeroKey.SR to setOf("off", "hybrid", "any", "full", "npu"),
        ZeroKey.FG to setOf("ui", "off"),
        ZeroKey.PATTERN to setOf("off"),
        ZeroKey.LAYER to setOf("never"),
        ZeroKey.CAP to ZeroKey.CAP.values.toSet() - "60",
    )
    for (preset in measured.keys) {
        val base = preset.settings().with(ZeroKey.CAP, "60")
        for (key in ZeroKey.entries) for (value in key.values) {
            val s = base.with(key, value)
            val layer = s.encode().layer.fields()
            val kept = value !in leaves[key].orEmpty()
            check(layer["queue_next"] == if (kept) "2" else null) { "${preset.name} ${key.id}=$value" }
            // The stored paired wait plays no part on these routes.
            check(layer["queue_us"] == if (kept) "25000" else "0") { "${preset.name} ${key.id}=$value" }
            if (kept) check(layer["pace_fps"] == "60")
            // It is derived on every write. Saved profiles neither carry nor accept it.
            check("queue_next" !in s.entries() && "queue_next" !in s.profile())
            check(ZeroSettings.decode(s.profile()) == s)
            check(runCatching { ZeroSettings.decode(s.entries() + ("queue_next" to "2")) }.isFailure)
        }
    }

    // Every route, pattern, layer choice, cap and stored wait.
    var routes = 0
    var paired = 0
    for (sr in ZeroKey.SR.values) for (fg in ZeroKey.FG.values) for (pattern in ZeroKey.PATTERN.values)
        for (mode in ZeroKey.LAYER.values) for (cap in ZeroKey.CAP.values) for (budget in ZeroKey.WAIT.values) {
            val text = ZeroSettings.defaults.with(ZeroKey.SR, sr).with(ZeroKey.FG, fg)
                .with(ZeroKey.PATTERN, pattern).with(ZeroKey.LAYER, mode)
                .with(ZeroKey.CAP, cap).with(ZeroKey.WAIT, budget).encode().layer
            val layer = text.fields()
            val temporal = pattern != "off" && mode != "never"
            val expected = temporal && sr == "lite" && fg in listOf("neuron", "gpu") && cap == "60"
            check(layer["queue_next"] == if (expected) "2" else null) { "$sr $fg $pattern $mode $cap $budget" }
            if (sr == "npu" && fg == "neuron") {
                // A paired route keeps its own wait and never receives the key.
                check("queue_next" !in text && layer["queue_us"] == if (temporal) budget else "0")
                paired++
            } else check(layer["queue_us"] == if (expected) "25000" else "0")
            if (expected) routes++
        }
    // Two routes, two patterns and two layer choices at one cap. Paired: three patterns and three layer choices.
    check(routes == 2 * 2 * 2 * ZeroKey.WAIT.values.size)
    check(paired == 3 * 3 * ZeroKey.CAP.values.size * ZeroKey.WAIT.values.size)
    println("PASS deferred cap on two measured routes at 60 only, routes=$routes paired=$paired")
}

private fun taaEpochTest() {
    val detector = ZeroTaaEpoch()
    val rgss = ZeroPreset.PAIRED_60.settings()
    fun publish(s: ZeroSettings, paused: Boolean = false): Int {
        val epoch = detector.select(s.detectTaa)
        val files = ZeroFocus.files(s, paused, epoch)
        check(files.layer.fields()["taa_epoch"] == epoch.toString())
        if (!paused) {
            check(files.compositor.fields()["taa_epoch"] == epoch.toString())
            check(files.compositor.fields()["auto_skip_taa"] == if (epoch > 0) "1" else "0")
        }
        return epoch
    }
    var active = publish(rgss)
    check(active > 0 && "taa_epoch" !in rgss.entries())
    for (disabled in listOf(rgss.with(ZeroKey.DETECT_TAA, "0"), rgss.with(ZeroKey.PATTERN, "grid2x2"),
                            rgss.with(ZeroKey.LAYER, "never"), ZeroSettings.disabled)) {
        check(publish(rgss, paused = true) == active)
        check(publish(rgss.with(ZeroKey.LAYER_LOG, "1")) == active)
        check(publish(disabled) == 0)
        val next = publish(rgss)
        check(next > 0 && next != active)
        active = next
    }
    println("PASS TAA detector opt-out, pattern changes, focus and fresh re-arming")
}

private fun focusTest() {
    val queued = ZeroSession(true, "new", ZeroScope.from("game:123"))
    val confirmed = ZeroFocus("new", 123, false)
    val client = confirmed.copy(steamId = null)
    check(ZeroFocus.paused(queued, true, null))
    check(ZeroFocus.paused(queued, true, client))
    check(ZeroFocus.paused(queued, true, confirmed.copy(sessionId = "old")))
    check(ZeroFocus.paused(queued, true, confirmed.copy(steamId = 321)))
    check(ZeroFocus.paused(queued, true, confirmed.copy(pip = true)))
    check(ZeroFocus.paused(queued, false, confirmed.copy(pip = true)))
    check(!ZeroFocus.paused(queued, true, confirmed))
    check(!ZeroFocus.paused(queued.copy(scope = null), true, confirmed))
    check(!ZeroFocus.paused(queued, false, client))
    check(!ZeroFocus.paused(queued.copy(running = false), true, null))
    val deferred = listOf(ZeroPreset.LITE_NEURON, ZeroPreset.GPU).map { it.settings().with(ZeroKey.CAP, "60") }
    // The layer's pacing lines are the same whether or not the compositor is parked.
    for (s in deferred) check(ZeroFocus.files(s, true).layer.endsWith("log_every=0\nqueue_next=2\n"))
    for (s in ZeroPreset.entries.map { it.settings() } + ZeroSettings.defaults + deferred) {
        val label = ZeroSummary.sessionEngine(s, false, true)
        val stopped = ZeroSummary.sessionEngine(s, true, true)
        if (s.fg == "ui") check(label == null && stopped == null)
        else if (s.fg == "off") check(label == "Off" && stopped == "Off")
        else {
            check(label == "${ZeroSummary.fg(s.fg)} ×${s[ZeroKey.MULTIPLIER]}" && stopped == "Paused")
            if (s.usesNpu) check(ZeroSummary.sessionEngine(s.resolve(false), false, false) == "Off · NPU unavailable")
        }
        val idle = ZeroFocus.files(s, true)
        val live = ZeroFocus.files(s, false)
        check(live == s.encode() && live.layer == idle.layer)
        val keys = idle.compositor.fields()
        check(keys["enable"] == "0" && keys["fg_force_mult"] == "0")
        check(keys["fg"] == if (s.fg == "ui") "ui" else "off")
    }
    val report = ZeroSummary.report("Test", 33, "SM8550", "v73", true,
        ZeroPreset.AUTO.settings(), ZeroLive(), emptyMap(), paused = true)
    check("Status · Paused outside gameplay" in report)
    println("PASS Steam focus, PiP, stale launches and pre-launch layer configuration")
}

private fun profileTest() {
    val global = ZeroPreset.GPU.settings()
    val title = ZeroPreset.PAIRED_40.settings()
    val key = checkNotNull(ZeroScope.from("program:/private/path/game.exe"))
    check(key.fileKey.matches(Regex("[a-f0-9]{64}")) && !key.desktop)
    check(key == ZeroScope.from("program:/private/path/game.exe"))
    check(key != ZeroScope.from("game:/private/path/game.exe"))
    check(ZeroScope.from("desktop")!!.desktop)
    check(ZeroScope.from("program:") == null && ZeroScope.from("game") == null)
    val state = ZeroSnapshot(ZeroSession(true, "one", key), mapOf(ZeroTarget.GENERAL to global))
    check(state.selection(ZeroTarget.TITLE) == global && !state.hasOverride)
    val own = state.change(ZeroTarget.TITLE, title).change(ZeroTarget.A, title)
    check(own.selection(own.active) == title && own.active == ZeroTarget.TITLE)
    val edited = own.change(ZeroTarget.GENERAL, ZeroSettings.disabled)
    check(edited.selection(edited.active) == title)
    val reset = edited.change(ZeroTarget.TITLE, null)
    check(reset.selection(reset.active) == ZeroSettings.disabled)
    check(reset.selection(ZeroTarget.A) == title && reset.active == ZeroTarget.GENERAL)
    val bad = state.copy(unreadable = setOf(ZeroTarget.TITLE))
    check(bad.hasOverride && bad.selection(bad.active) == ZeroSettings.disabled)
    check(runCatching { bad.change(ZeroTarget.TITLE, null) }.exceptionOrNull() is ZeroConflict)
    check(bad.change(ZeroTarget.TITLE, null, replace = true).selection(ZeroTarget.TITLE) == global)
    for (target in ZeroTarget.entries) {
        val damaged = state.copy(saved = emptyMap(), unreadable = setOf(target))
        check(damaged.needsConfirmation(target))
        check(runCatching { damaged.change(target, global) }.exceptionOrNull() is ZeroConflict)
        val repaired = damaged.change(target, global, replace = true)
        check(repaired.saved[target] == global && target !in repaired.unreadable)
        val slot = target == ZeroTarget.A || target == ZeroTarget.B
        check(repaired.needsConfirmation(target) == slot)
        if (slot) {
            check(runCatching { repaired.change(target, title) }.exceptionOrNull() is ZeroConflict)
            check(repaired.change(target, title, replace = true).saved[target] == title)
        }
    }
    val inherited = state.copy(saved = emptyMap(), unreadable = setOf(ZeroTarget.GENERAL))
    check(inherited.source(ZeroTarget.TITLE) == ZeroTarget.GENERAL)
    check(inherited.selection(ZeroTarget.TITLE) == ZeroSettings.disabled)
    val overridden = inherited.change(ZeroTarget.TITLE, title)
    check(overridden.selection(ZeroTarget.TITLE) == title && overridden.unreadable == inherited.unreadable)
    check(runCatching { overridden.change(ZeroTarget.TITLE, null, replace = true) }.exceptionOrNull() is ZeroConflict)
    val fixed = overridden.change(ZeroTarget.GENERAL, global, replace = true)
    check(fixed.change(ZeroTarget.TITLE, null).selection(ZeroTarget.TITLE) == global)
    val idle = state.copy(session = ZeroSession(false, null, null))
    check(runCatching { idle.change(ZeroTarget.TITLE, title) }.isFailure)
    check(runCatching { idle.change(ZeroTarget.GENERAL, null) }.isFailure)
    println("PASS profiles")
}

private const val paths = "VK_ADD_LAYER_PATH"
private const val layers = "VK_LOADER_LAYERS_ENABLE"
private const val name = "VK_LAYER_THOR_jitter_trial"
private const val config = "JITTER_TRIAL_CONFIG"
private const val log = "JITTER_TRIAL_LOG"
private const val shm = "JITTER_TRIAL_SHM"
private const val skip = "JITTER_TRIAL_AUTOSKIP"
private fun entries(root: String, output: String) = mapOf(paths to root, layers to name,
    config to "$root/jitter-trial.conf", log to output, shm to "$root/jitter-state.bin",
    skip to "$root/auto-skip.state")

private fun environmentTest() {
    val base = mapOf(paths to "/another", layers to "A,B", "EXTRA" to "keep", "UNSET" to null)
    val dir = "/files/zero"
    fun apply(values: Map<String, String?>, attach: Boolean, old: String? = null) =
        ZeroEnvironment.merge(values, emptyMap(), dir, attach, listOfNotNull(old))
    check(apply(base, false).shared === base)
    val layer = apply(base, true).shared
    check(layer[paths] == "$dir:/another" && layer[layers] == "$name,A,B")
    check(apply(layer, true).shared == layer)
    check(apply(layer, false, "/unrelated").shared == layer)
    check(apply(layer, false, dir).shared == base)
    val custom = layer + ("JITTER_TRIAL_LOG" to "/unrelated/output.log")
    check(apply(custom, false, dir).shared["JITTER_TRIAL_LOG"] == "/unrelated/output.log")
    check(apply(custom, true, dir).conflict)

    val overrides = mapOf(
        "1" to mapOf(paths to "/game:/game", layers to null, "EXTRA" to null),
        "2" to mapOf(paths to null, layers to "C,D", "VK_LAYER_PATH" to "/explicit"),
        "3" to mapOf("WINEDLLOVERRIDES" to "tabtip.exe=d"),
    )
    val original = overrides.mapValues { it.value.toMap() }
    val scoped = ZeroEnvironment.merge(base, overrides, dir, true, game = "1")
    check(!scoped.conflict && scoped.shared == layer)
    check(scoped.games.getValue("1") == mapOf(paths to "$dir:/game:/game", layers to name, "EXTRA" to null))
    check(scoped.games.getValue("2") === overrides.getValue("2"))
    val all = ZeroEnvironment.merge(base, overrides, dir, true)
    check(all.games.getValue("2") == mapOf(paths to dir, layers to "$name,C,D", "VK_LAYER_PATH" to "$dir:/explicit"))
    check(all.games.getValue("3") === overrides.getValue("3"))
    check(ZeroEnvironment.merge(all.shared, all.games, dir, true) == all)
    check(overrides == original && base[paths] == "/another")

    for ((key, prefix) in listOf(paths to dir, "VK_LAYER_PATH" to dir, layers to name)) {
        val limit = "x".repeat(8192 - prefix.length - 1)
        val exact = apply(base + (key to limit), true)
        check(!exact.conflict && exact.shared.getValue(key)!!.length == 8192)
        val tooLong = base + (key to limit + "x")
        check(apply(tooLong, true).let { it.conflict && it.shared == tooLong })
        val perGame = overrides + ("4" to mapOf(key to limit + "x"))
        val failed = ZeroEnvironment.merge(base, perGame, dir, true, game = "4")
        check(failed.conflict && failed.shared == base && failed.games == perGame)
        val other = ZeroEnvironment.merge(base, perGame, dir, true, game = "1")
        check(other.games == scoped.games + ("4" to perGame.getValue("4")) && !other.conflict)
        val cleared = ZeroEnvironment.merge(tooLong, mapOf("4" to mapOf(key to null)), dir, true, game = "4")
        check(!cleared.conflict && cleared.shared == tooLong)
        val restored = cleared.shared + cleared.games.getValue("4")
        check(restored.getValue(paths)!!.startsWith(dir) && restored.getValue(layers)!!.startsWith(name))
        check(restored.values.all { it == null || it.length <= 8192 })
    }
    for ((key, value) in listOf("JITTER_TRIAL_CONFIG" to null, "JITTER_TRIAL_SHM" to "/private",
            "VK_LOADER_LAYERS_DISABLE" to name, paths to "bad\u0000path")) {
        val conflict = mapOf("1" to mapOf(key to value))
        val result = ZeroEnvironment.merge(base, conflict, dir, true)
        check(result.conflict && result.shared == base && result.games == conflict)
    }
    check(ZeroEnvironment.game("game:384") == "384")
    check(ZeroEnvironment.game("game:-1") == "4294967295")
    check(ZeroEnvironment.game("game:" + ((3000000001uL shl 32) or 0x02000000uL)) == "3000000001")
    for (other in listOf(null, "desktop", "game:0", "game:4294967296", "game:+12", "program:/hidden"))
        check(ZeroEnvironment.game(other) == null)
    println("PASS scoped environment, nulls, size bounds, conflicts and cleanup")
}

/** Entries an earlier install left behind, with the directories the Lab controller passes. */
private fun leftoverTest() {
    val files = "/data/user/0/com.droiddeck.launcher/files"
    val dir = "$files/zero-lab-02"
    val previous = listOf("$files/zero-lab", "$files/jitter-trial")
    val old = previous[1]
    val attached = entries(dir, "/dev/null")
    // The installer of the first rooted setup wrote these six, into shared or into one game's row.
    val deployed = entries(old, "$old/jitter-trial.log")
    val stale = mapOf(log to "$old/jitter-trial.log")
    val keep = mapOf("WINEDLLOVERRIDES" to "tabtip.exe=d")
    val none = emptyMap<String, Map<String, String?>>()
    fun merge(shared: Map<String, String?>, games: Map<String, Map<String, String?>> = none,
              attach: Boolean = true, game: String? = null) =
        ZeroEnvironment.merge(shared, games, dir, attach, previous, game)
    val failed = mutableListOf<String>()
    fun case(title: String, body: () -> Unit) {
        if (runCatching(body).isFailure) failed.add(title)
    }
    val titles = listOf(null, "384")

    // The regular app's shared map on the Thor, 2026-12-18.
    case("orphan log beside other settings") {
        check(merge(stale + keep) == ZeroEnvironment.Merged(attached + keep, none))
    }
    case("deployed shared entries") {
        for (game in titles) check(merge(deployed, game = game) == ZeroEnvironment.Merged(attached, none))
        check(merge(deployed + keep, attach = false) == ZeroEnvironment.Merged(keep, none))
    }
    case("orphan files of both earlier directories") {
        val orphans = mapOf(shm to "${previous[0]}/jitter-state.bin", skip to "$old/auto-skip.state")
        check(merge(orphans) == ZeroEnvironment.Merged(attached, none))
    }
    // Omit removes the leftover too. Another title's row belongs to its own launch.
    case("orphan log without the layer") {
        val rows = mapOf("384" to stale + keep, "1" to stale)
        val result = merge(stale + keep, rows, attach = false, game = "384")
        check(result == ZeroEnvironment.Merged(keep, mapOf("384" to keep, "1" to stale)))
        check(result.games.getValue("1") === rows.getValue("1"))
    }
    // Only our leftover goes. The other value still blocks the layer and reaches a stock launch.
    case("foreign config beside the orphan log") {
        val foreign = mapOf(config to "/sdcard/jitter-trial.conf")
        check(merge(stale + foreign) == ZeroEnvironment.Merged(foreign, none, true))
        check(merge(stale + foreign, attach = false) == ZeroEnvironment.Merged(foreign, none))
    }

    for ((key, value) in listOf(
        log to "/sdcard/layer.log",
        log to "$old-old/jitter-trial.log",
        log to "$old/../shared_prefs/layer.log",
        log to old,
        shm to "/dev/shm/jitter-state.bin",
        config to "/sdcard/jitter-trial.conf",
        config to "$old-old/jitter-trial.conf",
    )) case("foreign $key=$value") {
        val foreign = mapOf(key to value)
        for (game in titles) {
            val result = merge(foreign, game = game)
            check(result.conflict && result.shared === foreign && result.games.isEmpty())
            val row = merge(keep, mapOf("384" to foreign), game = game)
            check(row.conflict && row.shared === keep && row.games.getValue("384") === foreign)
            check(merge(foreign, mapOf("384" to foreign), false, game) ==
                ZeroEnvironment.Merged(foreign, mapOf("384" to foreign)))
        }
    }
    // "zero-lab" is a string prefix of the current "zero-lab-02".
    case("current directory is not an earlier one") {
        check(merge(attached, attach = false).shared === attached)
        check(merge(attached) == ZeroEnvironment.Merged(attached, none))
    }
    case("another title's row") {
        val rows = mapOf("384" to deployed)
        val result = merge(keep, rows, game = "1")
        check(!result.conflict && result.shared == attached + keep)
        check(result.games.getValue("384") === rows.getValue("384"))
    }
    check(failed.isEmpty()) { "FAIL " + failed.joinToString("; ") }
    println("PASS earlier installs' leftovers, foreign values and prefix collisions")
}

private fun hex(sum: java.security.MessageDigest) = sum.digest().joinToString("") { "%02x".format(it) }

private fun sha256(vararg parts: String): String {
    val sum = java.security.MessageDigest.getInstance("SHA-256")
    for (part in parts) sum.update(part.toByteArray())
    return hex(sum)
}

/**
 * The layer's log is a diagnostic. Off, the default, both files, the saved profile and the
 * copied report are what they were before the switch existed. On changes one value in the
 * layer's file and adds one saved entry.
 */
private fun layerLogSettingsTest() {
    val key = ZeroKey.LAYER_LOG
    check(key.id == "layer_log" && key.initial == "0" && key.values == listOf("0", "1"))
    check(ZeroKey.entries.last() == key)
    val base = ZeroSettings.defaults
    fun ZeroSettings.logged() = with(key, "1")

    // Like every digest in this test, those below were taken from the writer as it was before
    // the switch existed (be2f878c).
    // Every case of settingsTest that does not turn the switch itself. Cases with a source cap
    // of exactly 60 are left out of the first digest only: the deferred cap came after be2f878c and
    // changes their queue lines. The relation between off and on is checked for all of them.
    val files = java.security.MessageDigest.getInstance("SHA-256")
    val profiles = java.security.MessageDigest.getInstance("SHA-256")
    var cases = 0
    for (preset in originalPresets) for (edit in ZeroKey.entries) {
        // Freeze the original 1624 cases. New pacing selections are tested separately.
        if (edit in setOf(key, ZeroKey.LITE_PACING, ZeroKey.NEURON_FIT, ZeroKey.NPU_KNOTS, ZeroKey.PAIRED_KNOTS,
            ZeroKey.POST_MOTION, ZeroKey.PIPELINE_CACHE)) continue
        for (value in edit.values) {
            if ((edit == ZeroKey.SR && value == "any") || (edit == ZeroKey.SHARP && value == "0.10")) continue
            val was = preset.settings().earlier()
            val off = was.with(edit, value)
            val on = off.logged()
            val (comp, layer) = off.encode()
            if (off[ZeroKey.CAP] != "60") files.update((comp + layer).toByteArray())
            profiles.update((off.profile().toString() + "\n").toByteArray())
            check(!off.layerLog && on.layerLog == off.wantsLayer)
            check(layer.lines().count { it.startsWith("log_every=") } == 1 && "log_every=0\n" in layer)
            // On changes that one value, only where the layer is loaded, and nothing else.
            val logged = if (off.wantsLayer) layer.replace("log_every=0\n", "log_every=5\n") else layer
            check((logged != layer) == off.wantsLayer && on.encode() == ZeroFiles(comp, logged))
            // Saved and reported only when on.
            check(key.id !in off.profile() && key.id !in off.listed() && off.entries()[key.id] == "0")
            check(on.profile() == off.profile() + (key.id to "1") && on.listed() == on.entries() -
                ZeroKey.LITE_PACING.id - ZeroKey.NEURON_FIT.id - ZeroKey.NPU_KNOTS.id - ZeroKey.PAIRED_KNOTS.id -
                ZeroKey.POST_MOTION.id - ZeroKey.PIPELINE_CACHE.id)
            check(ZeroSettings.decode(off.profile()) == off && ZeroSettings.decode(off.listed()) == off)
            check(ZeroSettings.decode(on.profile()) == on && on != off)
            // The switch is no part of what the settings are called or compared as.
            check(on.same(off) && off.same(on) && on.same(on) && off.same(off))
            // Without reconstruction its sharpening and filter do nothing, so they tell no two apart.
            val alike = off == was || (off.sr == "off" && was.sr == "off" && edit in listOf(ZeroKey.SHARP, ZeroKey.DETAIL))
            check(off.same(was) == alike && on.same(was) == alike)
            check(ZeroSummary.selection(on) == ZeroSummary.selection(off))
            cases++
        }
    }
    check(cases == 1624) { "The two digests are of 1624 cases, not $cases" }
    check(hex(files) == "388c79531741699f1fb987c9ea8cb421b8cd795822986c23b84ee0528669a4ef")
    check(hex(profiles) == "991d8490b26244b9bfd14bf2aaf0ac28ca350bd30a5a72e59f10aed0e1afc32b")

    // The complete key set of a build without the switch, in the order it writes them.
    val stock = linkedMapOf(
        "sr" to "off", "fg" to "ui", "mult" to "2", "pattern" to "off", "layer" to "auto",
        "pace_fps" to "0", "queue_us" to "0", "mode" to "1", "sharp" to "0.20",
        "grid_strength" to "1.0", "sigma_inv" to "7.0", "static_thresh" to "0.008",
        "motion_lo" to "0.012", "motion_hi" to "0.032", "cam_lo" to "0.22", "cam_hi" to "0.38",
        "temporal_detail" to "1", "npu_sync" to "0", "npu_schedule" to "normal",
        "neuron_mode" to "70", "neuron_workers" to "4", "neuron_corner" to "1", "phase_lag" to "0",
        "sign" to "1", "flip_y" to "auto", "auto_skip_taa" to "1", "auto_skip_upscale" to "1",
        "auto_skip_scaled" to "1", "w_guard" to "1", "require_depth" to "1",
        "require_depth_state" to "1",
    )
    check(base.entries() == stock + (key.id to "0") + (ZeroKey.LITE_PACING.id to "0") +
        (ZeroKey.NEURON_FIT.id to "off") + (ZeroKey.NPU_KNOTS.id to "0") + (ZeroKey.PAIRED_KNOTS.id to "0") +
        (ZeroKey.POST_MOTION.id to "0") + (ZeroKey.PIPELINE_CACHE.id to "0"))
    check(base.listed().toString() == stock.toString())
    val saved = stock - "npu_schedule" + ("early_fold" to "0")
    check(base.profile().toString() == saved.toString())
    // Each of the three saved shapes is read with or without the switch, and nothing looser.
    for (shape in listOf(stock, stock - "npu_schedule", saved)) {
        check(ZeroSettings.decode(shape) == base)
        check(ZeroSettings.decode(shape + (key.id to "0")) == base)
        check(ZeroSettings.decode(shape + (key.id to "1")) == base.logged())
        for (bad in listOf("2", "", "on", "1\nlog_every=1"))
            check(runCatching { ZeroSettings.decode(shape + (key.id to bad)) }.isFailure)
        for (broken in listOf(shape - "mult", shape + ("bogus" to "1"))) {
            check(runCatching { ZeroSettings.decode(broken) }.isFailure)
            check(runCatching { ZeroSettings.decode(broken + (key.id to "1")) }.isFailure)
        }
    }
    check(runCatching { ZeroSettings.decode(mapOf(key.id to "1")) }.isFailure)
    check(runCatching { base.with(key, "2") }.isFailure)
    check(ZeroSettings.decode(mapOf("sr" to "lite", "fg" to "off"), legacy = true)[key] == "0")

    // Only a launch with the layer has a log. The switch alone loads nothing.
    val alone = base.logged()
    check(!alone.wantsLayer && !alone.layerLog && alone.encode() == base.encode())
    val capped = alone.with(ZeroKey.CAP, "45")
    check(capped.layerLog && "log_every=5" in capped.encode().layer.lines())
    check(alone.with(ZeroKey.LAYER, "always").layerLog && !capped.with(ZeroKey.LAYER, "never").layerLog)
    val paired = ZeroPreset.PAIRED_60.settings().logged()
    check(paired.layerLog && paired.resolve(true) == paired && !paired.resolve(false).layerLog)
    check(ZeroFocus.files(paired, true).layer == paired.encode().layer)
    val written = complete.removeSuffix("queue_next=2\n")
    check(ZeroPreset.PAIRED_60.settings().encode().layer == written)
    check(paired.encode().layer == written.replace("log_every=0", "log_every=5"))

    // A preset keeps the switch, as it keeps the choice to load the layer. The two presets
    // that hand everything back reset both.
    for (preset in ZeroPreset.entries) {
        val reset = preset == ZeroPreset.STOCK || preset == ZeroPreset.OFF
        check(preset.settings(paired) == if (reset) preset.settings() else preset.settings().logged()) { preset.name }
        check(preset.settings(preset.settings()) == preset.settings()) { preset.name }
    }

    // DroidDeck's own settings with only the switch on are still DroidDeck's own settings, and
    // the same holds for Zero off. The label says so.
    val stockOn = base.logged()
    val offOn = ZeroSettings.disabled.logged()
    check(stockOn != base && stockOn.same(base) && !stockOn.same(ZeroSettings.disabled))
    check(offOn != ZeroSettings.disabled && offOn.same(ZeroSettings.disabled) && !offOn.same(base))
    check(ZeroSummary.selection(base) == "DroidDeck settings")
    check(ZeroSummary.selection(stockOn) == "DroidDeck settings")
    check(ZeroSummary.selection(ZeroSettings.disabled) == "Zero off · frame generation off")
    check(ZeroSummary.selection(offOn) == "Zero off · frame generation off")
    check(!offOn.layerLog && offOn.encode() == ZeroSettings.disabled.encode())
    check(ZeroPayload.select(stockOn, "v73", emptyList()).isEmpty())
    check(ZeroPayload.select(offOn, "v73", emptyList()).isEmpty())

    // The Profiles page marks a preset as chosen by this comparison. With the switch on it
    // marks exactly the presets it marks with the switch off.
    fun chosen(preset: ZeroPreset, current: ZeroSettings) = preset.settings(current).same(current)
    check(ZeroPreset.STOCK.settings() == base && ZeroPreset.OFF.settings() == ZeroSettings.disabled)
    for (preset in ZeroPreset.entries) for (other in ZeroPreset.entries) {
        val current = other.settings()
        val before = preset.settings(current) == current
        check(chosen(preset, current) == before && chosen(preset, current.logged()) == before) {
            "${preset.name} on ${other.name}"
        }
    }

    // The copied report names the switch only when it is on. Nothing else in it changes,
    // for stock settings too.
    fun report(s: ZeroSettings) = ZeroSummary.report("Test", 33, "SM8550", "v73", true, s, ZeroLive(), emptyMap())
    val plain = report(ZeroPreset.PAIRED_60.settings().earlier())
    // Keep the original report snapshot apart from the new worker results and selection details.
    val extra = "NPU SR only · Not checked\nNPU SR features at 75% · Not checked\nZeroSR NPU at 1365×767 · Not checked\n" +
        "Neuron+ 720p only · Not checked\nNeuron+ 1080p only · Not checked\n"
    val details = " · RGSS 4 · queue wait ≤25 ms"
    check(extra in plain && details in plain)
    check(sha256(plain.replaceFirst(extra, "").replaceFirst(details, "")) == "2118f48f6f6f3a93d4542b1a6281b92b58ce0ae999739f2b36e9ce645c11ae52")
    check(report(paired.earlier()) == plain.replace("require_depth_state=1\n", "require_depth_state=1 layer_log=1\n"))
    check(report(paired.earlier()) != plain && "layer_log" !in plain)
    check("Saved · DroidDeck settings\n" in report(stockOn) && "Saved · DroidDeck settings\n" in report(base))
    println("PASS layer log off writes the earlier files, profiles and report, on adds one value cases=$cases")
}

/**
 * The log's place in the launch environment, for both directory lists the controller passes.
 * The Lab names two earlier directories and not its own. The installable build names its own.
 */
private fun layerLogEnvironmentTest() {
    val root = "/data/user/0/com.droiddeck.launcher/files"
    val own = "/data/user/0/com.droiddeck.launcher.zero/files/jitter-trial"
    val shapes = listOf("$root/zero-lab-02" to listOf("$root/zero-lab", "$root/jitter-trial"), own to listOf(own))
    val disable = "VK_LOADER_LAYERS_DISABLE"
    val keep = mapOf("WINEDLLOVERRIDES" to "tabtip.exe=d")
    val none = emptyMap<String, Map<String, String?>>()
    val titles = listOf(null, "384")
    // The controller removes the file only once it is longer than 1 MiB.
    check(ZeroEnvironment.LOG_LIMIT == 1_048_576L)

    // Without the switch every merge is what it was. The digest is of 60 results of the merge
    // as it was before the switch existed (be2f878c). A launch without the layer ignores it.
    val earlier = "$root/jitter-trial"
    val stored = listOf(
        emptyMap<String, String?>() to none,
        mapOf(paths to "/another", layers to "A,B", "EXTRA" to "keep", "UNSET" to null) to mapOf(
            "1" to mapOf(paths to "/game:/game", layers to null, "EXTRA" to null),
            "2" to mapOf(paths to null, layers to "C,D", "VK_LAYER_PATH" to "/explicit"),
            "384" to keep),
        keep + entries(earlier, "$earlier/jitter-trial.log") to
            mapOf("384" to mapOf(log to "$earlier/jitter-trial.log") + keep),
        mapOf(disable to name) to mapOf("384" to mapOf(disable to null)),
        mapOf(log to "/sdcard/layer.log") to none,
    )
    val unchanged = java.security.MessageDigest.getInstance("SHA-256")
    for ((dir, previous) in shapes) for ((shared, games) in stored) for (game in listOf(null, "1", "384"))
        for (attach in listOf(true, false)) {
            val plain = ZeroEnvironment.merge(shared, games, dir, attach, previous, game)
            unchanged.update((plain.toString() + "\n").toByteArray())
            check(ZeroEnvironment.merge(shared, games, dir, attach, previous, game, false) == plain)
            if (!attach) check(ZeroEnvironment.merge(shared, games, dir, false, previous, game, true) == plain)
        }
    check(hex(unchanged) == "7280da8fa8bc65bd1f1a499b1dc1227c85a158634541ac7867b7cc5946b5851b")

    val failed = mutableListOf<String>()
    for ((dir, previous) in shapes) {
        val lab = dir !in previous
        val file = "$dir/jitter-trial.log"
        val off = entries(dir, "/dev/null")
        val on = entries(dir, file)
        fun merge(shared: Map<String, String?>, games: Map<String, Map<String, String?>>, log: Boolean,
                  game: String? = null, attach: Boolean = true) =
            ZeroEnvironment.merge(shared, games, dir, attach, previous, game, log)
        fun logs(result: ZeroEnvironment.Merged) = (result.games.values + result.shared)
            .flatMap { it.values }.filter { it != null && it.endsWith(".log") }
        fun case(title: String, body: () -> Unit) {
            if (runCatching(body).isFailure) failed.add((if (lab) "Lab: " else "App: ") + title)
        }

        // The stored maps never hold Zero's entries, so each launch starts from the same ones.
        case("on names the file and off does not") {
            for (game in titles) {
                check(merge(keep, none, true, game) == ZeroEnvironment.Merged(keep + on, none))
                check(merge(keep, none, false, game) == ZeroEnvironment.Merged(keep + off, none))
            }
            check(on - log == off - log && on[log] == "$dir/" + ZeroEnvironment.LOG_FILE)
        }
        // The rest feeds a launch copy back in, which a host that stored it would do.
        case("on, then off, in the shared map") {
            for (game in titles) {
                val first = merge(keep, none, true, game)
                val second = merge(first.shared, first.games, false, game)
                check(second == ZeroEnvironment.Merged(keep + off, none) && logs(second).isEmpty())
                check(merge(first.shared, first.games, true, game) == first)
                check(merge(second.shared, second.games, true, game) == first)
                check(merge(second.shared, second.games, false, game) == second)
            }
        }
        // A title that clears a blocking shared value gets Zero's entries in its own row.
        case("on, then off, in a game's row") {
            val blocked = keep + (disable to name)
            val rows = mapOf("384" to mapOf(disable to null))
            val first = merge(blocked, rows, true, "384")
            val second = merge(blocked, rows, false, "384")
            check(!first.conflict && first.shared == blocked && first.games.getValue("384")[log] == file)
            check(!second.conflict && second.games.getValue("384")[log] == "/dev/null")
            check(first.games.getValue("384") - log == second.games.getValue("384") - log)
            check(merge(first.shared, first.games, false, "384") == second && logs(second).isEmpty())
            check(merge(second.shared, second.games, true, "384") == first)
        }
        case("a game's row that holds the entries of a launch with the log") {
            for (game in titles) {
                val result = merge(keep, mapOf("384" to on), false, game)
                // The Lab keeps a row of its own directory and corrects the one value.
                val row = if (lab) off else emptyMap()
                check(result == ZeroEnvironment.Merged(keep + off, mapOf("384" to row)) && logs(result).isEmpty())
                val back = merge(keep, mapOf("384" to off), true, game)
                check(back == ZeroEnvironment.Merged(keep + on, mapOf("384" to if (lab) on else emptyMap())))
            }
        }
        case("the log of an earlier directory") {
            for (old in previous) for (game in titles) for (now in listOf(false, true)) {
                val expected = if (now) on else off
                val stale = mapOf(log to "$old/jitter-trial.log")
                check(merge(keep + entries(old, "$old/jitter-trial.log"), none, now, game) ==
                    ZeroEnvironment.Merged(keep + expected, none))
                check(merge(stale, none, now, game) == ZeroEnvironment.Merged(expected, none))
                check(merge(emptyMap(), mapOf("384" to stale + keep), now, game) ==
                    ZeroEnvironment.Merged(expected, mapOf("384" to keep)))
                val row = merge(keep, mapOf("384" to entries(old, "$old/jitter-trial.log")), now, game)
                check(row == ZeroEnvironment.Merged(keep + expected, mapOf("384" to emptyMap())))
            }
        }
        // Another title's row belongs to its own launch, where it is cleaned.
        case("another title's row") {
            val rows = mapOf("1" to on)
            val result = merge(keep, rows, false, "384")
            check(!result.conflict && result.shared == keep + off && result.games.getValue("1") === rows.getValue("1"))
        }
        // A value that is not ours blocks the layer at either position and reaches a stock launch.
        val foreign = listOf("/sdcard/layer.log", "$dir-old/jitter-trial.log",
            "$dir/../shared_prefs/layer.log", dir) + if (lab) listOf("$dir/other.log") else emptyList()
        for (value in foreign) case("foreign $value") {
            val other = mapOf(log to value)
            for (game in titles) for (now in listOf(false, true)) {
                val result = merge(other, none, now, game)
                check(result.conflict && result.shared === other && result.games.isEmpty())
                val row = merge(keep, mapOf("384" to other), now, game)
                check(row.conflict && row.shared === keep && row.games.getValue("384") === other)
                val beside = merge(on + (log to value), none, now, game)
                check(beside.conflict && beside.shared[log] == value)
                check(merge(other, mapOf("384" to other), now, game, attach = false) ==
                    ZeroEnvironment.Merged(other, mapOf("384" to other)))
            }
        }
        // A bare value equal to the one this launch writes is accepted, as /dev/null always was.
        // The other one is ours only beside this directory's config entry.
        case("a bare log entry") {
            val quiet = mapOf(log to "/dev/null")
            check(merge(quiet, none, false) == ZeroEnvironment.Merged(off, none))
            check(merge(quiet, none, true).let { it.conflict && it.shared === quiet })
            val bare = mapOf(log to file)
            check(merge(bare, none, true) == ZeroEnvironment.Merged(on, none))
            check(merge(bare, none, false).let { if (lab) it.conflict && it.shared === bare else it == ZeroEnvironment.Merged(off, none) })
        }
        // The Lab does not name its own directory. A launch without the layer leaves a map that
        // holds its entries alone, the log's like the other three.
        case("a launch without the layer") {
            val result = merge(keep + on, none, false, attach = false)
            check(if (lab) result.shared == keep + on else result == ZeroEnvironment.Merged(keep, none))
        }
    }
    check(failed.isEmpty()) { "FAIL " + failed.joinToString("; ") }
    println("PASS layer log in the launch environment, both switch orders and foreign values")
}

private fun liveTest() {
    val sr = "S2 750 1280 720 1920 1080 3 23 30 29 28 15"
    val z = checkNotNull(ZeroLive.upscale(sr, 760))
    val timed = sr.replace("S2", "S3")
    check(ZeroLive.upscale("$timed 28 30 24", 760) == z.copy(split = 28, current = 30, timeline = 24))
    check(ZeroLive.upscale("$timed 0 0 0", 760) == z)
    val knots = timed.replace("3 23", "5 23")
    check(ZeroLive.upscale("$knots 0 0 0", 760) == z.copy(route = 5))
    check(ZeroLive.upscale("$knots 1 0 0", 760) == z.copy(route = 5, split = 1))
    check(ZeroLive.upscale(knots.replace("S3", "S5") + " 29 0 0 2 1", 760) ==
        z.copy(route = 5, split = 29, order = ZeroLive.CorrectionOrder(2, 1)))
    for (bad in listOf("0 1 0", "1 1 1", "31 0 0"))
        check(ZeroLive.upscale("$knots $bad", 760) == null)
    val moving = "S4 3300 1281 720 1920 1080 5 5 6 0 0 0 0 0 0 5"
    val resized = checkNotNull(ZeroLive.upscale(moving, 3310))
    check(resized.resizes == 5 && resized.route == 5 && resized.total == 6)
    val changes = ZeroSummary.lines(ZeroLive(sr = resized))
    check("ZeroSR NPU · Last size 1281×720 → 1920×1080" in changes)
    check("Game resolution changed 5 times" in changes)
    check("Correction applied on 0/6 frames" in changes)
    check(changes.last().startsWith("Try ZeroSR GPU"))
    val gpu = checkNotNull(ZeroLive.upscale("S4 2700 1281 720 1920 1080 4 5 6 6 0 0 0 0 0 1", 2701))
    val full = ZeroSummary.lines(ZeroLive(sr = gpu))
    check("Game resolution changed once" in full && full.last() == "Correction applied on 6/6 frames")
    check(ZeroSummary.correction(gpu.copy(w = 1920, h = 1080, flags = 4, grid = 0))!!.startsWith("Already at output size"))
    check(ZeroSummary.correction(resized.copy(h = 1200, flags = 4))!!.contains("both axes"))
    for (bad in listOf(moving.dropLast(2), "$moving 0", moving.dropLast(1) + "0", moving.dropLast(1) + "6",
            moving.replace("S4", "S3"), moving.replace("5 5 6", "3 5 6"), moving.replace("5 5 6", "5 7 6"),
            moving.replace("5 5 6", "5 4 6"), moving.replace("1281", "1921"), moving.replace("1281 720", "1920 1080")))
        check(ZeroLive.upscale(bad, 3310) == null)
    check(ZeroLive.upscale(sr.replace("3 23", "5 23"), 760) == null)
    check(ZeroLive.upscale(timed.replace("3 23", "6 23") + " 0 0 0", 760) == null)
    for (invalid in listOf("31 30 30", "30 31 1", "29 30 30", "30 29 30", "30 30 -1", "29 30"))
        check(ZeroLive.upscale("$timed $invalid", 760) == null)
    check(ZeroLive.upscale(timed.replace("3 23", "1 23") + " 30 30 10", 760) == null)
    check(z.supported && z.temporal && z.strength && z.wantsDetail && !z.taaSkip)
    check(z.route == 3 && z.grid == 29 && z.locked == 28 && z.detail == 15)
    for (bad in listOf(null, "", "garbage", sr.dropLast(5), "$sr /data/game", sr.replace("750", "-1"),
            sr.replace("1280", "0"), sr.replace("23", "33"), sr.replace("29", "31"),
            sr.replace("15", "29"), sr.replace("23", "0"), sr.replace("720", "6".repeat(100)))) {
        check(ZeroLive.upscale(bad, 800) == null)
    }
    check(ZeroLive.upscale(sr, 749) == null && ZeroLive.upscale(sr, 2951) == null)
    check(ZeroLive.upscale(sr, 760, 751) == null && ZeroLive.upscale(sr, 760, 750) == z)
    val job = "N2 770 1080 70 30 26 60 52 5027"
    check(ZeroLive.neuron(job, 770)?.completed == 26)
    check(ZeroLive.neuron(job.replace("52", "60"), 770) == null)
    check(ZeroLive.neuron(job.replace("26", "31"), 770) == null)
    check(ZeroLive.neuron("N2 770 720 70 30 0 30 0 0", 770)?.generated == 0)
    val output = checkNotNull(ZeroLive.output("P2 800 0 502 30 30", 830))
    check(output.sourceRate == 60 && output.outputRate == 120 && !output.neuron)
    val report = ZeroSummary.lines(ZeroLive(output = output))
    check("ZeroFG GPU · 60 groups/s · 120 submitted fps" in report)
    check("30 real + 30 extra frames in 502 ms" in report)
    check(ZeroLive.output("P2 800 1 499 30 20", 830) == null)
    check(ZeroLive.output("P2 800 1 500 30 91", 830) == null)
    check(ZeroLive.output("P2 800 1 500 30 10", 830)?.neuron == true)

    val ledger = java.nio.ByteBuffer.wrap(ledgerOf(719, 1_000, 1280, 720, true).copyOf(416))
        .order(java.nio.ByteOrder.LITTLE_ENDIAN)
    val bytes = ledger.array()
    check(ZeroLive.layer(bytes, 1000)?.draws == 100)
    check(ZeroLive.layer(bytes.copyOf(384), 1000)?.active == true)
    check(ZeroLive.layer(bytes, 999) == null && ZeroLive.layer(bytes, 3000000000L) == null)
    check(ZeroLive.layer(bytes.copyOf(383), 1000) == null)
    for ((i, v) in listOf(0 to 3, 8 to 2, 20 to 2, 32 to 0, 40 to 0, 72 to 4, 76 to 8,
            92 to 0, 376 to 4)) {
        val original = ledger.getInt(i)
        ledger.putInt(i, v)
        check(ZeroLive.layer(bytes, 1001) == null)
        ledger.putInt(i, original)
    }
    val tagged = Int.MIN_VALUE or (1 shl 24)
    for (shift in 0..21 step 3) {
        val flags = 1 or (7 shl (shift + 8))
        ledger.putInt(8, 2).putInt(12, flags).putInt(380, tagged)
        check(ZeroLive.layer(bytes, 1001)?.draws == 100)
        check(ZeroLive.producer(bytes, 1001) == 719)
        for (bad in listOf(0, Int.MIN_VALUE, 1 shl 24, tagged or (1 shl shift))) {
            ledger.putInt(380, bad)
            check(ZeroLive.layer(bytes, 1001) == null && ZeroLive.producer(bytes, 1001) == 0)
        }
        ledger.putInt(380, tagged).putInt(8, 1)
        check(ZeroLive.layer(bytes, 1001) == null)
        ledger.putInt(8, 2).putInt(12, flags xor 1)
        check(ZeroLive.producer(bytes, 1001) == 0)
    }
    ledger.putInt(8, 1).putInt(380, 0).putInt(12, 0).putInt(92, 0)
    check(ZeroLive.layer(bytes, 1001)?.active == false)
    println("PASS bounded live records and phase ledger")
}

private const val SKIPPED = "The picture did not follow the jitter. Jitter paused. If the game has its own TAA, try turning it off."

/** A ledger as the layer writes it. Without a size and inactive is a device it could not jitter on. */
private fun ledgerOf(process: Int, stamp: Long, w: Int = 0, h: Int = 0, active: Boolean = false): ByteArray {
    val ledger = java.nio.ByteBuffer.allocate(384).order(java.nio.ByteOrder.LITTLE_ENDIAN)
    ledger.putInt(0, 2).putInt(4, 0x544a4954).putInt(8, 1).putInt(12, if (active) 1 else 0)
        .putInt(20, 1).putInt(32, w).putInt(36, h).putInt(40, process)
        .putLong(48, 0).putLong(56, 0).putLong(64, stamp)
        .putInt(72, 0).putInt(76, 4).putInt(92, if (active) 100 else 0).putInt(376, 2)
    return ledger.array()
}

private fun reasonTest() {
    val game = 912345
    // layer.state: a helper process that can jitter, and the game, which cannot (reason 2).
    val file = "L1 5000 700 100\nL1 6000 $game 2\n"
    val off = ZeroLive.State(2, 6000)
    // The game is the process the ledger names. Its line counts from the session's start.
    check(ZeroLive.state(file, game, 7000, 4000) == off)
    check(ZeroLive.state(file, 700, 7000, 4000) == ZeroLive.State(100, 5000))
    check(ZeroLive.state(file, game, 7000) == off && ZeroLive.state(file, game, 6000, 6000) == off)
    check(ZeroLive.state(file, 555, 7000, 4000) == null)         // a process without a line
    check(ZeroLive.state(file, game, 7000, 6001) == null)        // written before this session
    check(ZeroLive.state(file, game, 5999, 4000) == null)        // stamped after now
    check(ZeroLive.state("L1 5000 700 100\n", game, 7000, 4000) == null)
    // No ledger, so nothing names the game: the last reason given since this launch began.
    check(ZeroLive.state(file, 0, 7000, 4000, 4000) == off)      // the helper can jitter, which explains nothing
    check(ZeroLive.state(file, 0, 7000, 4000, 5500) == off)
    check(ZeroLive.state(file, 0, 7000, 4000, 6000) == off)
    check(ZeroLive.state(file, 0, 7000, 4000) == null)           // launch unknown
    check(ZeroLive.state(file, 0, 7000, 4000, 6001) == null)     // nothing from this launch
    check(ZeroLive.state(file, 0, 5999, 4000, 4000) == null)     // stamped after now
    val two = "L1 5000 700 21\nL1 6000 701 2\nL1 6500 702 100\n"
    check(ZeroLive.state(two, 0, 7000, 4000, 4000) == off)
    check(ZeroLive.state(two, 0, 5999, 4000, 4000) == ZeroLive.State(21, 5000))
    check(ZeroLive.state("L1 6000 700 21\nL1 5000 701 2\n", 0, 7000, 4000, 4000) == ZeroLive.State(21, 6000))
    check(ZeroLive.state("L1 5000 700 100\nL1 6000 701 100\n", 0, 7000, 4000, 4000) == null)
    check(ZeroLive.state(two, 702, 7000, 4000, 4000) == ZeroLive.State(100, 6500)) // a ledger: its process only
    check(ZeroLive.state(two, 703, 7000, 4000, 4000) == null)
    val line = "L1 6000 $game 2\n"
    check(ZeroLive.state(line, game, 7000) == off)
    check(ZeroLive.state((0..15).joinToString("") { "L1 6000 ${game + it} 2\n" }, game, 7000) == off)
    for (bad in listOf(null, "", "\n", line.dropLast(1), "L2 6000 $game 2\n", "L1 6000 $game 2 7\n", "L1 6000 $game\n",
            "L1 6000 game 2\n", "L1 -6000 $game 2\n", "L1 6000 $game 0\n", "L1 6000 $game 1000\n", "L1 6000 0 2\n",
            "L1 0 $game 2\n", "L1  6000 $game 2\n", " $line", "L1 6000 $game 2\r\n", line + "\n", line + "rubbish\n",
            line + line, "L1 6000 $game 2 /data/game\n", "L1 6000 ${"9".repeat(12)} 2\n",
            "L1 ${"9".repeat(30)} $game 2\n", "S3 6000 $game 2\n",
            (0..16).joinToString("") { "L1 6000 ${game + it} 2\n" }, line + "L1 6000 1 2\n".repeat(100))) {
        check(ZeroLive.state(bad, game, 7000) == null) { "accepted: $bad" }
        check(ZeroLive.state(bad, 0, 7000, 4000, 4000) == null)
    }

    // The ledger of a device the layer could not jitter on: no layer for the panel, but its process.
    val refused = ledgerOf(game, 1_000)
    check(ZeroLive.layer(refused, 1_001) == null && ZeroLive.producer(refused, 1_001) == game)
    check(ZeroLive.producer(ledgerOf(game, 1_000, 1280, 720, true), 1_001) == game)
    check(ZeroLive.producer(refused, 999) == 0 && ZeroLive.producer(refused, 3_000_000_000L) == 0)
    check(ZeroLive.producer(refused.copyOf(383), 1_001) == 0)
    val ledger = java.nio.ByteBuffer.wrap(refused).order(java.nio.ByteOrder.LITTLE_ENDIAN)
    for ((i, v) in listOf(0 to 3, 0 to 0, 4 to 1, 8 to 2, 40 to 0, 40 to -5, 48 to 1, 56 to 1, 64 to 0, 376 to 4)) {
        val original = ledger.getInt(i)
        ledger.putInt(i, v)
        check(ZeroLive.producer(refused, 1_001) == 0) { "accepted: $i=$v" }
        ledger.putInt(i, original)
    }
    check(ZeroLive.producer(refused, 1_001) == game)

    // hold.live: the compositor's hold bits, both verdicts and the game they belong to.
    val held = "H1 6900 9 2 0 $game"
    check(ZeroLive.hold(held, 7000, 0, game) == ZeroLive.Hold(9, 2, 0, true, 6900))
    check(ZeroLive.hold(held, 9100, 6900, game) != null)
    check(ZeroLive.hold(held, 7000, 0, 700)?.mine == false && ZeroLive.hold(held, 7000)?.mine == false)
    check(ZeroLive.hold("H1 6900 0 0 0 0", 7000)?.mine == false)             // no game bound, no ledger
    check(ZeroLive.hold(held, 9101, 0, game) == null && ZeroLive.hold(held, 6899, 0, game) == null)
    check(ZeroLive.hold(held, 7000, 6901, game) == null)                     // from before the last change
    for (bad in listOf(null, "", "H1 6900 65 0 0 1", "H1 6900 64 1 0 1", "H1 6900 64 0 1 1",
            "H1 6900 64 0 0 0", "H1 6900 0 3 0 1", "H1 6900 0 0 2 1", "H1 6900 0 0 0",
            "H1 6900 0 0 0 1 1", "H2 6900 0 0 0 1", "H1 6900 0 0 0 -1", "H1 6900 0 0 0 game", "$held\n",
            "S3 6900 9 2 0 1", "H1 6900 0 0 0 ${"9".repeat(12)}")) {
        check(ZeroLive.hold(bad, 7000, 0, game) == null) { "accepted: $bad" }
    }
    check(ZeroLive.Hold(8, 0, 0, true, 1).skipped && ZeroLive.Hold(0, 2, 0, true, 1).skipped)
    check(!ZeroLive.Hold(55, 1, 1, true, 1).skipped)

    // The one line. Grid Lite with a jitter history asked for (flag 2), locked on none or some of 30 frames.
    fun sr(flags: Int, locked: Int) =
        checkNotNull(ZeroLive.upscale("S3 6900 1280 720 1920 1080 1 $flags 30 30 $locked 0 0 0 0", 7000))
    val head = listOf("Grid Lite · 1280×720 → 1920×1080", "Correction applied on 30/30 frames")
    val history = "Jitter history on 0/30 frames"
    val refusedLine = "Jitter is off: this game's graphics setup does not allow it (reason 2)."
    val none = ZeroLive.Hold(0, 0, 0, false, 6900)
    check(!ZeroLive(state = off, hold = none).hasFrames)
    val unmatched = "H1 6900 64 0 0 $game"
    val waiting = ZeroLive(sr = sr(7, 0), hold = ZeroLive.hold(unmatched, 7000, 0, game))
    check(ZeroSummary.reason(waiting)?.contains("try Fixed pacing") == true)
    check(ZeroSummary.reason(waiting.copy(hold = ZeroLive.hold(unmatched, 7000, 0, game + 1))) == null)
    check(ZeroSummary.reason(waiting.copy(sr = sr(7, 1))) == null)
    check(ZeroSummary.reason(waiting.copy(sr = sr(5, 0))) == null)
    check(ZeroSummary.reason(waiting.copy(state = off)) == refusedLine)

    // A. The layer is refused in the game's process. A new layer, with a new or an old compositor.
    for (hold in listOf(none, null)) {
        val a = ZeroLive(sr = sr(7, 0), state = off, hold = hold)
        check(ZeroSummary.reason(a) == refusedLine)
        check(ZeroSummary.lines(a) == head + history + refusedLine)
        check(ZeroSummary.note(a, true) == null)                               // the lines carry it
        check(ZeroSummary.note(a.copy(sr = null), true) == refusedLine)        // no compositor record
        check(ZeroSummary.note(a.copy(sr = null), false) == ZeroSummary.WAITING) // jitter is not asked for
        check(ZeroSummary.note(a.copy(sr = sr(5, 0)), true) == ZeroSummary.WAITING)
    }
    // A with an older layer: nothing new, with either compositor.
    for (hold in listOf(none, null)) {
        val quiet = ZeroLive(sr = sr(7, 0), hold = hold)
        check(ZeroSummary.reason(quiet) == null && ZeroSummary.lines(quiet) == head + history)
        check(ZeroSummary.note(quiet, true) == ZeroSummary.WAITING)
        check(ZeroSummary.note(quiet.copy(sr = null), true) == ZeroSummary.WAITING)
    }

    // B. The compositor's check skips the game and the layer stops. One sentence, whoever says it.
    val idle = ZeroLive.Layer(1280, 720, false, 0, 1, 9, 1_000, game)
    val idleLine = "Vulkan layer · 1280×720 · jitter idle"
    val skip = ZeroLive.Hold(0, 2, 0, true, 6900)
    val skipped = ZeroLive.State(22, 6500)
    for (b in listOf(
        ZeroLive(idle, sr(15, 0), state = skipped, hold = skip),               // new layer, new compositor
        ZeroLive(idle, sr(15, 0), state = skipped),                            // new layer, old compositor
        ZeroLive(idle, sr(7, 0), state = skipped, hold = none),                // the compositor forgot, the layer has not
        ZeroLive(idle, sr(15, 0), hold = skip),                                // old layer, new compositor
        ZeroLive(idle, sr(7, 0), hold = skip),
        ZeroLive(idle, sr(7, 0), hold = ZeroLive.Hold(8, 0, 0, true, 6900)),
        ZeroLive(idle, sr(15, 0)),                                             // old layer, old compositor
    )) {
        check(ZeroSummary.lines(b) == head + history + SKIPPED + idleLine) { ZeroSummary.lines(b).toString() }
    }
    // The layer shows frames: no wait. Its reason still shows when the compositor has no record.
    check(ZeroSummary.note(ZeroLive(idle, state = skipped), true) == SKIPPED)
    check(ZeroSummary.note(ZeroLive(idle, state = skipped), false) == null)
    check(ZeroSummary.note(ZeroLive(idle, sr(15, 0), state = skipped, hold = skip), true) == null)
    check(ZeroSummary.note(ZeroLive(idle, sr(7, 30)), true) == null && ZeroSummary.note(ZeroLive(idle), true) == null)
    // A verdict another process left behind says nothing about this game.
    val foreign = ZeroLive(idle, sr(15, 0), hold = skip.copy(mine = false))
    check(ZeroSummary.reason(foreign) == null && ZeroSummary.lines(foreign) == head + history + idleLine)
    check(ZeroSummary.lines(foreign.copy(layer = null, state = off)) == head + history + refusedLine)

    // Nothing to explain while the history runs, or when it is not asked for.
    for (fine in listOf(sr(7, 1), sr(7, 30), sr(5, 0), sr(13, 0))) {
        val live = ZeroLive(idle, fine, state = off, hold = ZeroLive.Hold(63, 2, 0, true, 6900))
        check(ZeroSummary.reason(live) == null)
        check(ZeroSummary.lines(live).none { "Jitter is off" in it || it == SKIPPED })
    }

    // Every number of the layer has its words. An unknown one below 100 still says off.
    val setup = "this game's graphics setup does not allow it"
    val driver = "the graphics driver lacks a feature it needs"
    val failed = "the layer could not set itself up"
    val words = mapOf(1 to driver, 2 to setup, 3 to setup, 4 to setup, 5 to driver, 6 to driver,
        7 to "the graphics driver refused the layer's request", 8 to failed, 9 to failed, 10 to driver,
        11 to "the game started without it. Restart the game", 12 to "the game started without it. Restart the game",
        20 to "the layer's settings have it off",
        21 to "an upscaler is already on for this game")
    for (code in 1..120) {
        val want = when {
            code in words -> "Jitter is off: ${words[code]} (reason $code)."
            code == 22 -> SKIPPED
            code < 100 -> "Jitter is off (reason $code)."
            else -> null
        }
        check(ZeroSummary.reason(ZeroLive(sr = sr(7, 0), state = ZeroLive.State(code, 6000))) == want)
    }

    // The compositor's holds on frames the layer did jitter. The layer's own reason comes first.
    val active = ZeroLive.State(100, 6000)
    val busy = ZeroLive.Layer(1280, 720, true, 100, 1, 9, 1_000, game)
    val holds = listOf(
        16 to "The picture cannot be checked at this size or format. Jitter history is off.",
        4 to "The jitter does not show in the picture. Jitter history is off.",
        32 to "The jitter does not show on this screen. Jitter history is off here.",
        2 to "This screen draws too little for jitter history. It is paused here.",
        1 to "Checking that the picture follows the jitter.")
    for ((index, entry) in holds.withIndex()) {
        val (bit, words) = entry
        for (mask in listOf(bit, holds.drop(index).sumOf { it.first })) {
            val live = ZeroLive(busy, sr(7, 0), state = active, hold = ZeroLive.Hold(mask, 1, 0, true, 6900))
            check(ZeroSummary.reason(live) == words)
            check(ZeroSummary.reason(live.copy(state = null)) == words)
            check(ZeroSummary.reason(live.copy(hold = live.hold!!.copy(mine = false))) == null)
            check(ZeroSummary.reason(live.copy(state = off)) == refusedLine)
            check(ZeroSummary.reason(live.copy(hold = live.hold.copy(mask = mask or 8))) == SKIPPED)
        }
    }
    check(ZeroSummary.reason(ZeroLive(busy, sr(7, 0), state = active, hold = ZeroLive.Hold(0, 1, 0, true, 6900))) == null)
    // The layer can jitter and jitters nothing in this picture, a menu for one.
    val ready = "Jitter is ready, but nothing in this picture is being jittered."
    check(ZeroSummary.lines(ZeroLive(idle, sr(7, 0), state = active)) == head + history + ready + idleLine)
    check(ZeroSummary.lines(ZeroLive(idle, sr(7, 0), state = active, hold = none)) == head + history + ready + idleLine)
    check(ZeroSummary.reason(ZeroLive(idle, sr(7, 0))) == null)    // an older layer does not say whether it can

    // Without the two new records the lines are the former ones.
    check(ZeroSummary.lines(ZeroLive(busy, sr(7, 30))) == head +
        "Jitter history on 30/30 frames" + "Vulkan layer · 1280×720 · jitter on 100 draws")
    check(ZeroSummary.lines(ZeroLive(busy, sr(7, 0))) == head + history + "Vulkan layer · 1280×720 · jitter on 100 draws")

    // The process ids select and are gone: neither the readings nor the report carries one.
    val a = ZeroLive(sr = sr(7, 0), state = ZeroLive.state(file, game, 7000, 4000), hold = ZeroLive.hold(held, 7000, 0, game))
    val jitter = ZeroPreset.entries.map { it.settings() }.first { it.wantsLayer && it.requestsJitter }
    val report = ZeroSummary.report("Test", 33, "SM8550", "v73", true, jitter, a, emptyMap(), running = true)
    check(refusedLine in report && "Session running" in report)
    check("$game" !in report && "$game" !in a.toString() && a.hold?.mine == true)
    // The report has the reason once, also when the compositor has no record, and only for a jitter that is asked for.
    val bare = a.copy(sr = null)
    fun shared(s: ZeroSettings, live: ZeroLive, running: Boolean = true, paused: Boolean = false) =
        ZeroSummary.report("Test", 33, "SM8550", "v73", true, s, live, emptyMap(), running = running, paused = paused)
    check(shared(jitter, bare).endsWith("Recent compositor activity\n$refusedLine"))
    check(report.split(refusedLine).size == 2 && shared(jitter, bare).split(refusedLine).size == 2)
    check(refusedLine !in shared(ZeroSettings.defaults, bare) && refusedLine !in shared(jitter, bare, running = false))
    check(refusedLine !in shared(jitter, bare, paused = true))
    check("$game" !in shared(jitter, bare) && "$game" !in bare.toString())
    println("PASS one reason line: the layer's state, the compositor's hold, old and new versions, redaction")
}

/** The reader of the files themselves, on real files. android.os.SystemClock is the test's own. */
private fun readingsTest() {
    val game = 912345
    val dir = java.nio.file.Files.createTempDirectory("zero-readings").toFile()
    fun file(name: String) = java.io.File(dir, name)
    fun put(name: String, text: String) = file(name).writeText(text, Charsets.US_ASCII)
    try {
        android.os.SystemClock.now = 7000
        check(ZeroReadings.read(dir, 0, 0, 4000, 4000) == ZeroLive())
        // An older layer and compositor: the readings are what they were.
        val record = "S3 6900 1280 720 1920 1080 1 7 30 30 0 0 0 0 0"
        put("sr.live", record)
        val old = ZeroReadings.read(dir, 0, 0, 4000, 4000)
        check(old.sr?.temporal == true && old == ZeroLive(sr = old.sr))
        // A. The game's device is refused. A helper process jitters. The ledger names the game.
        put("layer.state", "L1 5000 700 100\nL1 6000 $game 2\n")
        put("hold.live", "H1 6900 0 0 0 0")
        file("jitter-state.bin").writeBytes(ledgerOf(game, System.nanoTime()))
        val a = ZeroReadings.read(dir, 0, 0, 4000, 4000)
        check(a.layer == null && a.state == ZeroLive.State(2, 6000) && a.hold == ZeroLive.Hold(0, 0, 0, false, 6900))
        check(ZeroSummary.reason(a) == "Jitter is off: this game's graphics setup does not allow it (reason 2).")
        // The layer wrote its line once, a minute ago by the file's date. It counts. A record of
        // the compositor that old does not.
        val past = System.currentTimeMillis() - 60_000
        check(file("layer.state").setLastModified(past) && file("hold.live").setLastModified(past))
        val later = ZeroReadings.read(dir, 0, 0, 4000, 4000)
        check(later.state == ZeroLive.State(2, 6000) && later.hold == null)
        check(ZeroReadings.read(dir, 0, 0, 6001, 6001).state == null)     // a line from before this session
        check(ZeroReadings.read(dir, 0, 0).state == ZeroLive.State(2, 6000)) // the recorder names no session
        // No ledger: the last reason given since the launch began, and none when that is unknown.
        check(file("jitter-state.bin").delete())
        check(ZeroReadings.read(dir, 0, 0, 4000, 4000).state == ZeroLive.State(2, 6000))
        check(ZeroReadings.read(dir, 0, 0, 4000, 6001).state == null)
        check(ZeroReadings.read(dir, 0, 0).state == null)
        // A ledger too old to count is no ledger.
        file("jitter-state.bin").writeBytes(ledgerOf(700, System.nanoTime()))
        check(ZeroReadings.read(dir, 0, 0, 4000, 4000).state == ZeroLive.State(100, 5000))
        check(file("jitter-state.bin").setLastModified(past))
        check(ZeroReadings.read(dir, 0, 0, 4000, 4000).state == ZeroLive.State(2, 6000))
        // B. The compositor skipped this game and the layer stopped. Both say so: one sentence.
        file("jitter-state.bin").writeBytes(ledgerOf(game, System.nanoTime(), 1280, 720))
        put("sr.live", record)
        put("layer.state", "L1 5000 700 100\nL1 6500 $game 22\n")
        put("hold.live", "H1 6950 0 2 0 $game")
        val b = ZeroReadings.read(dir, 0, 0, 4000, 4000)
        check(b.layer?.active == false && b.state == ZeroLive.State(22, 6500))
        check(b.hold == ZeroLive.Hold(0, 2, 0, true, 6950))
        check(ZeroSummary.lines(b).count { it == SKIPPED } == 1 && ZeroSummary.lines(b).size == 5)
        // Text that is no state file says nothing, and the rest is read as before.
        for (bad in listOf("L1 6500 $game 22", "rubbish\n", "L1 6000 1 2\n".repeat(100))) {
            put("layer.state", bad)
            val read = ZeroReadings.read(dir, 0, 0, 4000, 4000)
            check(read.state == null && read.hold == b.hold && read.layer == b.layer && read.sr == b.sr)
        }
    } finally {
        dir.deleteRecursively()
    }
    println("PASS readings from files: layer.state without an age limit, hold.live with one, absent and malformed files")
}

private fun correctionWindowsTest() {
    val ordered = "S5 1010 1280 720 1920 1080 5 7 6 3 6 0 0 0 0"
    val alternate = checkNotNull(ZeroLive.upscale("$ordered 5 1", 1011))
    val burst = checkNotNull(ZeroLive.upscale("$ordered 1 3", 1011))
    check(alternate.order == ZeroLive.CorrectionOrder(5, 1) && burst.order == ZeroLive.CorrectionOrder(1, 3))
    for (bad in listOf("0 3", "5 2", "1 2", "6 1", "5 -1", "5", "5 2147483647", "0 1 2"))
        check(ZeroLive.upscale("$ordered $bad", 1011) == null)
    for (bad in listOf("3 7", "4 7", "5 6", "5 3"))
        check(ZeroLive.upscale(ordered.replace("5 7", bad) + " 5 1", 1011) == null)
    fun measured(vararg samples: ZeroLive.Upscale): ZeroSample? {
        val meter = ZeroMeter(1000, 0)
        for ((i, sr) in (listOf(burst) + samples).withIndex()) {
            val live = ZeroLive(sr = sr.copy(endMs = 1010L + i * 1000L))
            repeat(2) { meter.add(live) }
        }
        return meter.finish(ZeroPreset.TEMPORAL_NPU.settings())
    }
    check(measured(alternate)!!.lines.any { "5/5 adjacent pairs · longest gap 1 frame" in it })
    check(measured(alternate, burst)!!.lines.any { "6/10 adjacent pairs · longest gap 3 frames" in it })
    check(measured(alternate, burst.copy(order = null)) == null)
    check(measured(burst.copy(order = null), alternate) == null)
    val one = checkNotNull(ZeroLive.upscale("S5 1120 1280 720 1920 1080 5 7 1 0 0 0 0 0 0 0 1", 1121))
    check("Within intervals · longest gap 1 frame" in measured(one)!!.lines)

    fun sample(vararg hits: Int, route: Int = 5, flags: Int = 5): List<String> {
        val meter = ZeroMeter(1000, 0)
        // A missed opening batch must not affect the report. Repeated
        // polls and a gap between receipts must not invent more batches.
        for ((i, count) in (intArrayOf(0) + hits).withIndex()) {
            val at = 1100L + 1000L * i
            val record = "S3 $at 1280 720 1920 1080 $route $flags 30 $count 0 0 0 0 0"
            val live = ZeroLive(sr = checkNotNull(ZeroLive.upscale(record, at + 1)))
            repeat(2) { meter.add(live) }
        }
        val preset = if (flags and 2 != 0) ZeroPreset.TEMPORAL_NPU else ZeroPreset.SPATIAL_NPU
        return checkNotNull(meter.finish(preset.settings())).lines
    }
    val mixed = sample(30, 15, 0)
    check("Correction applied on 45/90 frames" in mixed)
    check("NPU correction intervals · 1 full · 1 partial · 1 without correction" in mixed)
    check(mixed.none { "longest gap" in it })
    check("If fine detail flickers, compare ZeroSR GPU." in mixed)
    check("If fine detail flickers, compare GPU + jitter." in sample(21, 29, flags = 7))
    check("If this continues, compare ZeroSR GPU." in sample(0, 0))
    check(sample(30, 29).none { "compare" in it })
    for (lines in listOf(sample(30, 30), sample(0, 0, route = 4), sample(0, 0, route = 3),
                         sample(0, 0, flags = 4), sample(0, 0, flags = 1))) {
        check(lines.none { "intervals" in it || "compare" in it })
    }
}

private fun meterTest() {
    val pair = ZeroPreset.PAIRED_60.settings()
    // A changing window can end on the same size it started on.
    val mix = checkNotNull(ZeroLive.upscale("S4 1625 1280 720 1920 1080 4 5 30 30 0 0 0 0 0 2", 1626))
    val fixed = mix.copy(resizes = 0, endMs = 1125)
    val spatial = ZeroPreset.SPATIAL_GPU.settings()
    val changing = ZeroMeter(1000, 0)
    changing.add(ZeroLive(sr = fixed))
    changing.add(ZeroLive(sr = mix))
    check(changing.resized && changing.finish(spatial) == null)
    // The first receipt is a boundary, never counted as a complete window.
    val steady = ZeroMeter(1000, 0)
    steady.add(ZeroLive(sr = mix))
    steady.add(ZeroLive(sr = fixed.copy(endMs = 2125)))
    check(!steady.resized && checkNotNull(steady.finish(spatial)).lines.any { "30/30" in it })
    val meter = ZeroMeter(1000, 2_000_000_000L)
    fun read(end: Long, s: String, n: String, p: String, frame: Long, atNs: Long): ZeroLive {
        return ZeroLive(
            ZeroLive.Layer(1280, 722, true, 1, 1, frame, atNs, 912345),
            ZeroLive.upscale("S2 $end 1280 720 1920 1080 3 7 $s", end),
            ZeroLive.neuron("N2 $end 1080 70 $n", end),
            ZeroLive.output("P2 $end 2 $p", end),
        )
    }
    val before = read(999, "90 90 90 0", "30 30 30 30 6000", "500 30 30", 2, 1_000_000_000L)
    val partial = read(1125, "10 10 10 0", "30 30 30 30 6000", "500 30 30", 300, 2_010_000_000L)
    val a = read(1625, "25 24 25 0", "25 25 25 25 5000", "500 20 5", 330, 2_510_000_000L)
    val b = read(2625, "45 45 43 0", "7 5 7 5 9000", "1000 39 35", 390, 3_510_000_000L)
    val late = read(16001, "90 90 90 0", "30 30 30 30 6000", "500 30 30", 1_300, 17_000_000_001L)
    listOf(before, partial, a, a, b, b, late).forEach(meter::add)
    val result = checkNotNull(meter.finish(pair))
    val text = result.lines.joinToString("\n")
    check("60.00 Vulkan presents/s over 1.50 s" in text)
    check("Partial DroidDeck · 39.33 groups/s · 66.00 submitted fps over 1.50 s" in text)
    check("59 real + 40 extra frames" in text)
    check("69/70" in text && "68/70" in text)
    val timed = ZeroMeter(1000, 2_000_000_000L)
    val scheduledA = a.copy(sr = a.sr!!.copy(split = 22, current = 25, timeline = 21))
    val scheduledB = b.copy(sr = b.sr!!.copy(split = 44, current = 45, timeline = 42))
    listOf(partial, scheduledA, scheduledA, scheduledB).forEach(timed::add)
    check("Current source 70/70 · early start 66/70 · parallel 63/70" in
        checkNotNull(timed.finish(pair)).lines)
    check("Correction applied on 69/70 frames" in text)
    val scarce = ZeroMeter(1000, 2_000_000_000L)
    // Both windows are entirely current-source. The second one alone has
    // majority coverage, but the pooled sample still misses more than half.
    val missed = a.sr!!.copy(grid = 0, current = 25)
    val partialB = b.sr!!.copy(grid = 24, current = 45)
    listOf(partial, a.copy(sr = missed), b.copy(sr = partialB)).forEach(scarce::add)
    val hint = ". Compare with Normal under NPU frame timing."
    val pooled = checkNotNull(scarce.finish(pair))
    check("Correction applied on 24/70 frames$hint" in pooled.lines)
    val copied = ZeroSummary.report("Test", 33, "SM8550", "v73", true, pair, ZeroLive(),
        emptyMap(), samples = listOf(pooled))
    check("Correction applied on 24/70 frames$hint" in copied)
    check("Correction applied on 0/25 frames$hint" in ZeroSummary.lines(a.copy(sr = missed)))
    check("Correction applied on 24/45 frames" in ZeroSummary.lines(b.copy(sr = partialB)))
    check(ZeroSummary.correction(missed, 10, 20, 20) == "Correction applied on 10/20 frames")
    check(ZeroSummary.correction(missed.copy(current = 0)) == "Correction applied on 0/25 frames")
    check(ZeroSummary.correction(missed.copy(flags = 3)) == "Correction strength is zero.")
    check(ZeroSummary.correction(missed.copy(flags = 6))!!.startsWith("Unsupported scale."))
    check(ZeroSummary.correction(missed.copy(route = 0)) == null)
    check("30/32 pairs · 30/32 frames · 5.67 ms" in text)
    val report = ZeroSummary.report("Test", 33, "SM8550", "v73", true, pair, ZeroLive(),
        emptyMap(), samples = listOf(result, result, result))
    check("912345" !in report && "912345" !in a.toString())
    check(report.split("59 real + 40 extra frames").size == 3)
    val empty = ZeroMeter(1000, 2_000_000_000L)
    listOf(before, partial, late).forEach(empty::add)
    check(checkNotNull(empty.finish(pair)).lines.isEmpty())
    for (changed in listOf(
        b.copy(layer = b.layer!!.copy(frame = 29)),
        b.copy(layer = b.layer!!.copy(w = 1279)),
        b.copy(layer = ZeroLive.Layer(1280, 722, true, 30, 1, 390, 3_510_000_000L, 721)),
        b.copy(output = b.output!!.copy(periodMs = 1250)),
        b.copy(output = b.output!!.copy(engine = ZeroLive.Engine.GPU)),
        b.copy(sr = b.sr!!.copy(route = 1)),
        b.copy(sr = b.sr!!.copy(flags = 3)),
        b.copy(sr = b.sr!!.copy(flags = 6, grid = 0)),
        b.copy(npu = b.npu!!.copy(mode = 64)),
    )) {
        val mixed = ZeroMeter(1000, 2_000_000_000L)
        mixed.add(a)
        mixed.add(changed)
        check(mixed.finish(pair) == null)
    }
    println("PASS timed windows, coverage gaps, weighted rates, source changes and redaction")
}

private fun launchTest() {
    val gate = ZeroLaunchGate()
    val first = ZeroSession(true, "session", ZeroScope.from("game:10"))
    val next = first.copy(scope = ZeroScope.from("game:11"))
    val stale = gate.begin(first, 0)
    val active = gate.begin(first, 0)
    val none = ZeroLaunchGate.Status.NONE
    val ok = ZeroLaunchGate.Status.PUBLISHED
    val failed = ZeroLaunchGate.Status.FAILED
    gate.complete(stale, 700, failed)
    check(gate.active(active, first, 701) && !gate.active(active, next, 709))
    check(gate.waiting(2499) && !gate.waiting(2500))
    check(!gate.active(active, first, 2501) && gate.status(first, 2501) == failed)
    gate.complete(active, 2502, ok)
    check(gate.status(first, 2503) == failed && gate.status(next, 2503) == none)

    var writes = 0
    val a = gate.begin(first, 3000)
    val b = gate.begin(next, 3200)
    gate.commit(a, ok, { first }, { 3210 }) { writes++ }
    gate.commit(b, ok, { next.copy(sessionId = "other") }, { 3230 }) { writes++ }
    check(writes == 0 && gate.waiting(3240) && gate.ordinary(first) == null)
    check(gate.ordinary(next) === b)
    gate.commit(b, ok, { next }, { 3300 }) {
        check(gate.status(next, 3300) == none)
        writes++
    }
    gate.complete(b, 3310, failed)
    check(writes == 1 && gate.status(next, 3310) == ok && !gate.waiting(3311))

    // A late worker must refuse publication even if the UI never polled the gate.
    val slow = gate.begin(next, 4000)
    gate.commit(slow, ok, { next }, { 6500 }) { error("late write") }
    check(gate.status(next, 6501) == failed)
    val broken = gate.begin(next, 7000)
    check(runCatching { gate.commit(broken, ok, { next }, { 7020 }) { error("disk full") } }.isFailure)
    check(gate.status(next, 7030) == failed)
    var clock = 8000L
    val writing = gate.begin(first, clock)
    gate.commit(writing, ok, { first }, { clock }) { clock += 2600 }
    check(gate.status(first, clock) == failed)
    val blocked = gate.begin(first, 11000)
    gate.commit(blocked, ok, { first }, { 11500 }) { gate.begin(next, 11600) }
    check(gate.waiting(11700) && gate.status(next, 11700) == none)
    gate.reset()
    val ordinary = checkNotNull(gate.ordinary(first))
    check(gate.active(ordinary, first, 99000) && !gate.waiting(99000))
    gate.commit(ordinary, ok, { first }, { 99500 }) { writes++ }
    check(writes == 2 && gate.status(first, 99500) == ok)

    val all = listOf("", "glibc/").flatMap { prefix ->
        listOf("VkLayer_thor_jitter_trial.json", "libVkLayer_thor_jitter_trial.so").map { prefix + it }
    } +
        listOf("", "v81/").flatMap { arch ->
            listOf("sr/ctx/zerosr15_opt3.ctx", "sr/ctx/zerosr20_opt3.ctx",
                "sr/libQnnHtpV" + (if (arch == "") "73" else "81") + "Skel.so",
                "1080/libresident_skel.so", "720/libresident_skel.so").map { arch+"workers/"+it }
        }
    for (preset in ZeroPreset.entries) {
        val settings = preset.settings()
        for (arch in listOf("v73", "v81")) {
            val names = ZeroPayload.select(settings, arch, all)
            check(names.none { it.startsWith(if (arch == "v73") "v81/" else "workers/") })
            check(names.count { "/sr/" in it } == if (settings.useNpuKnots) 1 else if (settings.sr == "npu") 3 else 0)
            check(names.count { "resident_skel" in it } == if (settings.fg == "neuron") 2 else 0)
            check(names.count { "jitter_trial" in it } == if (settings.wantsLayer) 4 else 0)
            if (names.isNotEmpty()) check(runCatching { ZeroPayload.select(settings, arch, all - names.first()) }.isFailure)
        }
        check(runCatching { ZeroPayload.select(settings, null, all) }.isFailure == settings.usesNpu)
    }
    for (arch in listOf("v73", "v81")) {
        val s = ZeroPreset.PAIRED_120.settings().with(ZeroKey.PAIRED_KNOTS, "1")
        val full = ZeroPayload.select(s.with(ZeroKey.PAIRED_KNOTS, "0"), arch, all)
        val models = full.filterNot { it.endsWith(".ctx") }.toSet()
        check(full.size == models.size + 2 && models.count { it.endsWith("resident_skel.so") } == 2)
        check(ZeroPayload.select(s, arch, models) == models)
        check(ZeroPayload.select(s.with(ZeroKey.SCHEDULE, "early"), arch, models) == models)
        for (schedule in listOf("current", "parallel")) {
            check(ZeroPayload.select(s.with(ZeroKey.SCHEDULE, schedule), arch, all) == full)
        }
    }
    check(ZeroPayload.select(ZeroSettings.defaults, "v73", emptySet()).isEmpty())
    check(ZeroPayload.select(ZeroPreset.GPU_UPSCALE.settings(), null, emptySet()).isEmpty())
    for (arch in listOf("v73", "v81")) {
        val prefix = if (arch == "v73") "workers" else "v81/workers"
        val sr = setOf("$prefix/sr/libQnnHtpV${arch.drop(1)}Skel.so", "$prefix/sr/ctx/zerosr15_opt3.ctx")
        val small = setOf("$prefix/720/libresident_skel.so")
        val full = setOf("$prefix/1080/libresident_skel.so")
        for ((probe, assets) in mapOf(ZeroProbe.NPU to sr + full, ZeroProbe.SR to sr,
                ZeroProbe.KNOTS to sr.filterNot { "/ctx/" in it }.toSet(),
                ZeroProbe.FEATURES to sr.filterNot { "/ctx/" in it }.toSet(),
                ZeroProbe.NEURON_720 to small, ZeroProbe.NEURON_1080 to full)) {
            check(ZeroPayload.select(probe, arch, all) == assets)
            check(ZeroPayload.select(probe, arch, assets) == assets)
            for (missing in assets) {
                check(runCatching { ZeroPayload.select(probe, arch, all - missing) }.isFailure)
            }
            check(runCatching { ZeroPayload.select(probe, null, all) }.isFailure)
        }
    }
    check(ZeroPayload.select(ZeroProbe.SYSTEM, null, emptySet()).isEmpty())
    check(ZeroProbe.NPU.neuralArgs() == listOf("720", "3", "2", "6", "70"))
    check(ZeroProbe.SR.neuralArgs() == listOf("--sr"))
    check(ZeroProbe.KNOTS.neuralArgs() == listOf("--knots"))
    check(ZeroProbe.FEATURES.neuralArgs() == listOf("--features"))
    check(ZeroProbe.NEURON_720.neuralArgs() == listOf("--neuron", "720"))
    check(ZeroProbe.NEURON_1080.neuralArgs() == listOf("--neuron", "1080"))
    println("PASS launch gate and scoped payloads")
}

private fun probeTest() {
    for (api in listOf(26, 27, 28, 33)) {
        check(ZeroProbe.gpuSupported(api) == (api >= 28))
        val text = ZeroSummary.report("Zero", api, "unknown", null, false, ZeroSettings.defaults,
            ZeroLive(), emptyMap())
        check((ZeroProbe.GPU_REQUIREMENT in text) == (api < 28))
    }
    var attempts = 0
    check(ZeroInstallIssue.detect(false, true) { attempts++ } == ZeroInstallIssue.PROFILE && attempts == 0)
    check(ZeroInstallIssue.detect(true, false) {} == null)
    check(ZeroInstallIssue.detect(true, true) { error("signature") } == ZeroInstallIssue.LAB)
    check(ZeroInstallIssue.detect(true, false) { throw UnsatisfiedLinkError() } == ZeroInstallIssue.APP)
    val proof = "pair_check=1 samples=13299 verified=6 slot3=3 slot6=3"
    val ok = listOf("residual_layout_verified=2073600", "HTP ready 123 us + 0 us", proof, "PASS pairs=6")
    val privateLog = "/data/user/0/anything/0894342"
    check(ZeroVerdict.npu(0, ok).passed)
    for (line in ok) check(!ZeroVerdict.npu(0, ok - line).passed)
    for (line in ok) check(!ZeroVerdict.npu(0, ok + line).passed)
    for (bad in listOf(proof.dropLast(1), proof.replace("slot3=3 slot6=3", "slot3=0 slot6=6"),
            proof.replace("13299", "0"), proof.replace("verified=6", "verified=5"), proof.replace("check=1", "check=2"))) {
        check(!ZeroVerdict.npu(0, ok.map { if (it == proof) bad else it }).passed)
    }
    check(!ZeroVerdict.npu(0, ok.reversed()).passed)
    check(!ZeroVerdict.npu(0, ok + "FAIL: stale or empty SR output").passed)
    check(!ZeroVerdict.npu(0, ok + "FAIL: unexpected midpoint pixels").passed)
    check(!ZeroVerdict.npu(0, ok + "PASS pairs=1").passed)
    check(!ZeroVerdict.npu(1, ok).passed)
    for (stage in listOf("HTP ready", "HTP submit", "HTP completion", "residual layout mismatch")) {
        val rejected = ZeroVerdict.npu(1, listOf(privateLog, "FAIL: $stage"))
        check(!rejected.passed && privateLog !in rejected.message && "or residual" !in rejected.message)
    }
    val receipts = mapOf(
        ZeroProbe.NPU to ok,
        ZeroProbe.KNOTS to listOf("knot_layout_verified=4187820", ok[1],
            "knot_check=1 samples=2304 verified=6", "PASS knots=767"),
        ZeroProbe.FEATURES to listOf("feature_layout_verified=9331200", ok[1],
            "feature_check=1 samples=4608 verified=6", "PASS features=810"),
        ZeroProbe.SR to ok.take(2) + listOf("sr_check=1 samples=13299 verified=6", "PASS sr=720"),
        ZeroProbe.NEURON_720 to listOf("neuron_check=1 samples=5640 verified=6 slot3=3 slot6=3", "PASS neuron=720"),
        ZeroProbe.NEURON_1080 to listOf("neuron_check=1 samples=13299 verified=6 slot3=3 slot6=3", "PASS neuron=1080"),
    )
    for ((probe, receipt) in receipts) {
        fun result(lines: List<String>, code: Int = 0) = ZeroVerdict.npu(code, lines, probe)
        check(result(receipt).passed && result(receipt).probe == probe)
        if (probe.fgHeight != null) {
            val reloads = if (probe.fgHeight == 720) 13 else 0
            val counters = "local calls=14 reloads=$reloads losses=0"
            check(result(receipt + counters + privateLog) == result(receipt))
            check(!result(listOf(counters)).passed)
            val failed = result(receipt.dropLast(2) + counters + "FAIL: HVX generation", 1)
            check(!failed.passed && "midpoint" in failed.message && counters !in failed.message)
        }
        check(!result(receipt, 1).passed && !result(receipt + "FAIL: owner drain").passed)
        check(!result(receipt.reversed()).passed && privateLog !in result(receipt + privateLog).message)
        for (line in receipt) {
            check(!result(receipt - line).passed)
            check(!result(receipt + line).passed)
        }
        for ((other, lines) in receipts) if (other != probe) {
            check(!result(lines).passed && !result(receipt + lines).passed)
        }
    }
    val knots = receipts.getValue(ZeroProbe.KNOTS)
    for ((index, replacement) in listOf(0 to "knot_layout_verified=4187824",
            2 to "knot_check=1 samples=2304 verified=5", 3 to "PASS knots=768")) {
        check(!ZeroVerdict.npu(0, knots.mapIndexed { i, line -> if (i == index) replacement else line }, ZeroProbe.KNOTS).passed)
    }
    val features = receipts.getValue(ZeroProbe.FEATURES)
    for ((index, replacement) in listOf(0 to "feature_layout_verified=9331199", 0 to ok.first(),
            2 to "feature_check=1 samples=4607 verified=6", 2 to "feature_check=1 samples=4608 verified=5",
            3 to "PASS features=720")) {
        check(!ZeroVerdict.npu(0, features.mapIndexed { i, s -> if (i == index) replacement else s }, ZeroProbe.FEATURES).passed)
    }
    for (wrong in listOf(features + ok.first(), features + "FAIL: stale or empty SR features",
            features + "FAIL: feature layout mismatch", listOf(features[0], features[2], features[1], features[3]))) {
        check(!ZeroVerdict.npu(0, wrong, ZeroProbe.FEATURES).passed)
    }
    val checkpoint = "zero_sr_stage="
    val failed = ZeroVerdict.npu(1, listOf(privateLog, checkpoint + "device", checkpoint + "restore", "FAIL: HTP ready"))
    check(!failed.passed && "restore cached model" in failed.message && "QNN device" !in failed.message)
    val partial = ZeroHistory().record(failed)
        .record(ZeroVerdict.npu(0, receipts.getValue(ZeroProbe.NEURON_720), ZeroProbe.NEURON_720))
        .record(ZeroVerdict.npu(1, listOf(privateLog, "FAIL: HVX handshake"), ZeroProbe.NEURON_1080))
    val partialReport = ZeroSummary.report("Zero", 37, "SM8850", "v81", true, ZeroSettings.defaults,
        ZeroLive(), partial.results)
    check("NPU pair · Failed" in partialReport && "NPU SR only · Not checked" in partialReport &&
        "NPU SR features at 75% · Not checked" in partialReport &&
        "Neuron+ 720p only · Passed" in partialReport && "Neuron+ 1080p only · Failed" in partialReport)
    check(privateLog !in partialReport && "could not open alongside SR" !in partialReport)
    val log = java.io.File.createTempFile("zero-sr", ".log")
    try {
        log.writeText("${privateLog}\n${checkpoint}device\n${checkpoint}restore")
        val srTimeout = ZeroVerdict.interrupted("Timeout", log, ZeroProbe.SR)
        check(srTimeout.probe == ZeroProbe.SR && "QNN device" in srTimeout.message)
        val fgTimeout = ZeroVerdict.interrupted("Timeout", log, ZeroProbe.NEURON_720)
        check(fgTimeout.probe == ZeroProbe.NEURON_720 && fgTimeout.message == "Timeout")
        val timeout = ZeroVerdict.interrupted("Check timed out", log)
        check(!timeout.passed && "QNN device" in timeout.message && privateLog !in timeout.message)
        log.writeText("${checkpoint}device\n" + "x".repeat(65536) + "\n${checkpoint}ready\n")
        check(ZeroVerdict.interrupted("Too large", log).message.endsWith("QNN device"))
        log.writeText("${checkpoint}ready\n" + ok.joinToString("\n") + "\n")
        check(ZeroVerdict.interrupted("Timeout", log).message == "Timeout")
    } finally { log.delete() }
    check(ZeroVerdict.interrupted("Missing", log).message == "Missing")
    val shared = ZeroSummary.report("Zero", 37, "SM8850", "v81", true, ZeroSettings.defaults, ZeroLive(),
        mapOf(ZeroProbe.NPU to failed))
    check("restore cached model" in shared && privateLog !in shared && checkpoint !in shared)
    for (tag in listOf("unknown", "device " + privateLog, privateLog, "")) {
        val malformed = ZeroVerdict.npu(1, listOf(checkpoint + tag, "FAIL: HTP adoption"))
        check(!malformed.passed && "attach" in malformed.message && "Last SR" !in malformed.message)
    }
    check(!ZeroVerdict.npu(0, listOf(checkpoint + "ready")).passed)
    check(ZeroVerdict.npu(0, ok + (checkpoint + "ready")) == ZeroVerdict.npu(0, ok))
    check("Last SR" !in ZeroVerdict.npu(1, ok + (checkpoint + "ready") + "FAIL: HVX handshake").message)
    for ((tag, expected) in listOf("empty SR residual" to "SR output", "midpoint lock" to "frame buffer",
            "write unlock" to "frame buffer", "midpoint slot" to "output buffer")) {
        val failure = ZeroVerdict.npu(1, ok.take(2) + privateLog + "FAIL: $tag")
        check(!failure.passed && expected in failure.message && privateLog !in failure.message)
    }
    val report = ZeroVerdict.npu(0, ok + privateLog)
    check(report == ZeroVerdict.npu(0, ok))
    val fields = "v code turnip api driver grid fg backend samples changed mid left right ms"
        .split(' ').zip(listOf(1, 0, 1, 13, 18, 3, 2, 1, 32400, 13564, 461, 1866, 1844, 352)).toMap()
    fun verdict(data: Map<String, Int>, exit: Int = 0) = ZeroVerdict.gpu(ZeroProbe.TURNIP, exit, data)
    check(verdict(fields).passed)
    for (api in listOf(11, 12, 14)) check(!verdict(fields + ("api" to api)).passed)
    val gridOnly = fields + mapOf("code" to 12, "api" to 12, "fg" to 0, "backend" to 0,
        "mid" to 0, "left" to 0, "right" to 0)
    val unsupported = verdict(gridOnly, 12)
    check(!unsupported.passed && "3 verified Grid Lite" in unsupported.message && "ZeroFG" in unsupported.message)
    for (key in listOf("driver", "grid", "samples", "changed", "mid", "left", "right", "fg", "backend")) {
        val bad = verdict(gridOnly + (key to 1), 12)
        check(!bad.passed && "verified" !in bad.message)
    }
    val first = ZeroDriver("turnip-sdk36", true)
    val second = ZeroDriver("DD-Turnip_v1.7.0", false)
    val result = verdict(fields).copy(driver = first)
    // Only the check runner can measure elapsed time. Native GPU timings exclude setup.
    check(ZeroSummary.verdict(result) ==
        "Passed · 3 Grid Lite renders and 2 ZeroFG midpoints (Auto), 720p → 1080p")
    val compat = verdict(fields + ("backend" to 2)).copy(elapsedMs = 620)
    check(ZeroSummary.verdict(compat) ==
        "Passed · ~0.6 s · 3 Grid Lite renders and 2 ZeroFG midpoints (Compat), 720p → 1080p")
    check(ZeroSummary.verdict(failed.copy(elapsedMs = -1)) == "Failed · ${failed.message}")
    check(ZeroSummary.verdict(failed.copy(elapsedMs = 0)).startsWith("Failed · <0.1 s"))
    val timed = ZeroHistory(first).record(result.copy(elapsedMs = 1682)).record(failed.copy(elapsedMs = 25021))
    val copied = ZeroSummary.report("Zero", 37, "SM8850", "v81", true, ZeroSettings.defaults,
        ZeroLive(), timed.results)
    check("Bundled turnip-sdk36 · Passed · ~1.7 s · ${result.message}" in copied)
    check("NPU pair · Failed · ~25.0 s · ${failed.message}" in copied)
    check("System GPU · Not checked" in copied && privateLog !in copied)
    check(timed.select(second).results.keys == setOf(ZeroProbe.NPU))
    val all = ZeroHistory(first).record(result).record(report)
    check(all.results.size == 2 && all.select(first) == all)
    val other = all.select(second)
    check(other.results == mapOf(ZeroProbe.NPU to report))
    check(other.record(result) == other)
    check(other.select(null).record(result).results == other.results)
    check(ZeroHistory(first).results.isEmpty())
    for (id in listOf("DD-Turnip_v1.2.0-thor", "turnip-sdk36", "turnip25.1.0", "turnip26.3.0-a6xx")) {
        check(ZeroDriver(id, false).label == id)
    }
    for (id in listOf(privateLog, "other import", "turnip25.1.0\nother", "DD-Turnip_v123456789")) {
        check(ZeroDriver(id, false).label == "Selected Turnip")
    }
    check(!ZeroVerdict.gpu(ZeroProbe.SYSTEM, 0, fields).passed)
    check(ZeroVerdict.gpu(ZeroProbe.SYSTEM, 0, fields + mapOf("driver" to 8, "turnip" to 0)).passed)
    for (key in fields.keys) check(!verdict(fields - key).passed)
    for (key in listOf("driver","turnip","samples","changed","fg","grid","backend"))
        check(!verdict(fields + (key to 0)).passed)
    for (code in 1..14) check(!verdict(fields + ("code" to code), code).passed)
    check(verdict(fields + ("code" to 14), 14).message == "ZeroFG midpoint generation or pixel check failed")
    check(!verdict(fields + ("mid" to 1844)).passed)
    check(!verdict(fields + ("extra" to 1)).passed)
    val share = ZeroSummary.report("Zero", 33, "SM8550", "v73", false, ZeroPreset.AUTO.settings(),
        ZeroLive(), mapOf(ZeroProbe.NPU to report))
    check(privateLog !in share && "Status · NPU unavailable" in share && "No recent samples" in share)
    fun status(tag: ZeroNotice) = ZeroSummary.report("Test", 33, "SM8550", "v73", true,
        ZeroPreset.AUTO.settings(), ZeroLive(), emptyMap(), status = tag)
    check("Status · No game session" in status(ZeroNotice.READY))
    check("Status · Setup failed" in status(ZeroNotice.ASSET_ERROR))
    check("Status · Game environment unconfirmed" in status(ZeroNotice.REFRESH_ERROR))
    check("Saved profile unreadable" in status(ZeroNotice.PROFILE_ERROR))
    check("sr=" !in status(ZeroNotice.PROFILE_ERROR))
    println("PASS native check validation, malformed reports and redaction")
}

/** DroidDeck's own rule (LabOverlay.load and its Callbacks) around ours. */
private fun labStartsTest() {
    val folder = java.nio.file.Files.createTempDirectory("lab").toFile()
    val file = java.io.File(folder, "starts")
    var on = true
    /** One process. False once DroidDeck has turned the Lab off. */
    fun start(run: ZeroLabStarts.() -> Unit): Boolean {
        val count = (if (file.isFile) file.readText().trim().toIntOrNull() ?: 0 else 0) + 1
        if (count > 2) { file.delete(); on = false }
        if (on) { file.writeText(count.toString()); ZeroLabStarts(file).run() }
        return on
    }
    val healthy: ZeroLabStarts.() -> Unit = { window(); file.delete(); quiet(); window() }
    val background: ZeroLabStarts.() -> Unit = { quiet() }
    val crash: ZeroLabStarts.() -> Unit = { }                        // before the main thread is free
    val windowCrash: ZeroLabStarts.() -> Unit = { window() }
    val lateWindowCrash: ZeroLabStarts.() -> Unit = { quiet(); window() }
    val lateHealthy: ZeroLabStarts.() -> Unit = { quiet(); window(); file.delete(); quiet(); window() }
    fun again() { file.delete(); on = true }

    repeat(50) { check(start(background)); check(!file.exists()) }
    check(start(healthy) && !file.exists() && start(lateHealthy) && !file.exists())
    // The Lab still goes off at the third start after two crashes, wherever they happened.
    for (first in listOf(crash, windowCrash, lateWindowCrash)) for (second in listOf(crash, windowCrash, lateWindowCrash)) {
        again()
        check(start(first) && file.readText() == "1")
        // Healthy starts without a window neither hide the crash nor add to it.
        repeat(5) { check(start(background)); check(file.readText() == "1") }
        check(start(second) && file.readText() == "2")
        check(!start(background) && !file.exists())
    }
    // A window that stays open clears the count, as before.
    again(); check(start(windowCrash) && start(lateHealthy) && !file.exists())
    // A window first: the later check changes nothing.
    again(); check(start { window(); quiet() } && file.readText() == "1")
    // Leave anything DroidDeck did not write alone.
    for (text in listOf("", "0", "3", "-1", "x", "1\n")) {
        file.writeText(text); ZeroLabStarts(file).run { quiet(); window() }; check(file.readText() == text)
    }
    file.delete(); ZeroLabStarts(file).run { quiet(); window() }; check(!file.exists())
    check(folder.listFiles()!!.isEmpty())
    check(folder.delete())
    println("PASS Lab starts without a window are not counted, crashes are")
}

/**
 * The copied report lists the settings of each 15 s sample the way it lists the saved ones.
 * The layer log switch is named only where it is on, and nothing else in the report changes.
 */
private fun sampleReportTest() {
    fun report(saved: ZeroSettings, vararg samples: ZeroSettings) = ZeroSummary.report(
        "Test", 33, "SM8550", "v73", true, saved, ZeroLive(), emptyMap(),
        samples = samples.map { ZeroSample(it, listOf("measured line")) })
    var cases = 0
    for (preset in ZeroPreset.entries) {
        val off = preset.settings()
        val on = off.with(ZeroKey.LAYER_LOG, "1")
        val line = off.listed().map { (k, v) -> "$k=$v" }.joinToString(" ") + "\n"
        val named = line.dropLast(1) + " layer_log=1\n"
        check("layer_log" !in line) { preset.name }
        // Saved, latest and previous: the same line three times, and no other mention.
        val plain = report(off, off, off)
        val parts = plain.split(line)
        check(parts.size == 4 && "layer_log" !in plain) { preset.name }
        check("Latest 15 s · " in parts[1] && "Previous 15 s · " in parts[2]) { preset.name }
        for ((saved, latest, previous) in listOf(
            Triple(off, on, off), Triple(off, off, on), Triple(on, off, off), Triple(on, on, on),
        )) {
            fun text(s: ZeroSettings) = if (s == on) named else line
            val expected = parts[0] + text(saved) + parts[1] + text(latest) + parts[2] + text(previous) + parts[3]
            check(report(saved, latest, previous) == expected) { preset.name }
            cases++
        }
    }
    println("PASS report names the layer log in a sample only where it is on, cases=$cases")
}

private fun comparisonLabelsTest() {
    fun label(s: ZeroSettings) = ZeroSummary.selection(s)
    val lite = ZeroPreset.GPU_UPSCALE.settings()
    check("jitter off" in label(lite))
    check("RGSS 4" in label(lite.with(ZeroKey.PATTERN, "rgss4")))
    check("Grid 2 × 2" in label(lite.with(ZeroKey.PATTERN, "grid2x2")))
    val pair = ZeroPreset.PAIRED_60.settings()
    check("queue wait ≤25 ms" in label(pair))
    check("queue wait off" in label(pair.with(ZeroKey.WAIT, "0")))
    val omitted = label(pair.with(ZeroKey.LAYER, "never"))
    check("layer omitted" in omitted && "queue wait off" in omitted && "RGSS 4" !in omitted)
    val gpu = ZeroPreset.GPU.settings().with(ZeroKey.WAIT, "4000")
    check("queue wait" !in label(gpu))
    check("queue wait ≤25 ms" in label(gpu.with(ZeroKey.CAP, "60")))
    println("PASS A/B labels distinguish jitter and effective queue waits")
}

private fun litePacingTest() {
    val option = ZeroKey.LITE_PACING
    val off = ZeroPreset.LITE_NEURON.settings().with(ZeroKey.MULTIPLIER, "3").with(ZeroKey.CAP, "40")
    val on = off.with(option, "1")
    val adaptive = off.with(option, "adaptive")
    check("pacing" !in ZeroSummary.selection(off))
    check("Fixed pacing requested" in ZeroSummary.selection(on))
    check("Adaptive pacing requested" in ZeroSummary.selection(adaptive))
    check("queue wait ≤25 ms" in ZeroSummary.selection(adaptive))
    val paused = adaptive.with(ZeroKey.CAP, "60")
    check("Adaptive pacing paused" in ZeroSummary.selection(paused))
    check("queue_feedback" !in paused.encode().layer)
    check(ZeroSettings.decode(adaptive.profile()) == adaptive)
    check(ZeroSettings.decode(adaptive.listed()) == adaptive)
    check(option.id !in off.profile() && ZeroSettings.decode(off.profile()) == off)
    check(!on.same(off) && ZeroSettings.decode(on.profile()) == on)
    check(ZeroSettings.decode(on.listed()) == on)
    check(runCatching { ZeroSettings.decode(on.profile() + (option.id to "2")) }.isFailure)
    check(on.resolve(false) == ZeroSettings.disabled)
    check(ZeroPreset.LITE_NEURON.settings(on)[option] == "0")
    val eligible = mapOf(
        ZeroKey.SR to setOf("lite"), ZeroKey.FG to setOf("neuron"),
        ZeroKey.PATTERN to setOf("rgss4"), ZeroKey.MULTIPLIER to setOf("3"),
        ZeroKey.CAP to setOf("40"), ZeroKey.LAG to setOf("0"),
        ZeroKey.LAYER to setOf("auto", "always"),
    )
    for (key in ZeroKey.entries) for (value in key.values) {
        for (s in listOf(on.with(key, value), adaptive.with(key, value))) {
            val normal = s.with(option, "0").encode()
            val valid = key !in eligible || value in eligible.getValue(key)
            check(s.supportsLitePacing == valid)
            if (valid && s[option] != "0") {
                check("pace_fps=40\nqueue_us=0\n" in normal.layer)
                val extra = if (s[option] == "adaptive") "queue_feedback=1\n" else ""
                check(s.encode() == ZeroFiles(normal.compositor, normal.layer.replace("queue_us=0", "queue_us=25000") + extra))
                check("queue_next" !in s.encode().layer)
            } else check(s.encode() == normal)
        }
    }
    for (preset in ZeroPreset.entries) {
        val old = preset.settings()
        check(old.encode() == old.with(option, "1").encode())
        check(old.encode() == old.with(option, "adaptive").encode())
    }
    println("PASS opt-in temporal Grid Lite at 40 fps, post-present receipt on Neuron+ x3")
}

private fun mixedProfilesTest() {
    val lite = ZeroPreset.LITE_120.settings()
    val paired = ZeroPreset.PAIRED_120.settings()
    check(paired == lite.with(ZeroKey.SR, "npu"))
    check(paired.paired && paired.resolve(false) == ZeroSettings.disabled)
    val npuTest = paired.earlier().with(ZeroKey.LAYER_LOG, "1").encode()
    check(sha256(npuTest.compositor) == "3ded2513f6350cf19aeb987efe691fbec6920947d67d30335c7b1caa0eae0695")
    check(npuTest.layer == lite.with(ZeroKey.LAYER_LOG, "1").encode().layer)
    val gpu = ZeroPreset.GPU_ONLY.settings()
    check(gpu == ZeroSettings.defaults.with(ZeroKey.FG, "gpu") && !gpu.wantsLayer)
    check(!gpu.usesNpu && !gpu.requestsJitter && gpu.resolve(false) == gpu)
    check(lite.resolve(false) == ZeroSettings.disabled && lite.wantsLayer && lite.requestsJitter)
    check(lite.encode().layer.fields()["log_every"] == "0")
    check(lite.encode().layer.fields()["queue_us"] == "0")
    // The t87 810p camera orbit used logging. The preset leaves that diagnostic up to the user.
    val test = ZeroPreset.LITE_120.settings(lite.with(ZeroKey.LAYER_LOG, "1")).earlier().encode()
    check(sha256(test.compositor) == "10b6c0743e3c97527660a1ed86d1f0166e079ab41256d8c043b3ed3505f5e1c3")
    check(sha256(test.layer) == "92cc15472f9886aaf2b6889dfc8cb32203b42f88bbecffb7c81769c28a69bcc0")
    val omit = ZeroPreset.LITE_120.settings(lite.with(ZeroKey.LAYER, "never"))
    check(!omit.wantsLayer && omit.encode().layer.fields()["pace_fps"] == "0")
    val sr = checkNotNull(ZeroLive.upscale("S3 6900 1440 810 1920 1080 1 7 30 30 0 0 0 0 0", 7000))
    val layer = ZeroLive.Layer(1280, 720, true, 80, 1, 8, 5, 42)
    val live = ZeroLive(layer, sr)
    val message = checkNotNull(ZeroSummary.reason(live))
    check("1280×720" in message && "1440×810" in message && "1920" !in message)
    check(ZeroSummary.lines(live).count { it == message } == 1)
    check(ZeroSummary.reason(live.copy(sr = sr.copy(locked = 1))) == null)
    check(ZeroSummary.reason(live.copy(sr = sr.copy(flags = 5))) == null)
    check(ZeroSummary.reason(live.copy(layer = layer.copy(active = false))) == null)
    check(ZeroSummary.reason(live.copy(layer = layer.copy(w = 1444, h = 806))) == null)
    check(ZeroSummary.reason(live.copy(layer = layer.copy(w = 1440, h = 805))) != null)
    check(ZeroSummary.reason(live.copy(layer = layer.copy(w = 1435, h = 810))) != null)
    // New installs, resets and earlier presets start at 0.20 with Detail. What was saved earlier is read as saved.
    for (preset in ZeroPreset.entries - spatialPresets) check(preset.settings()[ZeroKey.SHARP] == "0.20" && preset.settings()[ZeroKey.DETAIL] == "1")
    check("sharp=0.20\n" in lite.encode().compositor && "temporal_detail=1\n" in lite.encode().compositor)
    check(ZeroSettings.decode(lite.earlier().profile()).let { it == lite.earlier() && !it.same(lite) })
    for (s in listOf(ZeroSettings.defaults, ZeroSettings.disabled)) check(s.earlier() != s && s.earlier().same(s))
    println("PASS GPU-only and 30 ×4 profiles, input mismatch detection")
}

private fun neuronFitTest() {
    val key = ZeroKey.NEURON_FIT
    val base = ZeroPreset.PAIRED_60.settings()
    check(key.id !in base.listed() && key.id !in base.profile())
    check(ZeroSettings.decode(base.profile()) == base)
    check(ZeroPreset.LITE_120.settings(base.with(key, "auto"))[key] == "off")
    for (bad in listOf("pad", "scale", "direct", "720", "1", "")) {
        check(runCatching { ZeroSettings.decode(base.profile() + (key.id to bad)) }.isFailure)
    }
    var cases = 0
    for (sr in ZeroKey.SR.values) for (fg in ZeroKey.FG.values)
    for (mult in ZeroKey.MULTIPLIER.values) for (schedule in ZeroKey.SCHEDULE.values)
    for (value in key.values) for (ready in listOf(false, true)) {
        val sel = base.with(ZeroKey.SR, sr).with(ZeroKey.FG, fg).with(ZeroKey.MULTIPLIER, mult)
            .with(ZeroKey.SCHEDULE, schedule).with(key, value)
        check(ZeroSettings.decode(sel.profile()) == sel && ZeroSettings.decode(sel.listed()) == sel)
        val effective = sel.resolve(ready)
        val files = effective.encode()
        val noFit = effective.with(key, "off").encode()
        val requested = fg == "neuron" && value == "auto" && ready
        val expected = if (requested) noFit.compositor.replace("dump_frames=", "neuron_fit=auto\ndump_frames=")
                       else noFit.compositor
        check(files.compositor == expected && files.layer == noFit.layer)
        if (sel.usesNpu && !ready) check(effective == ZeroSettings.disabled)
        val comp = files.compositor.fields()
        check(comp["fg"] == effective.fg)
        check(comp["fg_force_mult"] == if (effective.forcedGeneration) mult else "0")
        check(("early_fold" in comp) == effective.paired)
        check(("async_source" in comp) == (effective.paired && schedule == "parallel"))
        check(("same_source" in comp) == (effective.paired && schedule in listOf("current", "parallel")))
        cases++
    }
    val header = "N3 16000 720 70 3 2 3 2 4000 "
    val scaled = header + "640 480 2 960 720"
    val n = checkNotNull(ZeroLive.neuron(scaled, 16001))
    val p = checkNotNull(ZeroLive.neuron(header + "1280 640 1 1280 640", 16100))
    check(ZeroLive.neuron(scaled, 18201) == null && ZeroLive.neuron(scaled, 17000, 16001) == null)
    check(ZeroLive.neuron(header.replace("720", "1080") + "2048 1152 2 1920 1080", 16100) != null)
    check(ZeroLive.neuron(header + "1079 607 1 1079 607", 16001) != null)
    for (bad in listOf("640 480 3 960 720", "640 480 1 960 720", "640 480 2 959 720", "640 480 2 961 720",
        "1920 1080 2 1280 720", "1280 720 1 1280 720", "1280 721 1 1280 721", "0 30 1 0 30", "8 8 1 8 8",
        "1000 40 1 1000 40", "10000 480 1 0 0", "16 16 2 720 720", "640 480 2 960 720 extra", "")) {
        check(ZeroLive.neuron(header + bad, 16001) == null) { bad }
    }
    check(ZeroSummary.lines(ZeroLive(npu = n)).any { "640×480" in it && "scaled to 960×720" in it && "1280×720" in it })
    check(ZeroSummary.lines(ZeroLive(npu = p)).any { "1280×640" in it && "padded" in it })
    fun sample(last: ZeroLive.Neuron): ZeroSample? {
        val meter = ZeroMeter(15000, 0)
        meter.add(ZeroLive(npu = n))
        meter.add(ZeroLive(npu = last.copy(endMs = 16500)))
        return meter.finish(base.with(key, "auto"))
    }
    check(sample(n)!!.lines.any { "scaled to 960×720" in it })
    check(sample(p) == null && sample(n.copy(fit = null)) == null)
    println("PASS optional Neuron+ fit, strict geometry and independent backend routing cases=$cases")
}

/** DroidDeck-Bionic 19.6-r1's own function, with @ for the dollar sign. */
private val searchingFunction = """programs_left() { # a program of this prefix is still running, apart from Wine's own services and this script's helpers
  for p in /proc/[0-9]*; do
    q=@{p#/proc/}
    [ -O "@p" ] || continue
    [ "@q" = "@@" ] || [ "@q" = "@{GT:-x}" ] && continue
    c=; read -r c < "@p/comm" 2>/dev/null
    case "@c" in
      ""|wineserver|services.exe|winedevice.exe|plugplay.exe|explorer.exe|svchost.exe|rpcss.exe|conhost.exe|start.exe|\
      winemenubuilder|wineboot.exe|tabtip.exe) continue ;;
    esac
    tr '\0' '\n' 2>/dev/null < "@p/environ" | grep -qx "WINEPREFIX=@COMPAT/pfx" && return 0
  done
  return 1
}
""".replace('@', '$')

private fun launchScriptTest() {
    val tools = java.nio.file.Files.createTempDirectory("tools").toFile()
    fun script(tool: String) = java.io.File(tools, "$tool/bionic/launch.sh")
    fun put(tool: String, text: String) = script(tool).apply { parentFile.mkdirs(); writeText(text, Charsets.ISO_8859_1) }
    val before = "#!/system/bin/sh\n# caf\u00e9 \u00ff\n"
    val after = "\nwhile programs_left; do sleep 2; done\n"
    val known = before + searchingFunction + after

    val fixed = checkNotNull(ZeroLaunchScript.fixed(known))
    check(fixed.startsWith(before) && fixed.endsWith(after) && fixed.split("programs_left() {").size == 2)
    check("LEFT=\$ID" in fixed && '@' !in fixed)
    // Anything not known exactly is left alone, the result included.
    for (other in listOf("", before + after, fixed, known + searchingFunction, known.replace("sleep 2", "sleep \$LEFT"),
                         known.replace("\\0", "\\1"), known + "process_id() { :; }\n",
                         known + "ID=1\n"))
        check(ZeroLaunchScript.fixed(other) == null)

    val first = put("DroidDeck-Bionic-19.6-r1", known)
    val permissions = java.nio.file.attribute.PosixFilePermissions.fromString("rwxr-xr-x")
    java.nio.file.Files.setPosixFilePermissions(first.toPath(), permissions)
    put("DroidDeck-Bionic-20.0-r1", before + after)
    put("DroidDeck-Proton-11", known)
    java.io.File(tools, "DroidDeck-Bionic-empty").mkdirs()
    first.inputStream().use { running ->
        check(ZeroLaunchScript.repair(tools) == 1)
        // The shell of a running game reads on in the script it opened.
        check(running.readBytes().toString(Charsets.ISO_8859_1) == known)
    }
    check(first.readText(Charsets.ISO_8859_1) == fixed)
    check(java.nio.file.Files.getPosixFilePermissions(first.toPath()) == permissions)
    check(script("DroidDeck-Bionic-20.0-r1").readText(Charsets.ISO_8859_1) == before + after)
    check(script("DroidDeck-Proton-11").readText(Charsets.ISO_8859_1) == known)
    check(ZeroLaunchScript.repair(tools) == 0 && ZeroLaunchScript.repair(java.io.File(tools, "none")) == 0)
    check(tools.walk().none { it.name.endsWith(".zero") })
    check(tools.deleteRecursively())
    println("PASS the launch script remembers the game, and only a known script is changed")
}

private fun wineGuardTest() {
    val session = "usr/local/bin/droiddeck-session"
    val seed = "usr/local/bin/droiddeck-seed-redists"
    val known = mapOf(
        session to """    comm_running() {
      local p comm
      for p in "@{2:-/proc}"/[0-9]*; do
        read -r comm 2>/dev/null < "@p/comm" && [ "@comm" = "@1" ] && return 0
      done
      return 1
    }
""",
        seed to """[ -z "@{DROIDDECK_SEED_DEFERRED:-}" ] || ! pgrep -x wineserver >/dev/null 2>&1 || exit 0
""").mapValues { it.value.replace('@', '$') }
    val folder = java.nio.file.Files.createTempDirectory("guard").toFile()
    for ((asset, text) in known) {
        val fixed = checkNotNull(ZeroWineGuard.fixed(asset, "before \u00e9\n" + text + "after\n"))
        check(fixed.startsWith("before \u00e9\n") && fixed.endsWith("after\n") && "linker64" in fixed && '@' !in fixed)
        // Changed already, in there twice, another text, or another script's.
        for (other in listOf(fixed, text + text, text.replace("return 0", "return 2").replace("exit 0", "exit 2"), ""))
            check(ZeroWineGuard.fixed(asset, other) == null)
        check(ZeroWineGuard.fixed(if (asset == seed) session else seed, text) == null)
        val copy = java.io.File(folder, "copy.staged")
        val bytes = byteArrayOf(-61, -87, -1, 10)
        copy.writeBytes(bytes + text.toByteArray() + bytes)
        ZeroWineGuard.repair(asset, copy)
        check(copy.readBytes().contentEquals(bytes + ZeroWineGuard.fixed(asset, text)!!.toByteArray() + bytes))
        copy.writeBytes(bytes)
        ZeroWineGuard.repair(asset, copy)
        check(copy.readBytes().contentEquals(bytes))
    }
    val library = java.io.File(folder, "libfakeinput.so")
    library.writeText(known.getValue(session))
    ZeroWineGuard.repair("libfakeinput.so", library)
    ZeroWineGuard.repair(session, java.io.File(folder, "none"))
    check(library.readText() == known.getValue(session) && !java.io.File(folder, "none").exists())
    check(ZeroWineGuard.MARK.isNotEmpty() && ZeroWineGuard.MARK.none { it.isWhitespace() })
    val game = "usr/local/bin/droiddeck-game-env"
    val path = "/data/user/0/test.app/files/zero-trial"
    val call = "    launch, launch_env = system_graphics_launch(launch, launch_env)\n"
    val prepared = checkNotNull(ZeroWineGuard.fixed(game, call, path))
    check(prepared.endsWith(call) && path in prepared && "__ZERO_DIR__" !in prepared)
    check(ZeroWineGuard.fixed(game, prepared, path) == null)
    check(ZeroWineGuard.fixed(game, call + call, path) == null)
    check(ZeroWineGuard.fixed(game, call, path + "/../other") == null)
    check(ZeroWineGuard.fixed(game, call, path + "\"") == null)
    folder.deleteRecursively()
}

fun main() {
    labStartsTest()
    launchScriptTest()
    wineGuardTest()
    neuronFitTest()
    mixedProfilesTest()
    comparisonLabelsTest()
    sampleReportTest()
    launchTest()
    probeTest()
    liveTest()
    reasonTest()
    readingsTest()
    correctionWindowsTest()
    meterTest()
    settingsTest()
    litePacingTest()
    deferredCapTest()
    profileTest()
    taaEpochTest()
    focusTest()
    environmentTest()
    leftoverTest()
    layerLogSettingsTest()
    layerLogEnvironmentTest()
}
