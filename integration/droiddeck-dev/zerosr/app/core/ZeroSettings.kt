package com.droiddeck.launcher.session.zero

/** Wire values are shared by the host, Android and the two native readers. */
internal enum class ZeroKey(
    val id: String,
    val initial: String,
    vararg choices: String,
) {
    SR("sr", "off", "off", "hybrid", "any", "lite", "full", "npu"),
    FG("fg", "ui", "ui", "off", "gpu", "neuron"),
    MULTIPLIER("mult", "2", "2", "3", "4"),
    PATTERN("pattern", "off", "off", "rgss4", "grid2x2"),
    LAYER("layer", "auto", "auto", "always", "never"),
    CAP("pace_fps", "0", "0", "30", "40", "45", "48", "50", "55", "60", "72", "90", "120"),
    WAIT("queue_us", "0", "0", "2000", "4000", "8000", "12000", "16000", "25000"),
    VIEW("mode", "1", "1", "2", "3"),
    SHARP("sharp", "0.20", "0", "0.10", "0.20", "0.30", "0.40", "0.50", "0.60", "0.80", "1.0"),
    STRENGTH("grid_strength", "1.0", "0", "0.25", "0.5", "0.75", "1.0", "1.25"),
    RANGE("sigma_inv", "7.0", "4.0", "5.5", "7.0", "8.5", "10.0"),
    STATIC("static_thresh", "0.008", "0.004", "0.008", "0.012"),
    MOTION_LOW("motion_lo", "0.012", "0.008", "0.012", "0.016"),
    MOTION_HIGH("motion_hi", "0.032", "0.024", "0.032", "0.040"),
    CAMERA_LOW("cam_lo", "0.22", "0.15", "0.22", "0.29"),
    CAMERA_HIGH("cam_hi", "0.38", "0.32", "0.38", "0.44"),
    DETAIL("temporal_detail", "1"),
    DIRECT_WAIT("npu_sync", "0"),
    SCHEDULE("npu_schedule", "normal", "normal", "early", "current", "parallel"),
    MODE("neuron_mode", "70", "52", "60", "64", "66", "68", "69", "70"),
    WORKERS("neuron_workers", "4", "1", "2", "3", "4"),
    POWER("neuron_corner", "1", "1", "2", "3"),
    LAG("phase_lag", "0", "0", "1", "2", "3"),
    SIGN("sign", "1", "1", "-1"),
    FLIP("flip_y", "auto", "auto", "0", "1"),
    DETECT_TAA("auto_skip_taa", "1"),
    SKIP_UPSCALE("auto_skip_upscale", "1"),
    SKIP_SCALED("auto_skip_scaled", "1"),
    GUARD_W("w_guard", "1"),
    DEPTH("require_depth", "1"),
    DEPTH_STATE("require_depth_state", "1"),
    // The native bridge fits only non-native Neuron+ planes. SR always uses the actual scene.
    NEURON_FIT("neuron_fit", "off", "off", "auto"),
    // Opt in separately. WAIT may contain an old paired-path value.
    LITE_PACING("lite_pacing", "0", "0", "1", "adaptive"),
    // A saved SR-only choice must not change what an existing Neuron+ preset runs.
    NPU_KNOTS("npu_knots", "0"),
    PAIRED_KNOTS("paired_knots", "0"),
    POST_MOTION("post_motion", "0"),
    PIPELINE_CACHE("pipeline_cache", "0", "0", "1", "fg"),
    // Diagnostic. Neither native reader knows this name. See ZeroSettings.layerLog.
    LAYER_LOG("layer_log", "0");

    val values = choices.toList().ifEmpty { listOf("0", "1") }
}

/**
 * A complete, validated intent. Build an effective config separately so temporarily
 * disabling the layer or the DSP never overwrites a saved selection.
 */
internal class ZeroSettings private constructor(private val values: Map<ZeroKey, String>) {
    operator fun get(key: ZeroKey): String = values.getValue(key)

