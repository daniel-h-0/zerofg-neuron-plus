@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package com.droiddeck.launcher.ui

import androidx.compose.material3.*
import androidx.compose.runtime.Composable
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp
import com.droiddeck.launcher.session.zero.*

@Composable
internal fun ZeroChecksPage(ui: ZeroUi, send: (ZeroAction) -> Unit) {
    val snapshot = ui.view.snapshot
    val active = snapshot.selection(snapshot.active)
    val running = snapshot.session.running || ui.live.hasFrames
    val live: @Composable () -> Unit = {
        ZeroSection("Compositor activity") {
            val label = if (ui.view.paused) "Paused" else "Saved profile"
            if (snapshot.active in snapshot.unreadable) ZeroNote("Saved profile unavailable")
            else ZeroNote("$label · ${ZeroSummary.selection(active)}")
            if (ui.view.paused) {
                ZeroNote("Waiting for DroidDeck to confirm an active game.")
            } else if (ui.live.hasFrames) {
                for (line in ZeroSummary.lines(ui.live)) Text(line, fontSize = 15.sp, lineHeight = 20.sp)
                if (ui.live.output != null)
                    ZeroNote("Submitted fps counts frames in complete groups. Each group includes one real frame and any extras. The screen can skip or repeat frames.")
                if (ui.live.sr?.temporal == true) ZeroNote("Jitter history counts consecutive offsets. It cannot confirm which image reached the screen.")
            } else if (snapshot.session.running) {
                ZeroNote("No recent Zero samples. Check the game's output size and the selected profile.")
            } else {
                ZeroNote("Open this panel during play to see corrections, jitter and generated frames.")
            }
            if (!ui.view.paused && active.wantsLayer && snapshot.session.running) {
                ZeroSummary.note(ui.live, active.requestsJitter)?.let { ZeroNote(it) }
            }
        }
    }
    @Composable fun check(probe: ZeroProbe, label: String, available: Boolean) {
        val result = ui.results[probe]
        val testing = ui.testing == probe
        ZeroButton(if (testing) "Checking ${probe.title}…" else label, enabled = available && !running && !ui.busy) {
            send(ZeroAction.Check(probe))
        }
        if (result != null && !testing) {
            Text(ZeroSummary.verdict(result), fontSize = 14.sp, lineHeight = 20.sp,
                color = if (result.passed) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.error)
        }
    }
    if (running) live()
    val samples = ui.view.samples
    if (running || samples.recent.isNotEmpty() || samples.note != null || samples.progress != null) {
        ZeroSection("Gameplay samples") {
            if (samples.progress != null) {
                ZeroNote(samples.progress, emphasis = true)
                ZeroButton("Cancel sample", enabled = !ui.busy) { send(ZeroAction.CancelSample) }
            } else if (snapshot.session.running) {
                ZeroNote("Close the menu and play. Measurement starts after 5 seconds and lasts 15 seconds. Reopen Checks to compare the last two runs.")
                val observable = ui.live.hasFrames || active.wantsLayer || active.forcedGeneration || active.sr != "off"
                val allowed = !ui.busy && observable && ui.view.canMeasure
                ZeroButton("Measure 15 seconds", enabled = allowed) { send(ZeroAction.Measure) }
                if (!allowed && !ui.busy) ZeroNote("Start a game with an active Zero profile to measure it.")
            }
            samples.note?.let { ZeroNote(it) }
            for ((index, sample) in samples.recent.withIndex()) {
                val label = if (index == 0) "Latest" else "Previous"
                ZeroNote("$label · ${ZeroSummary.selection(sample.settings)}", emphasis = true)
                for (line in sample.lines) Text(line, fontSize = 15.sp, lineHeight = 20.sp)
            }
            if (samples.recent.isNotEmpty()) {
                ZeroNote("Each counter uses its own intervals, so frame totals can differ. The display can skip or repeat submitted frames.")
                if (samples.progress == null)
                    ZeroButton("Clear samples", enabled = !ui.busy) { send(ZeroAction.ClearSamples) }
            }
        }
    }
    ZeroSection("Device checks") {
        ZeroNote(ui.hardware)
        if (!ui.gpuChecks) {
            ZeroNote(ZeroProbe.GPU_REQUIREMENT)
        } else if (running) {
            ZeroNote("End the session to run the independent checks.")
        } else {
            ZeroNote("These checks use a moving pattern at fixed test sizes. Run them with the game closed.")
        }
        if (ui.gpuChecks && ui.drivers.isNotEmpty()) {
            Text("Turnip for this test", fontWeight = FontWeight.Medium, fontSize = 15.sp)
            ZeroOptions {
                for (choice in ui.drivers) {
                    val caption = if (choice.bundled) "Bundled · ${choice.label}" else choice.label
                    ZeroButton(caption, chosen = choice == ui.driver, enabled = !ui.busy && !running) {
                        send(ZeroAction.Driver(choice))
                    }
                }
            }
            check(ZeroProbe.TURNIP, "Test Grid Lite + ZeroFG on Turnip", ui.driver != null)
        } else if (ui.gpuChecks && !running) {
            ZeroNote("No compatible Turnip profile found. Check Graphics drivers in DroidDeck.")
        }
        if (ui.gpuChecks) check(ZeroProbe.SYSTEM, "Test Grid Lite + ZeroFG on system GPU", true)
        check(ZeroProbe.NPU, "Test NPU SR + Neuron+", ui.view.ready)
        if (ui.view.ready) {
            Text("Individual NPU checks", fontWeight = FontWeight.Medium, fontSize = 15.sp)
            ZeroNote("Run one at a time. If a check fails, try the other workers separately.")
            ZeroNote("Test ZeroSR NPU at an odd size or Grid features at 1440×810. Only the pair runs both workers together, with 720p SR and 1080p generation at ×2.")
            for (probe in listOf(ZeroProbe.KNOTS, ZeroProbe.SR, ZeroProbe.FEATURES, ZeroProbe.NEURON_720, ZeroProbe.NEURON_1080)) {
                check(probe, "Test ${probe.title}", true)
            }
        }
        if (ui.results.isNotEmpty()) {
            ZeroNote("Elapsed time includes setup and cleanup. Results stay until cleared or DroidDeck restarts. Changing Turnip drivers clears that result.")
            ZeroButton("Clear checks", enabled = !ui.busy) { send(ZeroAction.ClearChecks) }
        }
        ZeroNote("Use a game to check the active profile, final image and pacing. Tests leave your game settings unchanged.")
    }
    ZeroSection("Share results") {
        ZeroNote("Copies the chip, Android version, active settings, completed checks, gameplay samples and recent counters. No game titles, logs or images.")
        ZeroButton("Copy test report", enabled = !ui.busy) { send(ZeroAction.Copy) }
    }
    if (!running) live()
    ZeroNote(ZeroPlatform.name + if (ZeroPlatform.lab)
        " · Disable the overlay under Updates → Lab builds." else
        " · Uses a separate library from the regular DroidDeck app.")
}
