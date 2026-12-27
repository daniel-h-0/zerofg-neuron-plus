@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package com.droiddeck.launcher.ui

import androidx.compose.material3.Text
import androidx.compose.runtime.*
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp
import com.droiddeck.launcher.session.zero.*
import com.droiddeck.launcher.session.zero.ZeroKey.*
import kotlin.math.roundToInt

private class Editor(
    val state: ZeroUi,
    val settings: ZeroSettings,
    val save: (ZeroSettings) -> Unit,
) {
    @Composable
    fun field(label: String, key: ZeroKey, name: (String) -> String = { it }) {
        Text(label, fontSize = 15.sp, fontWeight = FontWeight.Medium)
        ZeroOptions {
            for (value in key.values) {
                val next = settings.with(key, value)
                val enabled = !state.busy && (!next.usesNpu || state.view.ready)
                ZeroButton(name(value), chosen = settings[key] == value, enabled = enabled) { save(next) }
            }
        }
    }

    @Composable
    fun toggle(label: String, key: ZeroKey) {
        field(label, key) { if (it == "1") "On" else "Off" }
    }
}

@Composable
internal fun ZeroImagePage(ui: ZeroUi, s: ZeroSettings, save: (ZeroSettings) -> Unit) {
    val edit = Editor(ui, s, save)
    var advanced by remember { mutableStateOf(false) }
    ZeroSection("Upscaling") {
        edit.field("Reconstruction", SR) { if (it == "off") "Off" else ZeroSummary.sr(it) }
        if (s.sr == "npu" && s.fg == "off")
            edit.field("NPU model", NPU_KNOTS) { if (it == "1") "ZeroSR" else "Grid" }
        if (s.canPairKnots)
            edit.field("NPU model with Neuron+", PAIRED_KNOTS) { if (it == "1") "ZeroSR (trial)" else "Grid" }
        ZeroNote(when (s.sr) {
            "off" -> "DroidDeck controls the image. Choose Reconstruct to try temporal filtering without a neural correction."
            "npu" -> when {
                s.paired && !s.canPairKnots -> "Grid is active. ZeroSR with Neuron+ needs Normal or Early start timing."
                s.paired && s.useNpuKnots -> "ZeroSR and Neuron+ share the NPU. Changing size loads a new graph. Check correction coverage and pacing in Checks."
                s.useNpuKnots && s.effectivePattern != "off" -> "ZeroSR NPU feeds unsharpened detail to the accumulator. Sharpening applies to the displayed result."
                s.useNpuKnots -> "Zero sharpening still restores detail. For a soft picture try 10% and watch thin lines in motion. Changing size or sharpening loads a new NPU graph. The GPU draws the base image while it loads."
                !s.paired && s[NPU_KNOTS] == "1" -> "Grid is active. Set frame generation to Off to resume ZeroSR NPU."
                else -> "Grid uses dedicated models at 720p or 540p to 1080p. At other sizes the NPU extracts features and the GPU reconstructs the output."
            }
            "hybrid" -> "Reconstruct adds up jittered frames when jitter is active. It skips the neural correction."
            "any" -> if (s.effectivePattern == "off")
                "One GPU model for every upscale ratio. Zero sharpening still restores detail. For a soft picture try 10% and watch thin lines in motion."
            else
                "ZeroSR GPU combines jittered frames. Sharpening applies to the displayed result."
            else -> "Grid uses the GPU at any upscale ratio. Use the panel resolution for output. Full needs more GPU time than Lite."
        })
        if (s.sr != "off") {
            val preset = when {
                s.fg != "off" -> null
                s.effectivePattern == "rgss4" && s.useNpuKnots -> ZeroPreset.TEMPORAL_NPU
                s.effectivePattern == "rgss4" && s.sr == "any" -> ZeroPreset.TEMPORAL_GPU
                s.effectivePattern != "off" -> null
                s.useNpuKnots -> ZeroPreset.SPATIAL_NPU
                s.sr == "any" -> ZeroPreset.SPATIAL_GPU
                else -> null
            }
            edit.field("Sharpening", SHARP) { value ->
                if (s.sr == "any" || s.useNpuKnots) {
                    val percent = (100 * value.toDouble()).roundToInt()
                    if (value == preset?.sharp) "$percent% (default)" else "$percent%"
                } else value
            }
            if (s.sr != "hybrid") edit.field("Correction strength", STRENGTH)
            edit.field("Preview", VIEW) { when (it) {
                "1" -> "Output"
                "2" -> "Split"
                else -> "State map"
            } }
            if (s[VIEW] == "2") ZeroNote("Split shows spatial on the left and temporal on the right while jitter history is in use.")
        }
    }
    if (s.sr == "off") return
    ZeroSection("Temporal reconstruction") {
        edit.field("Jitter pattern", PATTERN) { when (it) {
            "off" -> "Off"
            "rgss4" -> "RGSS 4"
            else -> "Grid 2 × 2"
        } }
        ZeroNote("The Vulkan layer shifts sampling by a fraction of a pixel each frame. Disable jitter if menus move or text softens.")
        if (s.canPostMotion) {
            edit.toggle("Motion detail (trial)", POST_MOTION)
            ZeroNote("Uses four jittered frames to recover thin moving detail and keep text steady. Adds GPU work and may soften games that already filter the image.")
        } else if (s[POST_MOTION] == "1") {
            ZeroNote("Motion detail is paused. It needs ZeroSR, RGSS 4, Output preview and the default jitter direction and delay.")
        }
        if (s.requestsJitter) {
            if (s[PATTERN] == "rgss4") edit.toggle("Pause jitter if the game already uses TAA", DETECT_TAA)
        }
    }
    val npuWait = s.sr == "npu" && !s.paired
    if (npuWait || s.requestsJitter) ZeroSection("Advanced image controls") {
        ZeroButton(if (advanced) "Hide tuning" else "Show tuning") { advanced = !advanced }
        if (advanced) {
            if (npuWait) {
                edit.field("NPU completion", DIRECT_WAIT) { if (it == "0") "Asynchronous" else "Wait up to 12 ms" }
                ZeroNote("Waiting can cause missed frames. With Neuron+, use Frames → Processor options to set the timing.")
            }
            if (s.requestsJitter) {
                edit.field("Phase delay in frames", LAG)
                edit.field("Offset direction", SIGN) { if (it == "1") "Positive" else "Negative" }
                edit.field("Vertical flip", FLIP) { when (it) {
                    "auto" -> "Auto"
                    "1" -> "Yes"
                    else -> "No"
                } }
                ZeroNote("The following checks keep jitter away from menus and scaled passes. Change one at a time.")
                edit.toggle("Skip upscaled passes", SKIP_UPSCALE)
                edit.toggle("Skip scaled passes", SKIP_SCALED)
                edit.toggle("Clip-space W check", GUARD_W)
                edit.toggle("Require a depth attachment", DEPTH)
            }
        }
    }
}

