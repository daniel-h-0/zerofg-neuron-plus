package com.droiddeck.launcher.ui

import android.app.Application
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.test.assert
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.isDialog
import androidx.compose.ui.test.isPopup
import androidx.compose.ui.test.assertIsSelected
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTouchInput
import androidx.compose.ui.test.assertIsDisplayed
import com.droiddeck.launcher.session.zero.*
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** Exercise the same controls and callbacks as the release APK. No native worker is needed. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [34], application = Application::class, qualifiers = "w840dp-h460dp-land")
class ZeroControlsTest {
    @Test fun displayFilterKeepsItsOwnSharpness() {
        val app: Application = org.robolectric.RuntimeEnvironment.getApplication()
        val filters = com.droiddeck.launcher.session.SessionPrefs
        if (!ZeroPlatform.displayFilter) {
            assertFalse(filters.upscalerChoices.any { it.first == 9 })
            return
        }
        assertTrue(9 to "ZeroSR GPU" in filters.upscalerChoices(app))
        assertTrue(filters.upscalerIsSpatial(9) && filters.upscalerHasSharpness(9))
        assertFalse(filters.autoUpscaleAfterFrameGen(9, true))
        filters.setUpscaler(app, 4)
        filters.setUpscaleSharpness(app, 65)
        filters.setUpscaler(app, 9)
        assertEquals(0, filters.upscaleSharpness(app))
        filters.setUpscaleSharpness(app, 15)
        filters.setUpscaler(app, 4)
        assertEquals(65, filters.upscaleSharpness(app))
        filters.setScreenEffectsUpscaler(app, "game:243", 9)
        assertEquals(9, filters.screenEffectsUpscaler(app, "game:243"))
        assertEquals(4, filters.upscaler(app))
        filters.setUpscaler(app, 9)
        assertEquals(15, filters.upscaleSharpness(app))
    }

    @Test fun gameResolutionUsesSessionOutputOnLaunch() {
        val app: Application = org.robolectric.RuntimeEnvironment.getApplication()
        val prefs = com.droiddeck.launcher.session.SessionPrefs
        val mode = com.droiddeck.launcher.session.SessionService.MODE_STEAM
        val display = com.droiddeck.launcher.session.SessionDisplay
        val choice = com.droiddeck.launcher.core.GameResolution.Scaled(100f / 75f)
        fun scaled(w: Int, h: Int): Pair<Int, Int> {
            val output = com.droiddeck.launcher.session.UpscaleComponent.launchOutput(app, true, w to h)
            return com.droiddeck.launcher.core.GameResolution.resolve(choice, output.unscaled)
        }

        // A fresh no-Steam session defaults to 720p, unlike native Steam.
        assertEquals(960 to 540, scaled(1920, 1080))
        prefs.setResolutionChoice(app, mode, "720p")
        assertEquals(960 to 540, scaled(1920, 1200))
        assertEquals(1200 to 540, scaled(2400, 1080))
        prefs.setResolutionChoice(app, mode, display.MATCH_SCREEN)
        assertEquals(1536 to 864, scaled(2048, 1152))
        // A Follow window is scaled already. The game's percentage counts from the full screen, not from that window.
        prefs.setResolutionChoice(app, mode, "follow/75%")
        assertEquals(1536 to 864, scaled(2048, 1152))
        prefs.setOrientation(app, "steam", android.content.pm.ActivityInfo.SCREEN_ORIENTATION_PORTRAIT)
        prefs.setResolutionChoice(app, mode, "720p", portrait = true)
        assertEquals(540 to 960, scaled(1920, 1080))
        prefs.setResolutionChoice(app, mode, "800x1280", portrait = true)
        assertEquals(600 to 960, scaled(1920, 1080))
    }

    @get:Rule val compose = createRobolectricComposeRule()
    private val state = mutableStateOf(ZeroSnapshot(ZeroSession(false, null, null), emptyMap()))
    private var applied = 0
    private var conflicts = 0

    private val samples = mutableStateOf(ZeroSamples())
    private var lastAction: ZeroAction? = null

    private fun show(ready: Boolean = true, paused: Boolean = false, live: ZeroLive = ZeroLive(),
                     presentation: Boolean = false, issue: ZeroInstallIssue? = null, notice: ZeroNotice = ZeroNotice.READY,
                     api: Int = 34) {
        compose.setContent {
            val displayed = state.value
            val settings = ZeroView(displayed, ready, notice, false, paused, samples.value, issue)
            val ui = ZeroUi(settings, live, "Test", emptyList(), null, emptyMap(), false, null, null,
                ZeroProbe.gpuSupported(api))
            CompositionLocalProvider(LocalPresentationWindow provides presentation) {
                DroidDeckTheme {
                    ZeroControls(ui, close = {}) { action ->
                        lastAction = action
                        if (action is ZeroAction.Save) {
                            // Match the controller's optimistic write check, including title and slots.
                            if (displayed != state.value) conflicts++ else {
                                state.value = displayed.change(action.target, action.settings, action.replace)
                                applied++
                            }
                        }
                    }
                }
            }
        }
    }

