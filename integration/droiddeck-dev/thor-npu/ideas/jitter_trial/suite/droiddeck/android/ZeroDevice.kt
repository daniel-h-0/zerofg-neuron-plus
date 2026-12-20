package com.droiddeck.launcher.session.zero

import android.os.Build
import com.droiddeck.launcher.gpu.SocNames
import com.droiddeck.launcher.session.UpscaleComponent

/** Match a compiled graph to a SoC. A GPU brand or DSP generation alone is insufficient. */
internal object ZeroDevice {
    private val soc = runCatching { SocNames.normalizedModel(SocNames.model()) }.getOrDefault("")
    val chip = Regex("""(?:SM|QCS)\d{4}""").find(soc)?.value ?: "unidentified"
    val gpuChecks = ZeroProbe.gpuSupported(Build.VERSION.SDK_INT)
    val target = when {
        Build.VERSION.SDK_INT < 33 -> null
        chip == "SM8850" && ZeroAssets.hashes.keys.any { it.startsWith("v81/") } -> "v81"
        UpscaleComponent.packArch(soc, "") == "v73" -> "v73"
        else -> null
    }

    fun available(): Boolean = target != null && runCatching {
        UpscaleComponent.npuArch() == target
    }.getOrDefault(false)

    fun summary(ready: Boolean) = when {
        target == null -> "$chip · GPU profiles available. No NPU package for this device."
        !ready -> "$chip · Hexagon $target is unavailable. Try a GPU profile."
        target == "v81" -> "$chip · experimental v81. Check the NPU before using a paired profile."
        else -> "$chip · Hexagon v73 detected. Test each NPU worker or run the pair."
    }
}
