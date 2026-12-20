package com.droiddeck.launcher.session.zero

import android.content.Context
import android.os.SystemClock
import com.droiddeck.launcher.core.GameEnvironment
import com.droiddeck.launcher.session.GameEnvironmentStore
import com.droiddeck.launcher.session.SessionPrefs
import com.droiddeck.launcher.session.SessionState
import com.droiddeck.launcher.session.SessionService
import java.io.File
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch

internal data class ZeroView(
    val snapshot: ZeroSnapshot,
    val ready: Boolean,
    val notice: ZeroNotice,
    val layerPublished: Boolean,
    val paused: Boolean = false,
    val samples: ZeroSamples = ZeroSamples(),
    val issue: ZeroInstallIssue? = null,
) {
    val canMeasure get() = issue == null && notice == ZeroNotice.READY && !paused &&
        snapshot.session.running && snapshot.session.sessionId != null &&
        snapshot.active !in snapshot.unreadable && (!snapshot.selection(snapshot.active).usesNpu || ready)
}

/**
 * One renderer writer per host. Settings and test operations run on Dispatchers.IO.
 * A cold start also checks the small compositor file before creating its native surface.
 * GameEnvironmentStore can enter environment() under its own monitor. Never acquire
 * the store lock while holding our writer lock, including when restoring a title.
 */
internal object ZeroController {
    private val writer = Any()
    private val work = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private val gate = ZeroLaunchGate()
    private val installed = mutableSetOf<String>()
    private val drawer = MutableStateFlow<Pair<String, String>?>(null)
    val sessionEngine = drawer.asStateFlow()
    @Volatile private var notice = ZeroNotice.READY
    @Volatile private var focus: ZeroFocus? = null
    @Volatile private var since = 0L
    @Volatile private var phaseSince = 0L
    // The layer states its condition once, when it changes. Those lines are tied to the
    // session and to the game launch instead of to [since], which every focus change moves.
    @Volatile private var sessionSince = 0L
    @Volatile private var launchSince = 0L

    private fun session(c: Context): ZeroSession {
        val running = SessionState.running && !SessionState.stopRequested
        return ZeroSession(running, if (running) SessionState.sessionId else null,
            if (running) ZeroScope.from(SessionPrefs.activeScreenEffectsProfileId(c)) else null)
    }

    private fun invalidate() {
        ZeroRecorder.changed()
        since = SystemClock.elapsedRealtime()
        phaseSince = System.nanoTime()
    }

    private fun state(c: Context, storage: ZeroStorage, slots: Boolean = true): ZeroSnapshot {
        val who = session(c)
        val prefs = storage.read(who, slots)
        if (session(c) != who) throw ZeroConflict()
        return prefs
    }

    private fun paused(who: ZeroSession) =
        ZeroFocus.paused(who, SessionState.mode == SessionService.MODE_STEAM, focus)

    private fun viewOf(snapshot: ZeroSnapshot): ZeroView {
        val status = gate.status(snapshot.session, SystemClock.elapsedRealtime())
        val message = if (notice == ZeroNotice.READY && status == ZeroLaunchGate.Status.FAILED)
            ZeroNotice.REFRESH_ERROR else notice
        return ZeroView(snapshot, ZeroDevice.available(), message, status == ZeroLaunchGate.Status.PUBLISHED,
            paused(snapshot.session), ZeroRecorder.samples)
    }

    /**
     * Called after the host rejects stale activity and frame-generation requests.
     * Its global lock is held here. Defer file access and never acquire writer on
     * this thread. A queued observer for a superseded result cannot re-enable it.
     */
    fun foreground(c: Context, sessionId: String?, steamId: Long?, pip: Boolean) {
        if (sessionId == null || sessionId != SessionState.sessionId ||
            !SessionState.running || SessionState.stopRequested) return
        val target = ZeroFocus(sessionId, steamId, pip)
        if (target == focus) return
        focus = target
        invalidate()
        val app = c.applicationContext
        work.launch {
            synchronized(writer) {
                if (focus !== target || SessionState.sessionId != sessionId ||
                    !SessionState.running || SessionState.stopRequested) return@synchronized
                val storage = ZeroStorage(app)
                try {
                    val current = state(app, storage, slots = false)
                    if (focus === target && current.session.sessionId == sessionId)
                        publish(storage, current)
                } catch (_: ZeroConflict) {
                    // The profile callback for the new session owns the write.
                } catch (_: Exception) {
                    disable(storage)
                }
            }
        }
    }