    @Test fun stockFallbackDoesNotOfferOverridesOrProbes() {
        state.value = ZeroSnapshot(ZeroSession(true, "play", null), mapOf(ZeroTarget.GENERAL to ZeroSettings.disabled))
        show(issue = ZeroInstallIssue.LAB)
        compose.onNodeWithText(ZeroInstallIssue.LAB.message).assertIsDisplayed()
        compose.onNodeWithText("Frames").assertDoesNotExist()
        compose.onNodeWithText("Checks").assertDoesNotExist()
        compose.onNodeWithText("Close").assertIsDisplayed()
    }

    @Test fun secondaryUserCannotOfferAnUnusableProfile() {
        show(issue = ZeroInstallIssue.PROFILE)
        compose.onNodeWithText(ZeroInstallIssue.PROFILE.message).assertIsDisplayed()
        compose.onNodeWithText("Checks").assertDoesNotExist()
    }

    @Test fun missingAssetsAndStaleSessionsCannotStartASample() {
        val snap = ZeroSnapshot(ZeroSession(true, "play", null), mapOf(ZeroTarget.GENERAL to ZeroPreset.AUTO.settings()))
        val v = ZeroView(snap, true, ZeroNotice.READY, true)
        assertTrue(v.canMeasure)
        for (n in ZeroNotice.entries) if (n != ZeroNotice.READY) assertFalse(v.copy(notice=n).canMeasure)
        assertFalse(v.copy(issue=ZeroInstallIssue.LAB).canMeasure)
        assertFalse(v.copy(paused=true).canMeasure)
        assertFalse(v.copy(ready=false).canMeasure)
        assertFalse(v.copy(snapshot=snap.copy(session=ZeroSession(false,null,null))).canMeasure)
    }

    @Test fun steamWelcomeReplacesItsContentAndReturnsWithoutOpeningAWindow() {
        compose.setContent {
            DroidDeckTheme {
                ZeroSteamPane { open -> SecondaryButton("Open Zero", compact = true, onClick = open) }
            }
        }
        repeat(2) {
            compose.onNodeWithText("Open Zero").performClick()
            compose.onNodeWithText("Open Zero").assertDoesNotExist()
            compose.onNode(isDialog()).assertDoesNotExist()
            compose.onNode(isPopup()).assertDoesNotExist()
            compose.onNodeWithText("Close").assertIsDisplayed().performClick()
            compose.onNodeWithText("Open Zero").assertIsDisplayed()
        }
    }

    @Test fun closeKeepsTheSameTouchTargetWhenLoadingFinishes() {
        val loaded = mutableStateOf<ZeroUi?>(null)
        val failed = mutableStateOf(false)
        var closed = 0
        var retried = 0
        val retry = { retried++; failed.value = false }
        compose.setContent {
            DroidDeckTheme {
                ZeroControls(loaded.value, close = { closed++ }, retry = if (failed.value) retry else null) {
                    error("Unexpected action while closing")
                }
            }
        }
        val close = compose.onNodeWithText("Close")
        val loading = compose.onNodeWithText("Loading Zero settings…")
        for (issue in listOf(ZeroInstallIssue.PROFILE, null)) {
            loading.assertIsDisplayed()
            close.performTouchInput { down(center) }
            compose.runOnIdle {
                val view = ZeroView(state.value, true, ZeroNotice.READY, false, issue = issue)
                loaded.value = ZeroUi(view, ZeroLive(), "Test", emptyList(), null,
                    emptyMap(), false, null, null, true)
            }
            loading.assertDoesNotExist()
            compose.onNodeWithText(issue?.message ?: "Profiles").assertIsDisplayed()
            close.performTouchInput { up() }
            compose.runOnIdle { loaded.value = null }
        }
        compose.runOnIdle { assertEquals(2, closed); failed.value = true }
        compose.onNodeWithText("Could not load Zero settings").assertIsDisplayed()
        compose.onNodeWithText("Retry").performClick()
        loading.assertIsDisplayed()
        compose.runOnIdle { assertEquals(1, retried) }
    }

