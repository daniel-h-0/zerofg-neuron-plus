@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package com.droiddeck.launcher.ui

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import com.droiddeck.launcher.session.SessionState
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

private val Ink = Color(0xff10161d)
private val CardBg = Color(0xff1b2630)
private val Mint = Color(0xff7de1c4)
private val Plain = Color(0xffeff6fc)
private val Hint = Color(0xffb9cad9)
private val Amber = Color(0xffffca85)

class ZeroActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent {
            Box(Modifier.fillMaxSize().background(Ink).safeDrawingPadding(), contentAlignment = Alignment.Center) {
                ZeroPanel(true) { finish() }
            }
        }
    }
}

@Composable internal fun ZeroLabEntry(welcome: Boolean = false) {
    var open by remember { mutableStateOf(false) }
    if (welcome) SecondaryButton("Zero Lab", compact = true) { open = true }
    else OutlinedButton(onClick = { open = true }, modifier = Modifier.fillMaxWidth()) {
        Text("Zero Lab   ·   SR / FG / pacing")
    }
    if (open) Dialog(onDismissRequest = { open = false },
        properties = DialogProperties(usePlatformDefaultWidth = false)) {
        Box(Modifier.fillMaxSize().padding(10.dp), contentAlignment = Alignment.Center) {
            ZeroPanel(welcome) { open = false }
        }
    }
}

@Composable private fun Choice(label: String, on: Boolean = false, enabled: Boolean = true, tap: () -> Unit) {
    Surface(onClick = tap, enabled = enabled, shape = RoundedCornerShape(9.dp),
        color = if (on) Mint else CardBg,
        contentColor = if (on) Ink else if (enabled) Plain else Hint.copy(alpha = .45f),
        border = BorderStroke(1.dp, if (on) Mint else Color(0xff364757))) {
        Box(Modifier.heightIn(min = 40.dp).padding(horizontal = 12.dp, vertical = 6.dp),
            contentAlignment = Alignment.Center) {
            Text(label, fontSize = 14.sp, fontWeight = if (on) FontWeight.Bold else FontWeight.Medium)
        }
    }
}

@Composable private fun Note(msg: String, color: Color = Hint) {
    Text(msg, color = color, fontSize = 13.sp, lineHeight = 18.sp)
}

@OptIn(ExperimentalLayoutApi::class)
@Composable private fun Options(content: @Composable FlowRowScope.() -> Unit) {
    FlowRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp),
        verticalArrangement = Arrangement.spacedBy(5.dp), content = content)
}