    fun with(key: ZeroKey, value: String): ZeroSettings {
        require(value in key.values) { "Unsupported ${key.id} selection" }
        return if (value == get(key)) this else ZeroSettings(values + (key to value))
    }

    fun entries(): Map<String, String> = values.mapKeys { it.key.id }

    /** Keep existing reports and profiles byte-compatible until the user opts in. */
    fun listed(): Map<String, String> =
        values.filterNot { (key, value) -> key.id in optionalKeys && value == key.initial }.mapKeys { it.key.id }

    /** Keep normal and early profiles readable by builds that predate the current-frame path. */
    fun profile(): Map<String, String> = when (val mode = get(ZeroKey.SCHEDULE)) {
        "normal", "early" -> listed() - ZeroKey.SCHEDULE.id + ("early_fold" to if (mode == "early") "1" else "0")
        else -> listed()
    }

    override fun equals(other: Any?): Boolean = other is ZeroSettings && values == other.values
    override fun hashCode() = values.hashCode()

    /**
     * The same choices, whatever the layer log. That switch is a diagnostic. It does not make
     * DroidDeck's own settings, Zero off or a preset into something else. Without
     * reconstruction its sharpening and filter do nothing, and what was saved before
     * their defaults changed is still the same choice.
     */
    fun same(other: ZeroSettings): Boolean = chosen() == other.chosen()

    private fun chosen(): ZeroSettings = with(ZeroKey.LAYER_LOG, "0")
        .with(ZeroKey.POST_MOTION, if (usePostMotion) "1" else "0")
        .with(ZeroKey.PIPELINE_CACHE, pipelinePolicy)
        .with(ZeroKey.NPU_KNOTS, if (useNpuKnots && !paired) "1" else "0")
        .with(ZeroKey.PAIRED_KNOTS, if (useNpuKnots && paired) "1" else "0").let {
            if (sr == "off") it.with(ZeroKey.SHARP, ZeroKey.SHARP.initial).with(ZeroKey.DETAIL, ZeroKey.DETAIL.initial) else it
        }

    val sr get() = get(ZeroKey.SR)
    val fg get() = get(ZeroKey.FG)
    // The continuous worker has no current-source path. Keep this in sync
    // with jsr_source_mode so a Current or Parallel selection is honored.
    val canPairKnots get() = paired && get(ZeroKey.SCHEDULE) in setOf("normal", "early")
    val useNpuKnots get() = (sr == "npu" && fg == "off" && get(ZeroKey.NPU_KNOTS) == "1") ||
        (canPairKnots && get(ZeroKey.PAIRED_KNOTS) == "1")
    val usesNpu get() = sr == "npu" || fg == "neuron"
    val requestsJitter get() = sr != "off" && get(ZeroKey.PATTERN) != "off"
    val wantsLayer get() = when (get(ZeroKey.LAYER)) {
        "always" -> true
        "never" -> false
        else -> requestsJitter || get(ZeroKey.CAP) != "0"
    }

    /**
     * The layer's log goes to a file in Zero's directory instead of nowhere: its settings,
     * device and swapchain lines, and its counters every five seconds. One answer for both
     * halves: [encode] turns the counters on and ZeroEnvironment.merge names the file.
     * A launch without the layer has neither.
     */
    val layerLog get() = wantsLayer && get(ZeroKey.LAYER_LOG) == "1"

    val effectivePattern get() = if (wantsLayer && requestsJitter) get(ZeroKey.PATTERN) else "off"
    val detectTaa get() = effectivePattern == "rgss4" && get(ZeroKey.DETECT_TAA) == "1"
    val forcedGeneration get() = fg == "neuron" || fg == "gpu"
    val paired get() = sr == "npu" && fg == "neuron"
    val canPostMotion get() = (sr == "any" || useNpuKnots) && effectivePattern == "rgss4" &&
        get(ZeroKey.VIEW) == "1" && get(ZeroKey.LAG) == "0" &&
        get(ZeroKey.SIGN) == "1" && get(ZeroKey.FLIP) == "auto"
    val usePostMotion get() = canPostMotion && get(ZeroKey.POST_MOTION) == "1"
    val canCache get() = sr != "off" || forcedGeneration
    // Keep the user's stored choice while another engine is selected.
    val pipelinePolicy get() = when {
        fg == "gpu" && get(ZeroKey.PIPELINE_CACHE) == "fg" -> "fg"
        canCache && get(ZeroKey.PIPELINE_CACHE) == "1" -> "1"
        else -> "0"
    }
    val usePipelineCache get() = pipelinePolicy != "0"