    @Test fun omittedLayerGuidanceNamesTheVisibleControl() {
        val base = ZeroPreset.LITE_120.settings().with(ZeroKey.LAYER, "never")
        state.value = ZeroSnapshot(state.value.session, mapOf(ZeroTarget.GENERAL to base))
        show()
        compose.onNodeWithText("Frames → Vulkan layer → As needed", substring = true).performScrollTo().assertIsDisplayed()
        tap("Frames")
        tap("As needed")
        tap("Profiles")
        compose.onNodeWithText("Frames → Vulkan layer → As needed", substring = true).assertDoesNotExist()
        compose.onNodeWithText("Target 120 Hz", substring = true).assertExists()
    }

    @Test fun phoneDrawerOpensInTheActivityWindow() {
        compose.setContent { DroidDeckTheme { ZeroLabEntry() } }
        compose.onNodeWithText("Zero Lab · upscaling and frame generation").performClick()
        compose.onNode(isDialog()).assertExists()
        compose.onNode(isPopup()).assertDoesNotExist()
    }

    @Test fun sessionDrawerExplainsWhichEngineOwnsGeneration() {
        val engine = mutableStateOf<String?>("Neuron+ ×2")
        compose.setContent { DroidDeckTheme { ZeroLabEntry(engine = engine.value) } }
        compose.onNodeWithText("Zero Lab · Neuron+ ×2.", substring = true).assertIsDisplayed()
        engine.value = null
        compose.onNodeWithText("choose DroidDeck", substring = true).assertDoesNotExist()
    }

    @Test fun dockedDrawerOpensInThePresentationWindow() {
        compose.setContent {
            CompositionLocalProvider(LocalPresentationWindow provides true) {
                DroidDeckTheme { ZeroLabEntry() }
            }
        }
        compose.onNodeWithText("Zero Lab · upscaling and frame generation").performClick()
        compose.onNode(isPopup()).assertExists()
        compose.onNode(isDialog()).assertDoesNotExist()
    }

    @Test fun dockedConfirmationKeepsTheComparisonUntilAccepted() {
        show(presentation = true)
        tap("Save A")
        tap("Lite + GPU")
        tap("Save A")
        compose.onNodeWithText("Cancel").assert(hasAnyAncestor(isPopup())).performClick()
        compose.onNode(isDialog()).assertDoesNotExist()
        compose.waitForIdle()
        assertEquals(ZeroSettings.defaults, state.value.saved[ZeroTarget.A])
        tap("Save A")
        compose.onNodeWithText("Replace").performClick()
        compose.waitForIdle()
        assertEquals(ZeroPreset.GPU.settings(), state.value.saved[ZeroTarget.A])
    }

    @Test fun unreadableGeneralNeedsConfirmationEvenForAnAppliedComparison() {
        val saved = ZeroPreset.GPU.settings()
        state.value = state.value.copy(saved = mapOf(ZeroTarget.A to saved),
            unreadable = setOf(ZeroTarget.GENERAL, ZeroTarget.B))
        show()
        for (page in listOf("Image", "Frames")) {
            tap(page)
            compose.onNodeWithText("Choose a profile").assertExists()
            compose.onNodeWithText("0.60").assertDoesNotExist()
            compose.onNodeWithText("×3").assertDoesNotExist()
        }
        tap("Choose a profile")
        compose.onNodeWithText("Save A").assertIsNotEnabled()
        compose.onNodeWithText("Apply B").assertIsNotEnabled()
        tap("DroidDeck")
        compose.onNodeWithText("Replace general settings?").assertExists()
        compose.onNodeWithText("Cancel").performClick()
        compose.waitForIdle()
        tap("Apply A")
        assertEquals(0, applied)
        compose.onNodeWithText("Replace").performClick()
        compose.waitForIdle()
        assertEquals(saved, state.value.selection(ZeroTarget.GENERAL))
        assertEquals(setOf(ZeroTarget.B), state.value.unreadable)
        tap("Save B")
        assertEquals(1, applied)
        compose.onNodeWithText("Replace comparison B?").assertExists()
        compose.onNodeWithText("Replace").performClick()
        compose.waitForIdle()
        assertEquals(saved, state.value.saved[ZeroTarget.B])
        assertTrue(state.value.unreadable.isEmpty())
    }

