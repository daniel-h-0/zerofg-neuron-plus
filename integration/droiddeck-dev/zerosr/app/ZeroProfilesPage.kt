@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package com.droiddeck.launcher.ui

import androidx.compose.foundation.layout.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.droiddeck.launcher.session.zero.*

@Composable
internal fun ZeroProfilesPage(
    ui: ZeroUi, settings: ZeroSettings, readable: Boolean, save: (ZeroSettings) -> Unit,
    saveSlot: (ZeroTarget) -> Unit, navigate: (ZeroPage) -> Unit,
) {
    val ready = ui.view.ready
    val snapshot = ui.view.snapshot
    val running = snapshot.session.running
    var more by remember { mutableStateOf(false) }

    @Composable fun profile(preset: ZeroPreset, label: String) {
        val values = preset.settings(settings)
        val enabled = !ui.busy && (!preset.usesNpu || ready)
        ZeroButton(label, chosen = readable && values.same(settings), enabled = enabled) { save(values) }
    }

    ZeroSection(if (running) "Live settings" else "Quick settings") {
        if (running) {
            if (readable) ZeroNote("Changes apply on selection. A newly enabled Vulkan layer needs a game restart.")
            val rates = ui.live.output
            if (rates != null) ZeroNote("${rates.sourceRate} groups/s · ${rates.outputRate} submitted fps · compositor", true)
        } else {
            Row(verticalAlignment = androidx.compose.ui.Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                Box(Modifier.weight(1f)) { ZeroNote(ui.hardware) }
                ZeroButton("Test device", enabled = !ui.busy) { navigate(ZeroPage.CHECKS) }
            }
        }
        ZeroOptions {
            profile(ZeroPreset.STOCK, "DroidDeck")
            profile(ZeroPreset.OFF, "Zero off")
            profile(ZeroPreset.GPU, "Lite + GPU")
            if (ready) profile(ZeroPreset.AUTO, "NPU pair")
        }
        ZeroNote("DroidDeck uses your usual settings. Zero off also disables frame generation.")
    }
    ZeroSection("Upscaling only") {
        ZeroOptions {
            profile(ZeroPreset.SPATIAL_GPU, "ZeroSR GPU")
            if (ready || settings.useNpuKnots) profile(ZeroPreset.SPATIAL_NPU, "ZeroSR NPU")
        }
        ZeroNote("Start with ZeroSR GPU for low latency or changing render sizes. Set the render size below the output. Both profiles leave jitter off.")
        if (ready || settings.useNpuKnots)
            ZeroNote("Try ZeroSR NPU for finer detail at a steady size. It buffers one frame, about 17 ms at 60 fps. Check correction coverage under Checks.")
        if (settings[ZeroKey.LAYER] == "never") {
            ZeroNote("To try jitter, set Frames → Vulkan layer to As needed and restart the game.")
        } else {
            ZeroOptions {
                profile(ZeroPreset.TEMPORAL_GPU, "GPU + jitter")
                if (ready || settings.useNpuKnots) profile(ZeroPreset.TEMPORAL_NPU, "NPU + jitter")
            }
            ZeroNote("Try jitter if thin edges shimmer in motion. Check temporal lock under Checks. Return to the plain profile if text trails or the game already smooths edges.")
        }
    }
    if (ready || settings.usesNpu) ZeroSection("NPU upscaling and generation") {
        ZeroOptions {
            profile(ZeroPreset.PAIRED_60, "60 → 120")
            profile(ZeroPreset.PAIRED_40, "40 → 80")
            profile(ZeroPreset.PAIRED_30, "30 → 60")
            profile(ZeroPreset.PAIRED_120, "30 → 120")
            profile(ZeroPreset.UNCAPPED, "Uncapped")
        }
        ZeroNote("Choose a render percentage the game can sustain. For Neuron+ outside 720p or 1080p, try Fit to NPU under Frames.")
        ZeroNote("Targets include generated frames. Normal timing buffers one source frame. If generation misses, DroidDeck can still submit the real frame.")
    }
    if (settings.same(ZeroPreset.PAIRED_120.settings(settings)) ||
        settings.same(ZeroPreset.LITE_120.settings(settings))) {
        ZeroNote(if (settings.wantsLayer)
            "Target 120 Hz with Neuron+ ×4. Match the game's resolution to the render size. Under Checks, confirm 30 real fps, correction coverage and temporal lock."
        else "For the 30 fps cap and jitter, choose Frames → Vulkan layer → As needed and restart the game.")
    }
    ZeroSection("Other profiles") {
        ZeroOptions {
            profile(ZeroPreset.GPU_UPSCALE, "Grid Lite only")
            profile(ZeroPreset.GPU_ONLY, "ZeroFG GPU only")
            if (ready) {
                profile(ZeroPreset.NPU_UPSCALE, "NPU Grid + jitter")
                profile(ZeroPreset.NEURON_ONLY, "Neuron+ only")
                profile(ZeroPreset.LITE_120, "Lite + N+ 30 → 120")
                ZeroButton(if (more) "Fewer pairs" else "More pairs") { more = !more }
                if (more) {
                    profile(ZeroPreset.LIGHT, "Reconstruct + N+")
                    profile(ZeroPreset.LITE_NEURON, "Lite + N+")
                    profile(ZeroPreset.NPU_GPU, "NPU SR + GPU")
                }
            }
        }
        ZeroNote("Use Grid Lite only to compare the earlier GPU model. Change jitter under Image.")
    }
    ZeroSection("Compare A and B") {
        ZeroNote("Save the current choices, then switch between them. These slots are shared across games.")
        for (slot in listOf(ZeroTarget.A, ZeroTarget.B)) key(slot) {
            val value = snapshot.saved[slot]
            val text = when {
                slot in snapshot.unreadable -> "Cannot read saved setup"
                value == null -> "Empty"
                else -> ZeroSummary.selection(value)
            }
            Text("${slot.name}   $text", fontWeight = FontWeight.Medium, fontSize = 15.sp)
            Row(horizontalArrangement = Arrangement.spacedBy(7.dp)) {
                ZeroButton("Save ${slot.name}", Modifier.weight(1f), enabled = !ui.busy && readable) {
                    saveSlot(slot)
                }
                ZeroButton("Apply ${slot.name}", Modifier.weight(1f), chosen = readable && value == settings,
                    enabled = !ui.busy && value != null && (!value.usesNpu || ready)) {
                    value?.let(save)
                }
            }
        }
    }
}