    /**
     * The layer can wait for the previous receipt and apply the cap on entry to the next
     * present. That was measured on Grid Lite with forced generation at an explicit 60 only.
     * The layer cannot identify a paired route, so the choice is made here on every write.
     * It is derived, never stored: profiles and [decode] know nothing about it.
     */
    private val deferredCap get() = effectivePattern != "off" && !paired &&
        sr == "lite" && forcedGeneration && get(ZeroKey.CAP) == "60"

    // t78 tested a post-present receipt at 40 fps. Deferring to the next
    // present lost temporal lock here. Keep the 60 fps path independent.
    val supportsLitePacing get() = wantsLayer && sr == "lite" && fg == "neuron" &&
        get(ZeroKey.PATTERN) == "rgss4" && get(ZeroKey.MULTIPLIER) == "3" &&
        get(ZeroKey.CAP) == "40" && get(ZeroKey.LAG) == "0"

    /** Layer wait in microseconds, including the automatic Lite pacing policies. */
    val queueWaitUs get() = when {
        deferredCap || (supportsLitePacing && get(ZeroKey.LITE_PACING) != "0") -> 25000
        paired && effectivePattern != "off" -> get(ZeroKey.WAIT).toInt()
        else -> 0
    }

    fun resolve(hasNpu: Boolean): ZeroSettings = if (usesNpu && !hasNpu) disabled else this

    /** Write only recognized native keys and values, one entry per line. */
    fun encode(taaEpoch: Int? = null): ZeroFiles {
        val pattern = effectivePattern
        val temporal = pattern != "off"
        val grid = if (sr == "hybrid") "off" else sr
        val comp = buildString {
            appendLine("enable=" + if (sr == "off") "0" else "1")
            appendLine("grid=$grid")
            if (useNpuKnots) appendLine("npu_knots=1")
            if (usePostMotion) appendLine("post_motion=1")
            if (usePipelineCache) appendLine("pipeline_cache=$pipelinePolicy")
            appendLine("temporal=" + if (temporal) "1" else "0")
            appendLine("temporal_detail=" + if (temporal) get(ZeroKey.DETAIL) else "0")
            appendLine("auto_skip_taa=" + if (detectTaa) "1" else "0")
            if (taaEpoch != null) appendLine("taa_epoch=$taaEpoch")
            appendLine("npu_sync=" + if (sr == "npu" && !paired) get(ZeroKey.DIRECT_WAIT) else "0")
            if (paired) {
                val schedule = get(ZeroKey.SCHEDULE)
                appendLine("early_fold=" + if (schedule == "normal") "0" else "1")
                if (schedule == "current" || schedule == "parallel") appendLine("same_source=1")
                if (schedule == "parallel") appendLine("async_source=1")
            }
            appendLine("fg_force_mult=" + if (forcedGeneration) get(ZeroKey.MULTIPLIER) else "0")
            for (key in compositorKeys) appendLine(key.id + "=" + get(key))
            if (fg == "neuron" && get(ZeroKey.NEURON_FIT) == "auto") appendLine("neuron_fit=auto")
            appendLine("dump_frames=0")
        }
        val layer = buildString {
            appendLine("arm=" + if (wantsLayer) "1" else "0")
            appendLine("mode=" + if (temporal) "spirv" else "off")
            appendLine("pattern=$pattern")
            if (fg == "off" && pattern == "rgss4" && (sr == "any" || useNpuKnots))
                appendLine("center_on_resize=1")
            if (taaEpoch != null) appendLine("taa_epoch=$taaEpoch")
            appendLine("pace_fps=" + if (wantsLayer) get(ZeroKey.CAP) else "0")
            appendLine("queue_us=$queueWaitUs")
            for (key in layerKeys) appendLine(key.id + "=" + get(key))
            appendLine("log_every=" + if (layerLog) "5" else "0")
            // Keep the measured pacing keys last. Only queue_next=2 enables deferral.
            if (supportsLitePacing && get(ZeroKey.LITE_PACING) == "adaptive") appendLine("queue_feedback=1")
            if (deferredCap) appendLine("queue_next=2")
        }
        return ZeroFiles(comp, layer)
    }

