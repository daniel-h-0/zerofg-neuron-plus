package com.droiddeck.launcher.session.zero

/** Wire values are shared by the host, Android and the two native readers. */
internal enum class ZeroKey(
    val id: String,
    val initial: String,
    vararg choices: String,
) {
    SR("sr", "off", "off", "hybrid", "lite", "full", "npu"),
    FG("fg", "ui", "ui", "off", "gpu", "neuron"),
    MULTIPLIER("mult", "2", "2", "3", "4"),
    PATTERN("pattern", "off", "off", "rgss4", "grid2x2"),
    LAYER("layer", "auto", "auto", "always", "never"),
    CAP("pace_fps", "0", "0", "30", "40", "45", "48", "50", "55", "60", "72", "90", "120"),
    WAIT("queue_us", "0", "0", "2000", "4000", "8000", "12000", "16000", "25000"),
    VIEW("mode", "1", "1", "2", "3"),
    SHARP("sharp", "0.40", "0", "0.20", "0.30", "0.40", "0.50", "0.60", "0.80", "1.0"),
    STRENGTH("grid_strength", "1.0", "0", "0.25", "0.5", "0.75", "1.0", "1.25"),
    RANGE("sigma_inv", "7.0", "4.0", "5.5", "7.0", "8.5", "10.0"),
    STATIC("static_thresh", "0.008", "0.004", "0.008", "0.012"),
    MOTION_LOW("motion_lo", "0.012", "0.008", "0.012", "0.016"),
    MOTION_HIGH("motion_hi", "0.032", "0.024", "0.032", "0.040"),
    CAMERA_LOW("cam_lo", "0.22", "0.15", "0.22", "0.29"),
    CAMERA_HIGH("cam_hi", "0.38", "0.32", "0.38", "0.44"),
    DETAIL("temporal_detail", "0"),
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
    DEPTH_STATE("require_depth_state", "1");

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

    /** Keep normal and early profiles readable by builds that predate the current-frame path. */
    fun profile(): Map<String, String> = when (val mode = get(ZeroKey.SCHEDULE)) {
        "normal", "early" -> entries() - ZeroKey.SCHEDULE.id + ("early_fold" to if (mode == "early") "1" else "0")
        else -> entries()
    }

    override fun equals(other: Any?): Boolean = other is ZeroSettings && values == other.values
    override fun hashCode() = values.hashCode()

    val sr get() = get(ZeroKey.SR)
    val fg get() = get(ZeroKey.FG)
    val usesNpu get() = sr == "npu" || fg == "neuron"
    val requestsJitter get() = sr != "off" && get(ZeroKey.PATTERN) != "off"
    val wantsLayer get() = when (get(ZeroKey.LAYER)) {
        "always" -> true
        "never" -> false
        else -> requestsJitter || get(ZeroKey.CAP) != "0"
    }
    val forcedGeneration get() = fg == "neuron" || fg == "gpu"
    val paired get() = sr == "npu" && fg == "neuron"

    fun resolve(hasNpu: Boolean): ZeroSettings = if (usesNpu && !hasNpu) disabled else this

    /** Write only recognized native keys and values, one entry per line. */
    fun encode(): ZeroFiles {
        val temporal = wantsLayer && requestsJitter
        val grid = if (sr == "hybrid") "off" else sr
        val pattern = if (temporal) get(ZeroKey.PATTERN) else "off"
        val comp = buildString {
            appendLine("enable=" + if (sr == "off") "0" else "1")
            appendLine("grid=$grid")
            appendLine("temporal=" + if (temporal) "1" else "0")
            appendLine("temporal_detail=" + if (temporal) get(ZeroKey.DETAIL) else "0")
            appendLine("auto_skip_taa=" + if (pattern == "rgss4") get(ZeroKey.DETECT_TAA) else "0")
            appendLine("npu_sync=" + if (sr == "npu" && !paired) get(ZeroKey.DIRECT_WAIT) else "0")
            if (paired) {
                val schedule = get(ZeroKey.SCHEDULE)
                appendLine("early_fold=" + if (schedule == "normal") "0" else "1")
                if (schedule == "current" || schedule == "parallel") appendLine("same_source=1")
                if (schedule == "parallel") appendLine("async_source=1")
            }
            appendLine("fg_force_mult=" + if (forcedGeneration) get(ZeroKey.MULTIPLIER) else "0")
            for (key in compositorKeys) appendLine(key.id + "=" + get(key))
            appendLine("dump_frames=0")
        }
        val layer = buildString {
            appendLine("arm=" + if (wantsLayer) "1" else "0")
            appendLine("mode=" + if (temporal) "spirv" else "off")
            appendLine("pattern=$pattern")
            appendLine("pace_fps=" + if (wantsLayer) get(ZeroKey.CAP) else "0")
            appendLine("queue_us=" + if (temporal && paired) get(ZeroKey.WAIT) else "0")
            for (key in layerKeys) appendLine(key.id + "=" + get(key))
            appendLine("log_every=0")
        }
        return ZeroFiles(comp, layer)
    }

    companion object {
        val defaults = ZeroSettings(ZeroKey.entries.associateWith { it.initial })
        val disabled = defaults.with(ZeroKey.FG, "off")
        private val compositorKeys = listOf(ZeroKey.FG, ZeroKey.MODE, ZeroKey.WORKERS, ZeroKey.POWER, ZeroKey.VIEW, ZeroKey.SHARP,
                ZeroKey.STRENGTH, ZeroKey.RANGE, ZeroKey.STATIC, ZeroKey.MOTION_LOW, ZeroKey.MOTION_HIGH,
                ZeroKey.CAMERA_LOW, ZeroKey.CAMERA_HIGH, ZeroKey.LAG, ZeroKey.SIGN)
        private val layerKeys = listOf(ZeroKey.FLIP, ZeroKey.GUARD_W, ZeroKey.DEPTH, ZeroKey.DEPTH_STATE,
            ZeroKey.SKIP_UPSCALE, ZeroKey.SKIP_SCALED)

        fun decode(raw: Map<String, String>, legacy: Boolean = false, oldInject: Boolean? = null): ZeroSettings {
            if (!legacy) {
                val expected = defaults.entries().keys
                val older = expected - ZeroKey.SCHEDULE.id
                require(raw.keys == expected || raw.keys == older ||
                    (raw.keys == older + "early_fold" && raw["early_fold"] in setOf("0", "1"))) {
                    "Unknown or incomplete Zero settings"
                }
            }
            val fields = ZeroKey.entries.associateWith { key ->
                val stored = raw[key.id]
                val value = when {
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

internal data class ZeroFiles(val compositor: String, val layer: String)
