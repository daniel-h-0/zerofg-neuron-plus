package com.droiddeck.launcher.ui

import android.os.Build
import com.droiddeck.launcher.gpu.SocNames
import com.droiddeck.launcher.session.UpscaleComponent

/** Choose a fixed payload for this process. Never infer the DSP from the GPU name. */
internal object Phone {
    private val soc = runCatching { SocNames.normalizedModel(SocNames.model()) }.getOrDefault("")
    private val chip = Regex("""(?:SM|QCS)\d{4}""").find(soc)?.value ?: "unidentified"
    private val target = when {
        Build.VERSION.SDK_INT < 33 -> null
        soc.startsWith("SM8850") -> "v81"
        UpscaleComponent.packArch(soc, "") == "v73" -> "v73"
        else -> null
    }

    fun available(): Boolean = target != null && runCatching {
        UpscaleComponent.npuArch() == target
    }.getOrDefault(false)

    fun summary(ready: Boolean) = when {
        !ready -> "$chip · use Lite + GPU. No matching NPU access detected."
        target == "v81" -> "$chip · experimental Hexagon v81. Run the test under Status before using Paired 60."
        else -> "$chip · Hexagon v73. Run the test under Status before using Paired 60."
    }

    // Both targets use the same private paths after verifying each asset.
    fun destination(name: String): String? = when {
        name.startsWith("v81/workers/") -> if (target == "v81") name.removePrefix("v81/") else null
        name.startsWith("workers/") -> if (target == "v73") name else null
        else -> name
    }

    fun verdict(code: Int, lines: List<String>): String {
        val htp = lines.any { it.startsWith("HTP ready ") }
        val layout = "residual_layout_verified=2073600" in lines
        val counts = lines.firstOrNull { it.matches(Regex("""local calls=\d+ reloads=\d+ losses=\d+""")) }
        val pass = code == 0 && "PASS pairs=6" in lines && htp && layout
        val step = when {
            pass -> "Passed · 720p → 1080p · 6 paired outputs"
            !layout -> "Failed · SR startup or residual layout · exit $code"
            !htp -> "Failed · SR completion · exit $code"
            lines.any { it.contains("HVX handshake") } -> "Failed · Neuron+ startup · exit $code"
            lines.any { it.contains("HVX generation") } -> "Failed · Neuron+ generation · exit $code"
            else -> "Failed · paired output · exit $code"
        }
        return listOfNotNull(step, counts).joinToString("\n")
    }

    fun report(ready: Boolean, test: String, live: String, settings: SettingsMap, inject: Boolean): String {
        val safe = if (test.isEmpty()) "untested" else if (test.startsWith("Passed ·") ||
            test.startsWith("Failed ·")) test else "no completed test"
        val keys = listOf("sr","fg","mult","neuron_mode","pattern","pace_fps","queue_us")
        return listOf(
            "DroidDeck Zero 02 · Android API " + Build.VERSION.SDK_INT,
            "SoC $chip · target " + (target ?: "GPU") + " · matching FastRPC $ready",
            "Fixture · $safe",
            "Layer requested $inject · " + keys.joinToString(" ") { it + "=" + settings[it] },
            "Current frame counters · $live"
        ).joinToString("\n")
    }
}