    @Test fun aTitleCanOverrideDamagedGeneralWhileItIsRepaired() {
        state.value = ZeroSnapshot(ZeroSession(true, "game", ZeroScope.from("game:123")), emptyMap(),
            unreadable = setOf(ZeroTarget.GENERAL))
        show()
        tap("Image")
        tap("Choose a profile")
        tap("Lite + GPU")
        assertTrue(ZeroTarget.GENERAL in state.value.unreadable)
        assertEquals(ZeroPreset.GPU.settings(), state.value.saved[ZeroTarget.TITLE])
        compose.onNodeWithText("Use general settings").assertDoesNotExist()
        tap("General")
        tap("DroidDeck")
        assertEquals(1, applied)
        compose.onNodeWithText("Replace").performClick()
        compose.waitForIdle()
        assertEquals(ZeroPreset.GPU.settings(), state.value.saved[ZeroTarget.TITLE])
        tap("This game")
        tap("Use general settings")
        assertFalse(state.value.hasOverride)
        assertEquals(ZeroSettings.defaults, state.value.selection(ZeroTarget.TITLE))
    }

    @Test fun damagedTitleRemovalExpiresWhenSessionChanges() {
        val first = ZeroSession(true, "one", ZeroScope.from("game:123"))
        val original = ZeroSnapshot(first, mapOf(ZeroTarget.GENERAL to ZeroPreset.GPU.settings()),
            unreadable = setOf(ZeroTarget.TITLE))
        state.value = original
        show(presentation = true)
        tap("Use general settings")
        compose.onNodeWithText("Remove").assert(hasAnyAncestor(isPopup()))
        compose.runOnIdle { state.value = original.copy(session = first.copy(sessionId = "two")) }
        compose.onNodeWithText("Remove").assertDoesNotExist()
        tap("Use general settings")
        compose.onNodeWithText("Cancel").performClick()
        compose.waitForIdle()
        assertTrue(state.value.hasOverride)
        tap("Use general settings")
        assertEquals(0, applied)
        compose.onNodeWithText("Remove").performClick()
        compose.waitForIdle()
        assertFalse(state.value.hasOverride)
        assertEquals(ZeroPreset.GPU.settings(), state.value.selection(ZeroTarget.TITLE))
    }

    @Test fun replacingOneUnsupportedProfileWithAnotherInvalidatesThePrompt() {
        val storage = ZeroStorage(org.robolectric.RuntimeEnvironment.getApplication())
        val session = state.value.session
        storage.save(session, ZeroTarget.GENERAL, ZeroPreset.PAIRED_60.settings().with(ZeroKey.SCHEDULE, "current"))
        val file = storage.directory.resolve("profiles-v2/general.json")
        val future = file.readText().replace("current", "unknown")
        val changed = future.replace("unknown", "another")
        for (text in listOf("""{"version":2,"settings":""", """{"version":3,"settings":{}}""", future)) {
            file.writeText(text)
            val snap = storage.read(session)
            assertTrue(ZeroTarget.GENERAL in snap.unreadable)
            assertEquals(text, file.readText())
        }
        state.value = storage.read(session)
        show()
        tap("Lite + GPU")
        compose.onNodeWithText("Replace").assertExists()
        val time = file.lastModified()
        file.writeText(changed)
        file.setLastModified(time)
        val next = storage.read(session)
        assertTrue(ZeroTarget.GENERAL in next.unreadable)
        compose.runOnIdle { state.value = next }
        compose.onNodeWithText("Replace").assertDoesNotExist()
        assertEquals(changed, file.readText())
        assertEquals(0, applied)
    }

    @Test fun onlyExistingLegacyProfilesDefaultToPreloadingTheLayer() {
        val app: Application = org.robolectric.RuntimeEnvironment.getApplication()
        val storage = ZeroStorage(app)
        val session = state.value.session
        val legacy = if (ZeroPlatform.lab) app.filesDir.resolve("zero-lab") else storage.directory
        assertEquals(ZeroSettings.defaults, storage.read(session).selection(ZeroTarget.GENERAL))
        legacy.mkdirs()
        val text = """{"sr":"lite","fg":"off","pattern":"off"}"""
        for (name in listOf("current", "A")) legacy.resolve("$name.json").writeText(text)
        val prefs = app.getSharedPreferences("zero_lab", 0)
        for (enabled in listOf(null, false, true)) {
            if (enabled != null) prefs.edit().putBoolean("inject", enabled).commit()
            val read = storage.read(session)
            for (which in listOf(ZeroTarget.GENERAL, ZeroTarget.A)) {
                assertEquals(if (enabled == false) "never" else "always", read.selection(which)[ZeroKey.LAYER])
            }
            assertEquals(text, legacy.resolve("current.json").readText())
            assertFalse(read.hasOverride)
        }
    }

    private fun tap(text: String) {
        val item = compose.onNodeWithText(text)
        if (text !in listOf("Image", "Frames", "Checks", "Profiles")) item.performScrollTo()
        item.assertIsDisplayed().performClick()
        compose.waitForIdle()
        assertEquals("stale callback after $text", 0, conflicts)
    }