    companion object {
        private val optionalKeys = setOf(ZeroKey.LAYER_LOG.id, ZeroKey.LITE_PACING.id, ZeroKey.NEURON_FIT.id,
            ZeroKey.NPU_KNOTS.id, ZeroKey.PAIRED_KNOTS.id, ZeroKey.POST_MOTION.id, ZeroKey.PIPELINE_CACHE.id)
        val defaults = ZeroSettings(ZeroKey.entries.associateWith { it.initial })
        val disabled = defaults.with(ZeroKey.FG, "off")
        private val compositorKeys = listOf(ZeroKey.FG, ZeroKey.MODE, ZeroKey.WORKERS, ZeroKey.POWER, ZeroKey.VIEW, ZeroKey.SHARP,
                ZeroKey.STRENGTH, ZeroKey.RANGE, ZeroKey.STATIC, ZeroKey.MOTION_LOW, ZeroKey.MOTION_HIGH,
                ZeroKey.CAMERA_LOW, ZeroKey.CAMERA_HIGH, ZeroKey.LAG, ZeroKey.SIGN)
        private val layerKeys = listOf(ZeroKey.FLIP, ZeroKey.GUARD_W, ZeroKey.DEPTH, ZeroKey.DEPTH_STATE,
            ZeroKey.SKIP_UPSCALE, ZeroKey.SKIP_SCALED)

        fun decode(raw: Map<String, String>, legacy: Boolean = false, oldInject: Boolean? = null): ZeroSettings {
            if (!legacy) {
                val keys = raw.keys - optionalKeys
                val expected = defaults.entries().keys - optionalKeys
                val older = expected - ZeroKey.SCHEDULE.id
                require(keys == expected || keys == older ||
                    (keys == older + "early_fold" && raw["early_fold"] in setOf("0", "1"))) {
                    "Unknown or incomplete Zero settings"
                }
            }
            val fields = ZeroKey.entries.associateWith { key ->
                val stored = raw[key.id]
                val value = when {
                    // The short-lived system-only trial did not opt in to Turnip.
                    key == ZeroKey.PIPELINE_CACHE && stored == "system" -> key.initial
                    legacy && key == ZeroKey.SCHEDULE -> key.initial
                    key == ZeroKey.SCHEDULE && raw["early_fold"] == "1" -> "early"
                    legacy && key == ZeroKey.LAYER -> when (oldInject) {
                        true -> "always"
                        false -> "never"
                        null -> "auto"
                    }
                    // The old injector exposed patterns the compositor could never reconstruct.
                    legacy && key == ZeroKey.PATTERN && stored in listOf("halton8", "diag2") -> "off"
                    else -> stored ?: key.initial
                }
                require(value in key.values) { "Unsupported ${key.id} selection" }
                value
            }
            return ZeroSettings(fields)
        }
    }
}

/** The Android writer reuses this sequence across writes and focus changes.
 * A fresh process starts at a random offset to avoid inheriting old PID files. */
internal class ZeroTaaEpoch {
    private var last = kotlin.random.Random.nextInt(Int.MAX_VALUE)
    private var armed = false

    fun select(enabled: Boolean): Int {
        if (enabled && !armed) last = if (last == Int.MAX_VALUE) 1 else last + 1
        armed = enabled
        return if (armed) last else 0
    }
}

internal data class ZeroFiles(val compositor: String, val layer: String)