    /** Outside compositor and game-environment locks. A surface reattach is not a new session. */
    fun beforeStart(c: Context) = synchronized(writer) {
        if (SessionState.running) return@synchronized
        focus = null
        drawer.value = null
        gate.reset()
        invalidate()
        sessionSince = since
        launchSince = since
        try {
            ZeroStorage(c).parkPreviousCompositor()
        } catch (_: Exception) {
            notice = ZeroNotice.ASSET_ERROR
        }
    }

    fun view(c: Context): ZeroView = synchronized(writer) {
        val storage = ZeroStorage(c)
        val issue = storage.issue()
        if (issue != null) drawer.value = null
        viewOf(state(c, storage)).copy(issue = issue)
    }

    private fun prepare(storage: ZeroStorage, settings: ZeroSettings) {
        // Even Off is an override. A stock compositor ignores Zero's config.
        check(storage.issue() == null)
        if (settings.same(ZeroSettings.defaults) || settings.same(ZeroSettings.disabled)) return
        install(storage, ZeroPayload.select(settings, ZeroDevice.target, ZeroAssets.hashes.keys))
    }

    private fun install(storage: ZeroStorage, wanted: Set<String>) {
        val missing = wanted - installed
        if (missing.isNotEmpty()) {
            storage.install(missing)
            installed.addAll(missing)
        }
    }

    /** Install worker data under the short writer lock, then run the check outside it. */
    fun prepareCheck(c: Context, probe: ZeroProbe) = synchronized(writer) {
        check(!SessionState.running)
        val storage = ZeroStorage(c)
        check(storage.issue() == null)
        if (probe.neural) {
            check(ZeroDevice.available())
            install(storage, ZeroPayload.select(probe, ZeroDevice.target, ZeroAssets.hashes.keys))
        }
    }

    private fun publish(storage: ZeroStorage, snapshot: ZeroSnapshot, validate: () -> Unit = {}): ZeroSettings {
        val chosen = snapshot.selection(snapshot.active)
        val actual = if (chosen.usesNpu) chosen.resolve(ZeroDevice.available()) else chosen
        prepare(storage, actual)
        validate()
        val session = snapshot.session
        val idle = !session.running || paused(session)
        storage.publish(actual, idle)
        validate()
        // Publish to the drawer only after the compositor write succeeds. Reading this
        // value never needs the writer lock, a profile read or another stats poll.
        val label = ZeroSummary.sessionEngine(actual, idle, actual == chosen)
        drawer.value = if (session.running && session.sessionId != null && label != null)
            session.sessionId to label else null
        notice = when {
            snapshot.active in snapshot.unreadable -> ZeroNotice.PROFILE_ERROR
            actual != chosen -> ZeroNotice.UNAVAILABLE
            else -> ZeroNotice.READY
        }
        return actual
    }

    fun apply(c: Context, before: ZeroSnapshot, target: ZeroTarget, selected: ZeroSettings?,
              replace: Boolean = false): ZeroView =
        synchronized(writer) {
            val storage = ZeroStorage(c)
            check(storage.issue() == null)
            if (state(c, storage) != before) throw ZeroConflict()
            val after = before.change(target, selected, replace)
            val live = target == ZeroTarget.TITLE || target == after.active
            if (live) {
                if (selected?.usesNpu == true) check(ZeroDevice.available())
                try {
                    publish(storage, after)
                    if (session(c) != before.session) throw ZeroConflict()
                    storage.save(before.session, target, selected)
                    invalidate()
                } catch (e: Exception) {
                    runCatching { publish(storage, state(c, storage, slots = false)) }
                        .onFailure { disable(storage) }
                    throw e
                }
            } else {
                storage.save(before.session, target, selected)
            }
            viewOf(after)
        }

    private fun disable(storage: ZeroStorage) {
        if (storage.issue() != null) {
            drawer.value = null
            notice = ZeroNotice.ASSET_ERROR
            return
        }
        val disabled = runCatching { storage.publish(ZeroSettings.disabled) }.isSuccess
        drawer.value = SessionState.sessionId?.let { it to if (disabled) "Off · Setup failed" else "Check settings" }
        notice = ZeroNotice.ASSET_ERROR
    }

    class Guest(val config: GameEnvironment.Config, val commit: (() -> Unit) -> Unit)