    @Test fun changingTheCapPausesFeedbackAndAllowsClearingItBeforeReturning() {
        val base = ZeroPreset.LITE_NEURON.settings().with(ZeroKey.MULTIPLIER, "3").with(ZeroKey.CAP, "40")
        state.value = ZeroSnapshot(state.value.session, mapOf(ZeroTarget.GENERAL to base))
        show()
        tap("Frames")
        tap("Adaptive")
        fun settings() = state.value.selection(ZeroTarget.GENERAL)
        assertTrue("queue_feedback=1" in settings().encode().layer)
        tap("60")
        compose.onNodeWithText("Adaptive").assertDoesNotExist()
        assertTrue("queue_feedback" !in settings().encode().layer)
        tap("Clear saved pacing")
        assertTrue("lite_pacing" !in settings().profile())
        tap("40")
        assertEquals(base, settings())
        tap("Fixed")
        assertTrue("queue_feedback" !in settings().encode().layer)
        assertTrue("queue_us=25000" in settings().encode().layer)
    }

    @Test fun repeatedSelectionsUseTheDisplayedProfile() {
        show()
        val sequence = listOf(
            "ZeroFG GPU only" to ZeroPreset.GPU_ONLY, "Lite + N+ 30 → 120" to ZeroPreset.LITE_120,
            "30 → 120" to ZeroPreset.PAIRED_120, "60 → 120" to ZeroPreset.PAIRED_60, "Lite + GPU" to ZeroPreset.GPU,
            "DroidDeck" to ZeroPreset.STOCK, "40 → 80" to ZeroPreset.PAIRED_40,
            "Zero off" to ZeroPreset.OFF, "DroidDeck" to ZeroPreset.STOCK,
        )
        for ((label, preset) in sequence) {
            tap(label)
            compose.onNodeWithText(label).assertIsSelected()
            assertEquals(preset.settings(), state.value.selection(ZeroTarget.GENERAL))
        }
        assertEquals(sequence.size, applied)
    }

    @Test fun samplesCanBeStartedAndClearedWithoutSavingTheProfile() {
        val active = ZeroPreset.PAIRED_60.settings()
        val saved = mapOf(ZeroTarget.GENERAL to active)
        state.value = ZeroSnapshot(ZeroSession(true, "game", ZeroScope.from("game:123")), saved)
        val started = ZeroLive(output = ZeroLive.output("P2 800 2 500 30 30", 830))
        show(live = started)
        tap("Checks")
        tap("Measure 15 seconds")
        assertEquals(ZeroAction.Measure, lastAction)
        compose.runOnIdle { samples.value = ZeroSamples(progress = "Measuring") }
        tap("Cancel sample")
        assertEquals(ZeroAction.CancelSample, lastAction)
        compose.runOnIdle {
            samples.value = ZeroSamples(recent = listOf(ZeroSample(active, listOf("Trial complete"))))
        }
        compose.onNodeWithText("Trial complete").performScrollTo().assertIsDisplayed()
        tap("Clear samples")
        assertEquals(ZeroAction.ClearSamples, lastAction)
        assertEquals(saved, state.value.saved)
        assertEquals(0, applied)
    }

    @Test fun queuedGameWaitsForFocusAndKeepsTheSavedSettings() {
        val saved = mapOf(ZeroTarget.GENERAL to ZeroPreset.PAIRED_60.settings())
        state.value = ZeroSnapshot(ZeroSession(true, "launch", ZeroScope.from("game:123")), saved)
        show(paused = true)
        tap("Checks")
        compose.onNodeWithText("Waiting for DroidDeck to confirm an active game.")
            .performScrollTo().assertIsDisplayed()
        assertEquals(saved, state.value.saved)
        assertEquals(0, applied)
    }

    @Test fun editingGeneralDuringPlayLeavesTheTitleOverrideIntact() {
        val game = ZeroScope.from("game:123")
        state.value = ZeroSnapshot(ZeroSession(true, "session", game), emptyMap())
        show()
        tap("60 → 120")
        assertTrue(state.value.hasOverride)
        tap("General")
        tap("Lite + GPU")
        assertEquals(ZeroPreset.GPU.settings(), state.value.selection(ZeroTarget.GENERAL))
        assertEquals(ZeroPreset.PAIRED_60.settings(), state.value.selection(ZeroTarget.TITLE))
        tap("This game")
        tap("Use general settings")
        assertFalse(state.value.hasOverride)
        assertEquals(ZeroPreset.GPU.settings(), state.value.selection(ZeroTarget.TITLE))
        assertEquals(3, applied)
    }