@Composable private fun Field(name: String, key: String, values: String, s: SettingsMap, change: (SettingsMap) -> Unit) {
    Text(name, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
    Options {
        values.split("|").forEach { item ->
            val v = item.substringBefore("=")
            Choice(item.substringAfter("="), s[key] == v) { change(s + (key to v)) }
        }
    }
}

@Composable private fun ZeroPanel(standalone: Boolean, close: () -> Unit) {
    val ctx = LocalContext.current.applicationContext
    val clipboard = androidx.compose.ui.platform.LocalClipboardManager.current
    val scope = rememberCoroutineScope()
    var tab by rememberSaveable { mutableStateOf(0) }
    var s by remember { mutableStateOf<SettingsMap>(ZeroLab.defaults) }
    var slots by remember { mutableStateOf<Map<String,SettingsMap>>(emptyMap()) }
    var message by remember { mutableStateOf("Preparing controls…") }
    var loadLayer by remember { mutableStateOf(ZeroLab.loadLayer(ctx)) }
    var busy by remember { mutableStateOf(true) }
    var available by remember { mutableStateOf(false) }
    var live by remember { mutableStateOf("") }
    var test by rememberSaveable { mutableStateOf("") }
    var pending by remember { mutableStateOf<String?>(null) }
    val tabs = listOf("Profiles", "ZeroSR", "FG", "Pacing", "Jitter", "Status")

    LaunchedEffect(Unit) {
        runCatching {
            withContext(Dispatchers.IO) {
                ZeroLab.stage(ctx)
                (ZeroLab.read(ctx) ?: ZeroLab.defaults) to
                    listOf("A","B").mapNotNull { k -> ZeroLab.read(ctx,k)?.let { k to it } }.toMap()
            }
        }.onSuccess {
            s = it.first
            slots = it.second
            message = "Global   ·   changes apply on tap"
        }.onFailure { message = it.message ?: "Setup failed" }
        busy = false
        while (true) {
            val result = withContext(Dispatchers.IO) { ZeroLab.capable() to ZeroLab.status(ctx) }
            available = result.first
            live = result.second
            // The separate launcher and the session drawer can both be open.
            if (!busy) {
                val current = withContext(Dispatchers.IO) { runCatching { ZeroLab.read(ctx) }.getOrNull() }
                if (!busy && current != null && s != current) s = current
                loadLayer = ZeroLab.loadLayer(ctx)
            }
            delay(850)
        }
    }
    fun change(next: SettingsMap) {
        if (busy) return
        busy = true
        scope.launch {
            runCatching { withContext(Dispatchers.IO) { ZeroLab.apply(ctx,next) } }
                .onSuccess { s = next; message = "Saved   ·   global" }
                .onFailure { message = it.message ?: "Could not apply" }
            busy = false
        }
    }
    fun save(slot: String) {
        if (busy) return
        busy = true
        scope.launch {
            runCatching { withContext(Dispatchers.IO) { ZeroLab.save(ctx, slot, s) } }
                .onSuccess { slots = slots + (slot to s); message = "Saved profile " + slot }
                .onFailure { message = it.message ?: "Save failed" }
            busy = false
        }
    }
    if (pending != null) AlertDialog(onDismissRequest = { pending = null },
        title = { Text("Replace profile " + pending + "?") },
        confirmButton = { TextButton(onClick = { save(pending!!); pending = null }) { Text("Replace") } },
        dismissButton = { TextButton(onClick = { pending = null }) { Text("Cancel") } })
    val route = when (s["sr"]) {
        "npu" -> "HTP"; "hybrid" -> "Hybrid"; "off" -> "SR off"; else -> "Grid " + s["sr"]
    }
    val fg = when (s["fg"]) {
        "neuron" -> "Neuron+ ×" + s["mult"]; "gpu" -> "GPU ×" + s["mult"]
        "ui" -> "DD controls FG"; else -> "FG off"
    }
    val cap = if (s["pace_fps"] == "0") "No fixed cap" else s["pace_fps"] + " FPS cap"
    val selected = ZeroLab.presets.entries.firstOrNull { it.value == s }?.key ?: "Custom"
    val npu = s["fg"] == "neuron" || s["sr"] == "npu"
    MaterialTheme(colorScheme = darkColorScheme(primary = Mint, surface = Ink, onSurface = Plain)) {
        Surface(Modifier.widthIn(max = 760.dp).fillMaxSize(), color = Ink, contentColor = Plain, shape = RoundedCornerShape(18.dp)) {
            Column(Modifier.padding(horizontal = 16.dp, vertical = 10.dp), verticalArrangement = Arrangement.spacedBy(7.dp)) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Column(Modifier.weight(1f)) {
                        Text("Zero Lab     /     " + selected, color = Mint, fontSize = 18.sp, fontWeight = FontWeight.Bold)
                        Note(route + "   ·   " + fg + "   ·   " + cap, Plain)
                    }
                    Choice("Reset", enabled = !busy) { change(ZeroLab.defaults) }
                    Choice("Done") { close() }
                }
                Row(Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(5.dp)) {
                    tabs.forEachIndexed { i,t -> Choice(t, i == tab) { tab = i } }
                }
                HorizontalDivider(color = Color(0xff30404f))
                key(tab) {
                    Column(Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()),
                        verticalArrangement = Arrangement.spacedBy(8.dp)) {
                        @Composable fun field(title: String,k: String,v: String) = Field(title,k,v,s,::change)
                        val binary = "0=Off|1=On"
                        when (tab) {
                            0 -> {
                                Note(Phone.summary(available), if (available) Mint else Amber)
                                Note("Start with All off. Compare Lite + GPU at ×2, then Paired 60 if the NPU test passes.")
                                Options {
                                    ZeroLab.presets.forEach { (label, cfg) ->
                                        Choice(label, cfg == s, !busy) { change(cfg) }
                                    }
                                }
                                Note("For 60 → 120, use a 720p game, 1080p output and 120 Hz. Disable the other FPS limiters before selecting Paired 60.")
                                Text("Compare two setups", fontWeight = FontWeight.SemiBold)
                                Options {
                                    for (slot in listOf("A","B")) {
                                        Choice("Save " + slot, enabled = !busy) {
                                            if (slot in slots) pending = slot else save(slot)
                                        }
                                        Choice("Load " + slot, slots[slot] == s, !busy && slot in slots) { slots[slot]?.let { change(it) } }
                                    }
                                }
                                Note("Reset returns FG to DroidDeck and disables SR, jitter and layer pacing. All off also suppresses DD frame generation. The layer stays loaded for live changes.")
                                Text("Vulkan layer at session start", fontWeight = FontWeight.SemiBold)
                                Options {
                                    for (enabled in listOf(true,false)) {
                                        Choice(if (enabled) "Load" else "Omit",loadLayer == enabled) {
                                            ZeroLab.setLoadLayer(ctx,enabled)
                                            loadLayer = enabled
                                            message = "Applies next session"
                                        }
                                    }
                                }
                                Note("For a baseline with no game hooks, choose All off and Omit, then restart the session. Re-enable Load before testing jitter or pacing.")
                            }
                            1 -> {
                                field("Reconstruction", "sr","off=Off|hybrid=Hybrid|lite=Grid Lite|full=Grid Full|npu=HTP")
                                Note("Hybrid uses the compositor alone. Grid adds a GPU correction. HTP uses the NPU at 720p or 540p to 1080p. Select a jitter pattern for temporal reconstruction.")
                                field("View","mode","1=Output|2=Split|3=State map")
                                Note("Split shows spatial on the left and temporal on the right when locked.")
                                field("Sharpening","sharp","0|0.20|0.30|0.40|0.50|0.60|0.80|1.0")
                                field("Correction strength","grid_strength","0|0.25|0.5|0.75|1.0|1.25")
                                field("HTP wait","npu_sync","0=Asynchronous|1=Wait up to 12 ms")
                                field("Range weight","sigma_inv","4.0|5.5|7.0|8.5|10.0")
                                field("Static threshold","static_thresh","0.004|0.008|0.012")
                                field("Motion start","motion_lo","0.008|0.012|0.016")
                                field("Motion end","motion_hi","0.024|0.032|0.040")
                                field("Camera start","cam_lo","0.15|0.22|0.29")
                                field("Camera end","cam_hi","0.32|0.38|0.44")
                            }
                            2 -> {
                                field("Generation engine","fg","ui=DroidDeck|off=Off|neuron=Neuron+|gpu=ZeroFG GPU")
                                Note("Neuron+ uses the selected Hexagon worker at 720p or 1080p. Missing its deadline skips generation. DroidDeck hands control back to the regular menu.")
                                field("Requested multiplier","mult","2=×2|3=×3|4=×4")
                                Note("Applies to the two Zero engines. Start at ×2. Higher factors are experimental and need display headroom.")
                                field("Neuron+ mode","neuron_mode","52|60|64|66|68|69|70")
                                field("HVX workers","neuron_workers","1|2|3|4")
                                field("DSP power corner","neuron_corner","1|2|3")
                                Note("Mode 70, four workers and corner 1 match the Pathogenic test. Worker changes reopen the session.")
                            }
                            3 -> {
                                field("Game FPS cap in the Vulkan layer","pace_fps","0=Off|30|40|45|48|50|55|60|72|90|120")
                                Note("For a clean comparison, use one limiter. This setting leaves DroidDeck, Gamescope and in-game limits untouched.")
                                field("Maximum wait for compositor submission","queue_us","0=Off|2000=2 ms|4000=4 ms|8000=8 ms|12000=12 ms|16000=16 ms|25000=25 ms")
                                Note("Requires HTP and a jitter pattern. This is a ceiling. With no fixed cap, the compositor can suggest a rate. Compare 0 and 25 ms at 60 FPS.")
                                if (s["queue_us"] != "0" && (s["sr"] != "npu" || s["pattern"] == "off")) Note("Wait inactive for this setup", Amber)
                            }
                            4 -> {
                                field("SPIR-V pattern","pattern","off=Off|rgss4=RGSS 4|halton8=Halton 8|diag2=Diagonal 2|grid2x2=Grid 2×2")
                                Note("Only active with ZeroSR. Disable jitter for games that already jitter their camera or show unstable text.")
                                field("Phase delay in frames","phase_lag","0|1|2|3")
                                field("Reconstruction sign","sign","1=Positive|-1=Negative")
                                field("Flip Y","flip_y","auto=Auto|0=No|1=Yes")
                                field("Detect existing TAA","auto_skip_taa",binary)
                                field("Skip upscaled passes","auto_skip_upscale",binary)
                                field("Skip scaled passes","auto_skip_scaled",binary)
                                field("Protect constant W","w_guard",binary)
                                field("Require depth attachment","require_depth",binary)
                                field("Require depth state","require_depth_state",binary)
                                Note("Restart the game after changing pipeline filters to rebuild previously compiled pipelines.")
                            }
                            else -> {
                                Note(live,Mint)
                                Note("Counts sample 30 new inputs. Lock means a matched jitter phase. HTP counts usable corrections. Neuron+ time covers the last completed pair. These are not display FPS.")
                                Note(Phone.summary(available), if (available) Mint else Amber)
                                Choice("Copy test report", enabled = !busy) {
                                    clipboard.setText(androidx.compose.ui.text.AnnotatedString(
                                        Phone.report(available, test, live, s, loadLayer)))
                                    message = "Copied hardware, test result, settings and frame counters"
                                }
                                if (standalone) {
                                    Choice(if (busy) "Please wait…" else "Test both NPU workers", enabled = !busy && available) {
                                        busy = true
                                        test = "Checking SR and generation…"
                                        scope.launch {
                                            test = runCatching { withContext(Dispatchers.IO) {
                                                check(SessionState.sessionId == null) { "End the session first." }
                                                ZeroLab.probe(ctx)
                                            } }.getOrElse { it.message ?: "Test failed" }
                                            busy = false
                                        }
                                    }
                                    if (test.isNotBlank()) Note(test, if (test.startsWith("Passed")) Mint else Amber)
                                } else Note("End the session and open Zero Lab from the launcher or the Steam page to test both workers.")
                                Note("Private phone test 02   ·   DroidDeck 0.8.0085   ·   c83d4bc")
                                Note("Settings are shared by all games in DroidDeck Zero. They do not change the regular installation. The NPU must already be running.")
                            }
                        }
                        Spacer(Modifier.height(4.dp))
                    }
                }
                Note(if (busy) "Working…" else if (npu && !available) "Selected NPU route unavailable" else if (!loadLayer) "Layer omitted next session   ·   jitter and cap unavailable" else message,
                    if (message.startsWith("Saved") || message.startsWith("Global")) Hint else Amber)
            }
        }
    }
}