    /** The store owns the guest file. Never acquire its monitor while holding writer. */
    fun environment(
        c: Context, base: GameEnvironment.Config, request: ZeroLaunchGate.Ticket?,
    ): Guest? = synchronized(writer) {
        val token = request ?: gate.ordinary(session(c)) ?: return@synchronized null
        fun current() = gate.active(token, session(c), SystemClock.elapsedRealtime())
        if (!current()) return@synchronized null
        if (SessionState.running) ZeroChecks.cancelForSession()
        val storage = ZeroStorage(c)
        val profile = if (token.session.running) SessionPrefs.activeScreenEffectsProfileId(c) else null
        val actual = try {
            val snapshot = state(c, storage, slots = false)
            if (snapshot.session != token.session || ZeroScope.from(profile) != token.session.scope || !current())
                throw ZeroConflict()
            publish(storage, snapshot) {
                // Asset extraction can outlive a title switch or the Steam launch window.
                if (!current()) throw ZeroConflict()
            }
        } catch (_: ZeroConflict) {
            gate.complete(token, SystemClock.elapsedRealtime(), ZeroLaunchGate.Status.FAILED)
            return@synchronized null
        } catch (_: Exception) {
            if (!current()) return@synchronized null
            disable(storage)
            null
        }
        val attach = actual?.wantsLayer == true
        val log = actual?.layerLog == true
        val dir = storage.directory.absolutePath
        // LAYER-LOG: the layer only appends, and nothing in core/ can touch a file. This is the
        // nearest place to a launch that can. Nothing here tells a publish that starts a game
        // from any other, and removing the file at each one would lose a finished session's
        // log, or the lines a running process wrote once. So the file stays until it is longer
        // than LOG_LIMIT and can hold several launches. Each process writes its own
        // "settings:" line and every line carries the process id.
        if (log) runCatching {
            val file = File(dir, ZeroEnvironment.LOG_FILE)
            if (file.length() > ZeroEnvironment.LOG_LIMIT) file.delete()
        }
        val prior = if (ZeroPlatform.lab)
            listOf("zero-lab", "jitter-trial").map { File(c.filesDir, it).absolutePath } else listOf(dir)
        val merged = ZeroEnvironment.merge(base.shared, base.games, dir, attach, prior,
            ZeroEnvironment.game(profile), log)
        val status = when {
            merged.conflict -> ZeroLaunchGate.Status.FAILED
            attach -> ZeroLaunchGate.Status.PUBLISHED
            else -> ZeroLaunchGate.Status.NONE
        }
        Guest(base.copy(shared = merged.shared, games = merged.games)) { write ->
            gate.commit(token, status, { session(c) }, SystemClock::elapsedRealtime, write)
        }
    }

    /** A Steam session can switch games without restarting the launcher. */
    fun profileChanged(c: Context) {
        invalidate()
        launchSince = since
        val who = session(c)
        if (!who.running) return gate.reset()
        val app = c.applicationContext
        val token = gate.begin(who, SystemClock.elapsedRealtime())
        work.launch {
            try {
                if (gate.active(token, session(app), SystemClock.elapsedRealtime())) {
                    GameEnvironmentStore.refreshZero(app, token)
                }
            } catch (_: Exception) {
                // Keep DD's launch available. The failed request is visible in the panel.
            } finally {
                // A committed or superseded token has already left the gate.
                gate.complete(token, SystemClock.elapsedRealtime(), ZeroLaunchGate.Status.FAILED)
            }
        }
    }

    fun measure(c: Context, before: ZeroSnapshot): Boolean = synchronized(writer) {
        val who = before.session
        val storage = ZeroStorage(c)
        if (storage.issue() != null || !viewOf(before).canMeasure ||
            state(c, storage) != before) return@synchronized false
        val selected = before.selection(before.active)
        if (selected.usesNpu && !ZeroDevice.available()) return@synchronized false
        ZeroRecorder.begin(c, work, selected) {
            SessionState.running && !SessionState.stopRequested && !SessionState.suspended &&
                SessionState.sessionId == who.sessionId && !paused(who)
        }
    }

    fun launchPending(): Boolean = gate.waiting(SystemClock.elapsedRealtime())

    fun live(c: Context): ZeroLive =
        ZeroReadings.read(ZeroStorage(c).directory, since, phaseSince, sessionSince, launchSince)
}