    @Test fun coldStartParksOnlyStaleNativeSettingsAndKeepsSelectedProfile() {
        val storage = ZeroStorage(org.robolectric.RuntimeEnvironment.getApplication())
        val config = storage.directory.resolve("compositor.conf")
        val layer = storage.directory.resolve("jitter-trial.conf")
        val session = ZeroSession(false, null, null)
        storage.parkPreviousCompositor()
        assertFalse(config.exists())
        val paired = ZeroPreset.PAIRED_60.settings()
        storage.save(session, ZeroTarget.GENERAL, paired)
        for (selected in listOf(paired, ZeroPreset.GPU.settings(), ZeroPreset.GPU_UPSCALE.settings(),
                ZeroSettings.defaults, ZeroSettings.disabled)) {
            storage.publish(selected)
            val input = layer.readText()
            storage.parkPreviousCompositor()
            assertEquals(ZeroFocus.files(selected, true).compositor, config.readText())
            assertEquals(input, layer.readText())
            assertEquals(paired, storage.read(session).selection(ZeroTarget.GENERAL))
            val modified = config.lastModified()
            storage.parkPreviousCompositor()
            assertEquals(modified, config.lastModified())
        }
        for (broken in listOf("fg=ui\nfg=neuron\n", "fg=ui\n" + "x".repeat(4096), "")) {
            config.writeText(broken)
            storage.parkPreviousCompositor()
            assertEquals(ZeroSettings.disabled.encode().compositor, config.readText())
        }
        storage.publish(paired)
        val epoch = detectorEpoch(layer)
        assertTrue(epoch > 0)
        assertEquals(paired.encode(epoch).compositor, config.readText())
        assertEquals(paired.encode(epoch).layer, layer.readText())
    }

    private fun detectorEpoch(layer: java.io.File): Int =
        layer.readLines().single { it.startsWith("taa_epoch=") }.substringAfter('=').toInt()

    @Test fun focusKeepsTheDetectorSessionAndRearmingReplacesIt() {
        val app = org.robolectric.RuntimeEnvironment.getApplication()
        val storage = ZeroStorage(app)
        val layer = storage.directory.resolve("jitter-trial.conf")
        val config = storage.directory.resolve("compositor.conf")
        val skip = storage.directory.resolve("auto-skip.state")
        val selected = ZeroPreset.PAIRED_60.settings()

        fun publish(settings: ZeroSettings, paused: Boolean = false): Int {
            ZeroStorage(app).publish(settings, paused)
            val epoch = detectorEpoch(layer)
            val expected = ZeroFocus.files(settings, paused, epoch)
            assertEquals(expected.layer, layer.readText())
            assertEquals(expected.compositor, config.readText())
            return epoch
        }

        val first = publish(selected)
        assertTrue(first > 0)
        val verdict = "skip_pid=123@$first\n"
        skip.writeText(verdict)
        assertEquals(first, publish(selected, paused = true))
        assertEquals(first, publish(selected))
        assertEquals(verdict, skip.readText())

        storage.parkPreviousCompositor()
        val next = publish(selected)
        assertTrue(next > 0 && next != first)
        assertEquals(0, publish(ZeroSettings.disabled))
        assertFalse(skip.exists())
        val rearmed = publish(selected)
        assertTrue(rearmed > 0 && rearmed != next)
    }

    @Test fun fitRequiresNeuronAndSurvivesAnEngineChange() {
        show()
        tap("Neuron+ only")
        tap("Frames")
        fun enabled() = "neuron_fit=auto" in state.value.selection(ZeroTarget.GENERAL).encode().compositor.lines()
        compose.onNodeWithText("Real frames only").assertIsSelected()
        tap("Fit to NPU")
        assertTrue(enabled())
        tap("ZeroFG GPU")
        compose.onNodeWithText("Fit to NPU").assertDoesNotExist()
        assertFalse(enabled())
        tap("Neuron+")
        compose.onNodeWithText("Fit to NPU").assertIsSelected()
        assertTrue(enabled())
        tap("Real frames only")
        assertFalse(enabled())
    }

