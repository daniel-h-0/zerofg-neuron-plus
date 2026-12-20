package com.droiddeck.launcher.ui

import android.content.ClipData
import android.content.ClipboardManager
import android.os.Build
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.DialogProperties
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.droiddeck.launcher.session.SessionState
import com.droiddeck.launcher.session.zero.*
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

@Composable
internal fun ZeroSessionEngine(): String? {
    val engine by ZeroController.sessionEngine.collectAsState()
    return engine?.takeIf {
        SessionState.running && !SessionState.stopRequested && SessionState.sessionId == it.first
    }?.second
}

// The Steam page owns the whole pane. Replace its animated content and preview
// together so opening Zero doesn't allocate another Android rendering surface.
@Composable
internal fun ZeroSteamPane(home: @Composable (open: () -> Unit) -> Unit) {
    var open by remember { mutableStateOf(false) }
    if (!open) {
        home { open = true }
        return
    }
    BackHandler { open = false }
    Box(Modifier.fillMaxSize().safeDrawingPadding().padding(8.dp), contentAlignment = Alignment.Center) {
        ZeroPanel { open = false }
    }
}

@Composable
internal fun ZeroLabEntry(compact: Boolean = false, engine: String? = null) {
    var open by remember { mutableStateOf(false) }
    val show = { open = true }
    if (compact) SecondaryButton("Zero Lab", compact = true, onClick = show)
    else Column(Modifier.fillMaxWidth()) {
        OutlinedButton(onClick = show, modifier = Modifier.fillMaxWidth().controllerConfirm(onClick = show)) {
            Text("Zero Lab · upscaling and frame generation")
        }
        if (engine != null) Text(
            "Zero Lab · $engine. To use the engine below, choose DroidDeck in Zero Lab → Frames.",
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
    if (open) {
        // A session drawer can live inside Android's secondary-display Presentation.
        // Use the host window for that display and its controller routing.
        GlideDialog(onDismissRequest = { open = false },
            properties = DialogProperties(usePlatformDefaultWidth = false, decorFitsSystemWindows = false)) {
            Box(Modifier.fillMaxSize().safeDrawingPadding().padding(8.dp), contentAlignment = Alignment.Center) {
                ZeroPanel { open = false }
            }
        }
    }
}

internal enum class ZeroPage(val label: String) {
    PROFILES("Profiles"), IMAGE("Image"), FRAMES("Frames"), CHECKS("Checks")
}

internal data class ZeroUi(
    val view: ZeroView,
    val live: ZeroLive,
    val hardware: String,
    val drivers: List<ZeroDriver>,
    val driver: ZeroDriver?,
    val results: Map<ZeroProbe, ZeroResult>,
    val busy: Boolean,
    val testing: ZeroProbe?,
    val message: String?,
    val gpuChecks: Boolean,
)

internal sealed interface ZeroAction {
    data class Save(val target: ZeroTarget, val settings: ZeroSettings?, val replace: Boolean = false) : ZeroAction
    data class Check(val probe: ZeroProbe) : ZeroAction
    data class Driver(val driver: ZeroDriver) : ZeroAction
    data object Measure : ZeroAction
    data object CancelSample : ZeroAction
    data object ClearSamples : ZeroAction
    data object ClearChecks : ZeroAction
    data object Copy : ZeroAction
}

// The launcher and both drawers share completed checks on the main thread.
private var checks by mutableStateOf(ZeroHistory())

@Composable
internal fun ZeroPanel(close: () -> Unit) {
    val context = LocalContext.current.applicationContext
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    val scope = rememberCoroutineScope()
    var view by remember { mutableStateOf<ZeroView?>(null) }
    var live by remember { mutableStateOf(ZeroLive()) }
    val results = checks.results
    var testing by remember { mutableStateOf<ZeroProbe?>(null) }
    var drivers by remember { mutableStateOf(emptyList<ZeroDriver>()) }
    val driver = checks.driver
    var saving by remember { mutableStateOf(false) }
    var message by remember { mutableStateOf<String?>(null) }
    var serial by remember { mutableIntStateOf(0) }
    var epoch by remember { mutableIntStateOf(0) }
    var failed by remember { mutableStateOf(false) }

    fun show(text: String) {
        serial++
        message = text
    }

    LaunchedEffect(serial) {
        if (message != null) {
            delay(4200)
            message = null
        }
    }
    LaunchedEffect(epoch, lifecycle) {
        var rounds = 0
        while (true) {
            if (!lifecycle.currentState.isAtLeast(Lifecycle.State.STARTED) || saving) {
                delay(500)
                continue
            }
            val stamp = serial
            try {
                val (current, activity, choices) = withContext(Dispatchers.IO) {
                    val current = ZeroController.view(context)
                    val choices = if (current.issue == null && rounds % 12 == 0 && !current.snapshot.session.running) {
                        ZeroChecks.drivers(context)
                    } else null
                    Triple(current, if (current.paused || current.issue != null) ZeroLive() else ZeroController.live(context), choices)
                }
                if (!saving && stamp == serial) {
                    if (view?.snapshot?.session != current.snapshot.session) message = null
                    view = current
                    live = activity
                    if (choices != null) {
                        drivers = choices
                        if (checks.driver !in choices) checks = checks.select(choices.firstOrNull())
                    }
                    failed = false
                    rounds++
                }
            } catch (e: CancellationException) {
                throw e
            } catch (_: ZeroConflict) {
                // A new title started between the two reads. Pick it up on the next poll.
            } catch (_: Exception) {
                failed = true
                break
            }
            delay(if (view?.snapshot?.session?.running == true) 650 else 1200)
        }
    }
    val current = view.takeUnless { failed }
    val ui = current?.let {
        ZeroUi(it, live, ZeroDevice.summary(it.ready), drivers, driver,
            results, saving || testing != null, testing, message, ZeroDevice.gpuChecks)
    }
    val retry: (() -> Unit)? = if (failed) ({ failed = false; epoch++ }) else null
    ZeroControls(ui, close, retry = retry) { action ->
        if (current != null && !saving && testing == null) when (action) {
            is ZeroAction.Driver -> {
                checks = checks.select(action.driver)
            }
            is ZeroAction.Check -> {
                testing = action.probe
                val tested = driver.takeIf { action.probe == ZeroProbe.TURNIP }
                scope.launch {
                    try {
                        val answer = ZeroChecks.run(context, action.probe, tested)
                        checks = checks.record(answer.copy(driver = tested))
                    } finally {
                        testing = null
                    }
                }
            }
            is ZeroAction.Save -> {
                saving = true
                scope.launch {
                    try {
                        val next = withContext(Dispatchers.IO) {
                            ZeroController.apply(context, current.snapshot, action.target, action.settings, action.replace)
                        }
                        view = next
                        val title = next.snapshot.session.scope
                        val notice = when {
                            action.target == ZeroTarget.A || action.target == ZeroTarget.B ->
                                "Saved comparison ${action.target.name}"
                            action.target == ZeroTarget.GENERAL && next.snapshot.hasOverride ->
                                "General settings saved. This game still uses its own settings."
                            action.settings == null -> "Following general settings"
                            action.target == ZeroTarget.TITLE -> if (title?.desktop == true)
                                "Saved for the desktop" else "Saved for this game"
                            else -> "General settings saved"
                        }
                        show(notice)
                    } catch (e: CancellationException) {
                        throw e
                    } catch (_: ZeroConflict) {
                        show("Game or settings changed. Review the current selection and try again.")
                        epoch++
                    } catch (_: Exception) {
                        show("Could not apply. Check the runtime and device access.")
                        epoch++
                    } finally {
                        saving = false
                    }
                }
            }
            ZeroAction.Measure -> {
                saving = true
                scope.launch {
                    try {
                        val started = withContext(Dispatchers.IO) {
                            ZeroController.measure(context, current.snapshot)
                        }
                        if (started) show("Close the menu and play. Check the results in 20 seconds.")
                        else show("Could not start. Check the active game and profile.")
                    } catch (e: CancellationException) {
                        throw e
                    } catch (_: Exception) {
                        show("Could not read the active settings.")
                    } finally {
                        saving = false
                        epoch++
                    }
                }
            }
            ZeroAction.CancelSample -> {
                ZeroRecorder.stop()
                epoch++
            }
            ZeroAction.ClearSamples -> {
                ZeroRecorder.stop(clear = true)
                epoch++
            }
            ZeroAction.ClearChecks -> checks = ZeroHistory(checks.driver)
            ZeroAction.Copy -> {
                val s = current.snapshot
                val report = ZeroSummary.report(ZeroPlatform.name, Build.VERSION.SDK_INT, ZeroDevice.chip,
                    ZeroDevice.target, current.ready, s.selection(s.active), live, results, current.paused,
                    current.samples.recent, s.session.running,
                    if (s.active in s.unreadable) ZeroNotice.PROFILE_ERROR else current.notice)
                val ok = runCatching {
                    context.getSystemService(ClipboardManager::class.java)!!
                        .setPrimaryClip(ClipData.newPlainText("Zero results", report))
                }.isSuccess
                show(if (ok) "Copied the test report" else "Clipboard unavailable")
            }
        }
    }
}
