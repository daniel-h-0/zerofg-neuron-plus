package com.droiddeck.launcher.session.zero

/** A preset resets engine tuning. The user's choices to omit, preload or log the layer survive. */
internal enum class ZeroPreset(
    val sr: String,
    val fg: String,
    private val cap: String = "0",
    private val wait: String = "0",
    private val mult: String = "2",
    private val temporal: Boolean = sr != "off",
    val sharp: String = ZeroKey.SHARP.initial,
    private val knots: Boolean = false,
) {
    STOCK("off", "ui"),
    OFF("off", "off"),
    AUTO("npu", "neuron", wait = "25000"),
    PAIRED_60("npu", "neuron", "60", "25000"),
    PAIRED_40("npu", "neuron", "40"),
    PAIRED_30("npu", "neuron", "30"),
    LIGHT("hybrid", "neuron"),
    LITE_NEURON("lite", "neuron"),
    GPU("lite", "gpu"),
    NPU_GPU("npu", "gpu"),
    SPATIAL_GPU("any", "off", temporal = false, sharp = "0"),
    SPATIAL_NPU("npu", "off", temporal = false, sharp = "0", knots = true),
    TEMPORAL_GPU("any", "off"),
    TEMPORAL_NPU("npu", "off", knots = true),
    NPU_UPSCALE("npu", "off"),
    GPU_UPSCALE("lite", "off", temporal = false),
    NEURON_ONLY("off", "neuron"),
    UNCAPPED("npu", "neuron"),
    GPU_ONLY("off", "gpu"),
    LITE_120("lite", "neuron", "30", mult = "4"),
    PAIRED_120("npu", "neuron", "30", mult = "4");

    val usesNpu get() = sr == "npu" || fg == "neuron"

    fun settings(previous: ZeroSettings = ZeroSettings.defaults): ZeroSettings {
        if (this == STOCK) return ZeroSettings.defaults
        if (this == OFF) return ZeroSettings.disabled
        return ZeroSettings.defaults
            .with(ZeroKey.SR, sr).with(ZeroKey.FG, fg)
            .with(ZeroKey.MULTIPLIER, mult)
            .with(ZeroKey.SHARP, sharp)
            .with(ZeroKey.NPU_KNOTS, if (knots) "1" else "0")
            .with(ZeroKey.PATTERN, if (temporal) "rgss4" else "off")
            .with(ZeroKey.CAP, cap).with(ZeroKey.WAIT, wait)
            .with(ZeroKey.LAYER, previous[ZeroKey.LAYER])
            .with(ZeroKey.LAYER_LOG, previous[ZeroKey.LAYER_LOG])
    }
}