    @Test fun earlySubmissionOnlyAppliesToPairedUpscaling() {
        show()
        tap("60 → 120")
        tap("Frames")
        tap("Processor options")
        compose.onNodeWithText("Normal").assertIsSelected()
        tap("Early start")
        fun config() = state.value.selection(ZeroTarget.GENERAL).encode().compositor.lines()
        assertTrue("early_fold=1" in config())
        assertFalse("same_source=1" in config())
        tap("Current frame")
        assertTrue("early_fold=1" in config() && "same_source=1" in config())
        assertFalse("async_source=1" in config())
        tap("Parallel")
        assertTrue(config().containsAll(listOf("early_fold=1", "same_source=1", "async_source=1")))
        tap("Image")
        tap(ZeroSummary.sr("lite"))
        tap("Frames")
        tap("Processor options")
        compose.onNodeWithText("Current frame").assertDoesNotExist()
        compose.onNodeWithText("Parallel").assertDoesNotExist()
        assertFalse(config().any { it.startsWith("early_fold=") || it.startsWith("same_source=") || it.startsWith("async_source=") })
        tap("Image")
        tap(ZeroSummary.sr("npu"))
        assertTrue("early_fold=1" in config())
        assertTrue("same_source=1" in config())
        assertTrue("async_source=1" in config())
        tap("Frames")
        tap("Processor options")
        tap("Normal")
        assertFalse("same_source=1" in config())
        assertFalse("async_source=1" in config())
        assertTrue("early_fold=0" in config())
    }

    @Test fun changingEnginesPreservesIndependentTuning() {
        show()
        tap("60 → 120")
        tap("Image")
        tap("Split")
        assertEquals("Preview", "2", state.value.selection(ZeroTarget.GENERAL)[ZeroKey.VIEW])
        tap("0.60")
        assertEquals("after sharpening", "2", state.value.selection(ZeroTarget.GENERAL)[ZeroKey.VIEW])
        tap("Frames")
        tap("×3")
        tap("×2")
        val s = state.value.selection(ZeroTarget.GENERAL)
        assertEquals("2", s[ZeroKey.VIEW])
        assertEquals("0.60", s[ZeroKey.SHARP])
        assertEquals("2", s[ZeroKey.MULTIPLIER])
        assertEquals(5, applied)
    }

    @Test fun delegatedGenerationWarnsOnlyForNpuReconstruction() {
        show()
        tap("NPU pair")
        tap("Frames")
        val warning = compose.onNodeWithText("can skip SR detail", substring = true)
        warning.assertDoesNotExist()
        tap("DroidDeck")
        warning.performScrollTo().assertIsDisplayed()
        assertEquals("npu", state.value.selection(ZeroTarget.GENERAL).sr)
        assertEquals("ui", state.value.selection(ZeroTarget.GENERAL).fg)
        tap("Neuron+")
        warning.assertDoesNotExist()
    }

    @Test fun workerChecksSelectOneRouteAndStopForGames() {
        show()
        tap("Checks")
        val checks = mapOf(
            "Test NPU SR + Neuron+" to ZeroProbe.NPU,
            "Test NPU SR only" to ZeroProbe.SR,
            "Test NPU SR features at 75%" to ZeroProbe.FEATURES,
            "Test ZeroSR NPU at 1365×767" to ZeroProbe.KNOTS,
            "Test Neuron+ 720p only" to ZeroProbe.NEURON_720,
            "Test Neuron+ 1080p only" to ZeroProbe.NEURON_1080,
        )
        for ((label, probe) in checks) {
            tap(label)
            assertEquals(ZeroAction.Check(probe), lastAction)
        }
        state.value = ZeroSnapshot(ZeroSession(true, "play", null), emptyMap())
        compose.waitForIdle()
        for (label in checks.keys) compose.onNodeWithText(label).assertIsNotEnabled()
    }

    @Test fun olderPhoneKeepsGpuProfilesWithoutUnsupportedChecks() {
        show(ready = false, api = 27)
        tap("Lite + GPU")
        tap("Checks")
        compose.onNodeWithText(ZeroProbe.GPU_REQUIREMENT).assertExists()
        compose.onNodeWithText("Test Grid Lite + ZeroFG on system GPU").assertDoesNotExist()
        compose.onNodeWithText("Test Grid Lite + ZeroFG on Turnip").assertDoesNotExist()
        compose.onNodeWithText("Copy test report").assertExists()
    }

    @Test @Config(qualifiers = "w360dp-h704dp-port")
    fun spatialProfilesDoNotEnableGenerationOrJitter() {
        show(ready = true)
        tap("ZeroSR NPU")
        assertEquals(ZeroPreset.SPATIAL_NPU.settings(), state.value.selection(ZeroTarget.GENERAL))
        tap("Image")
        compose.onNodeWithText("Zero sharpening still restores detail.", substring = true).assertExists()
        tap("10%")
        assertEquals("0.10", state.value.selection(ZeroTarget.GENERAL)[ZeroKey.SHARP])
        tap("0% (default)")
        assertEquals(ZeroPreset.SPATIAL_NPU.settings(), state.value.selection(ZeroTarget.GENERAL))
        tap("Profiles")
        tap("ZeroSR GPU")
        assertEquals(ZeroPreset.SPATIAL_GPU.settings(), state.value.selection(ZeroTarget.GENERAL))
        tap("Image")
        compose.onNodeWithText("Zero sharpening still restores detail.", substring = true).assertExists()
        tap("10%")
        assertEquals("0.10", state.value.selection(ZeroTarget.GENERAL)[ZeroKey.SHARP])
        tap("0% (default)")
        assertEquals(ZeroPreset.SPATIAL_GPU.settings(), state.value.selection(ZeroTarget.GENERAL))
    }