@Composable
internal fun ZeroFramesPage(ui: ZeroUi, s: ZeroSettings, save: (ZeroSettings) -> Unit) {
    val edit = Editor(ui, s, save)
    var tune by remember { mutableStateOf(false) }
    ZeroSection("Frame generation") {
        edit.field("Engine", FG) { if (it == "off") "Off" else ZeroSummary.fg(it) }
        if (s.fg == "neuron") {
            ZeroNote("Neuron+ uses 1280×720 or 1920×1080 RGBA8 directly. A missed pair leaves only the real frame.")
            edit.field("Other output sizes", NEURON_FIT) { if (it == "auto") "Fit to NPU" else "Real frames only" }
            if (s[NEURON_FIT] == "auto") {
                ZeroNote("Experimental. The GPU pads or scales a copy for the NPU and returns generated frames at the original size. Scaling can soften detail. Presets reset this option.")
            } else if (s.paired) {
                ZeroNote("At other output sizes, NPU upscaling can still run on real frames. Choose Fit to NPU to try generation and paired timing.")
            }
        } else if (s.fg == "ui") {
            ZeroNote("The regular DroidDeck menu chooses the engine and multiplier.")
            if (s.sr == "npu") {
                ZeroNote("DroidDeck’s NPU frame generation can skip SR detail. For NPU SR, choose Off, ZeroFG GPU or Neuron+ here.")
            }
        }
        if (s.forcedGeneration) {
            edit.field("Multiplier", MULTIPLIER) { "×$it" }
            ZeroNote("Start at ×2. Higher factors need more display headroom and are experimental.")
        }
        if (s.fg == "neuron") {
            ZeroButton(if (tune) "Hide processor options" else "Processor options") { tune = !tune }
            if (tune) {
                if (s.paired) {
                    edit.field("NPU frame timing", SCHEDULE) {
                        when (it) {
                            "normal" -> "Normal"
                            "early" -> "Early start"
                            "current" -> "Current frame"
                            else -> "Parallel"
                        }
                    }
                    ZeroNote(when (s[SCHEDULE]) {
                        "normal" -> "Buffers one source frame so the upscaler has time to finish."
                        "early" -> "Starts upscaling sooner and keeps the one-frame buffer. Compare pacing in Checks."
                        "current" -> "Experimental. Skips the one-frame buffer. If the input and worker take more than 6.2 ms, the frame gets no correction. Compare coverage in Checks."
                        else -> "Experimental. Overlaps work within the same 6.2 ms limit as Current frame. Uses Current frame if the driver lacks support. Check Parallel and correction counts in Checks."
                    })
                }
                edit.field("Motion mode", MODE)
                edit.field("HVX workers", WORKERS)
                edit.field("DSP power setting", POWER)
                ZeroNote("Start with mode 70, four workers and power setting 1. Changing these restarts the worker.")
            }
        }
    }
    ZeroSection("Frame pacing") {
        if (s.canCache) {
            edit.field("Reuse compiled GPU pipelines", PIPELINE_CACHE) { when (it) {
                "1" -> "All effects"
                "fg" -> "ZeroFG GPU only"
                else -> "Off"
            } }
            ZeroNote(when {
                s[PIPELINE_CACHE] == "fg" && s.fg != "gpu" -> "Select ZeroFG GPU to use this setting."
                s[PIPELINE_CACHE] == "fg" -> "Experimental. Keeps separate ZeroFG caches for the tested Adreno 740 system and Turnip drivers. Leaves upscaling alone."
                else -> "All effects shares one cache between upscaling and frame generation. A normal renderer close saves it for later launches."
            })
        }
        edit.field("Vulkan layer", LAYER) { when (it) {
            "auto" -> "As needed"
            "always" -> "Preload"
            else -> "Omit"
        } }
        ZeroNote("As needed loads the layer at launch for jitter or a frame cap. Preload allows live changes. Omit keeps the layer out of the next game.")
        if (s[LAYER] != "never") {
            edit.field("Source frame cap", CAP) { if (it == "0") "Off" else it }
            ZeroNote("Other frame limiters keep their own settings. Use one limiter for a clean comparison.")
            if (s.supportsLitePacing) {
                edit.field("Frame pacing at 40 fps (experimental)", LITE_PACING, ZeroSummary::litePacing)
                ZeroNote("Fixed and Adaptive wait up to 25 ms for compositor submission. At 720p to 1080p, Adaptive can add up to 1.25 ms between source frames when the GPU falls behind. This can reduce source fps.")
            }
            if (s.paired && s.requestsJitter) {
                edit.field("Max wait for compositor submission", WAIT) {
                    if (it == "0") "Off" else "${it.toInt() / 1000} ms"
                }
                ZeroNote("This limits queue depth on the paired path. With the cap off, the compositor can suggest a pace.")
            }
            edit.toggle("Log layer counters from the next game start", LAYER_LOG)
        }
        if (!s.supportsLitePacing && s[LITE_PACING] != "0") {
            ZeroNote("${ZeroSummary.litePacing(s[LITE_PACING])} pacing is paused. It resumes with the Vulkan layer, Grid Lite, RGSS4, zero phase lag, Neuron+ ×3 and a 40 fps cap.")
            ZeroButton("Clear saved pacing", enabled = !ui.busy && (!s.usesNpu || ui.view.ready)) {
                save(s.with(LITE_PACING, "0"))
            }
        }
    }
}