    @Test @Config(qualifiers = "w360dp-h704dp-port")
    fun gpuOnlyPhoneShowsExplicitChoicesWithoutNpuControls() {
        show(ready = false)
        compose.onNodeWithText("60 → 120").assertDoesNotExist()
        compose.onNodeWithText("NPU pair").assertDoesNotExist()
        tap("Lite + GPU")
        tap("ZeroSR GPU")
        assertEquals(ZeroPreset.SPATIAL_GPU.settings(), state.value.selection(ZeroTarget.GENERAL))
        compose.onNodeWithText("ZeroSR NPU").assertDoesNotExist()
        tap("Grid Lite only")
        assertEquals(ZeroPreset.GPU_UPSCALE.settings(), state.value.selection(ZeroTarget.GENERAL))
        tap("Checks")
        compose.onNodeWithText("Test Grid Lite + ZeroFG on system GPU").assertExists()
        compose.onNodeWithText("Individual NPU checks").assertDoesNotExist()
        compose.onNodeWithText("Test NPU SR features at 75%").assertDoesNotExist()
        compose.onNodeWithText("Test ZeroSR NPU at 1365×767").assertDoesNotExist()
    }
}

class ZeroScaleTest {
    @Test fun everySelectablePercentageSurvivesBothSettings() {
        val display = com.droiddeck.launcher.session.SessionDisplay
        val game = com.droiddeck.launcher.core.GameResolution
        val panels = listOf(1366 to 768, 1920 to 1080, 2048 to 1152, 2400 to 1080, 2560 to 1600, 3840 to 2160)
        for (panel in panels) {
            var previous = 0 to 0
            for (step in 1250..9999) {
                val percent = step / 100f
                val scale = requireNotNull(display.percentScale(percent.toString()))
                val saved = display.percentText(scale)
                assertEquals(step, Math.round(saved.toFloat() * 100f))
                val follow = "follow/$saved%"
                val size = display.resolveChoice(panel, follow)
                assertEquals(size, display.followSize(panel.first, panel.second, scale = scale))
                assertEquals(size.second to size.first, display.resolveChoice(panel, follow, portrait = true))
                assertTrue(size.first >= previous.first && size.second >= previous.second)
                assertTrue(size.first % 2 == 0 && size.second % 2 == 0)
                val choice = com.droiddeck.launcher.core.GameResolution.Scaled(scale)
                val restored = requireNotNull(game.parse(game.format(choice)))
                assertEquals(choice, restored)
                assertEquals(maxOf(game.MIN_WIDTH, size.first) to maxOf(game.MIN_HEIGHT, size.second),
                    game.resolve(restored, panel))
                previous = size
            }
        }
    }

    @Test fun percentageFollowsTheActualPanelAndSurvivesSaving() {
        val display = com.droiddeck.launcher.session.SessionDisplay
        val game = com.droiddeck.launcher.core.GameResolution
        for ((panel, expected) in listOf((2048 to 1152) to (1536 to 864), (1920 to 1080) to (1440 to 810),
            (2560 to 1600) to (1920 to 1200), (2400 to 1080) to (1800 to 810))) {
            val scale = requireNotNull(display.percentScale("75"))
            val saved = "follow/" + display.percentText(scale) + "%"
            assertEquals("follow/75%", saved)
            assertEquals(expected, display.resolveChoice(panel, saved))
            assertEquals(expected.second to expected.first, display.resolveChoice(panel, saved, portrait = true))
            assertEquals(expected, display.followSize(panel.first, panel.second, scale = requireNotNull(display.followScale(saved))))
            val choice = com.droiddeck.launcher.core.GameResolution.Scaled(scale)
            assertEquals(choice, game.parse(game.format(choice)))
            assertEquals(expected, game.resolve(requireNotNull(game.parse(game.format(choice))), panel))
        }
        assertEquals("71.25", display.percentText(requireNotNull(display.percentScale("71,25"))))
        assertEquals(1.3f, display.followScale("follow/1.26"))
        for (invalid in listOf("0", "12.49", "100", "NaN", "Infinity", "", "75%"))
            assertEquals(null, display.followScale("follow/$invalid%"))
    }
}
