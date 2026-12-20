package com.droiddeck.launcher.session.zero

import java.security.MessageDigest

/** The source ID can be a local executable path. Never put it in a filename, log or report. */
internal class ZeroScope private constructor(val fileKey: String, val desktop: Boolean) {
    override fun equals(other: Any?): Boolean = other is ZeroScope && fileKey == other.fileKey
    override fun hashCode() = fileKey.hashCode()

    companion object {
        fun from(active: String?): ZeroScope? {
            if (active == null) return null
            val desktop = active == "desktop"
            if (!desktop && (active.substringBefore(':') !in listOf("game", "program") ||
                    active.substringAfter(':', "").isBlank())) return null
            val digest = MessageDigest.getInstance("SHA-256").digest(active.toByteArray())
            return ZeroScope(digest.joinToString("") { "%02x".format(it) }, desktop)
        }
    }
}

internal enum class ZeroTarget { GENERAL, TITLE, A, B }

/** Session identity is checked again before writes, including a switch to the same game. */
internal data class ZeroSession(val running: Boolean, val sessionId: String?, val scope: ZeroScope?)

internal data class ZeroSnapshot(
    val session: ZeroSession,
    val saved: Map<ZeroTarget, ZeroSettings>,
    val unreadable: Set<ZeroTarget> = emptySet(),
    val retiredPattern: Set<ZeroTarget> = emptySet(),
    // A confirmation must expire even when one unsupported file replaces another.
    private val unreadableVersions: Map<ZeroTarget, String> = emptyMap(),
) {
    val hasOverride get() = ZeroTarget.TITLE in saved || ZeroTarget.TITLE in unreadable
    val active get() = if (session.scope != null && hasOverride) ZeroTarget.TITLE else ZeroTarget.GENERAL

    fun source(target: ZeroTarget): ZeroTarget =
        if (target == ZeroTarget.TITLE && !hasOverride) ZeroTarget.GENERAL else target

    fun selection(target: ZeroTarget): ZeroSettings {
        val from = source(target)
        return if (from in unreadable) ZeroSettings.disabled else saved[from] ?: ZeroSettings.defaults
    }

    fun needsConfirmation(target: ZeroTarget): Boolean = target in unreadable ||
        ((target == ZeroTarget.A || target == ZeroTarget.B) && target in saved)

    fun change(target: ZeroTarget, value: ZeroSettings?, replace: Boolean = false): ZeroSnapshot {
        require(target == ZeroTarget.TITLE || value != null)
        require(target != ZeroTarget.TITLE || session.scope != null)
        if (needsConfirmation(target) && !replace) throw ZeroConflict()
        if (value == null && ZeroTarget.GENERAL in unreadable) throw ZeroConflict()
        return copy(
            saved = if (value == null) saved - target else saved + (target to value),
            unreadable = unreadable - target,
            retiredPattern = retiredPattern - target,
            unreadableVersions = unreadableVersions - target,
        )
    }
}

/** Launcher-only layer injection. Never write these paths back into game preferences. */
internal object ZeroEnvironment {
    private const val name = "VK_LAYER_THOR_jitter_trial"
    private const val config = "JITTER_TRIAL_CONFIG"
    private const val output = "JITTER_TRIAL_LOG"
    private const val paths = "VK_ADD_LAYER_PATH"
    private const val explicit = "VK_LAYER_PATH"
    private const val layers = "VK_LOADER_LAYERS_ENABLE"
    private const val disable = "VK_LOADER_LAYERS_DISABLE"
    private val blocked = setOf(name, "*", "~all~", "~explicit~")
    private val numeric = Regex("-?[0-9]+")

    data class Merged(
        val shared: Map<String, String?>,
        val games: Map<String, Map<String, String?>>,
        val conflict: Boolean = false,
    )

    /** Match droiddeck-game-env app_number and shortcut_number. Never pass through a program path. */
    fun game(profile: String?): String? {
        if (profile == null || !profile.startsWith("game:")) return null
        val id = profile.removePrefix("game:")
        if (!numeric.matches(id)) return null
        val value = id.toULongOrNull() ?: return id.toIntOrNull()?.takeIf { it < 0 }?.toUInt()?.toString()
        val app = if (value > 0xffffffffuL && value.toUInt() == 0x02000000u) value shr 32 else value
        return app.takeIf { it in 1uL..0xffffffffuL }?.toString()
    }

    /**
     * The layer only appends to this file. Whoever publishes the environment with the log on
     * removes it once it is longer than [LOG_LIMIT], so it can hold several launches.
     */
    const val LOG_FILE = "jitter-trial.log"
    const val LOG_LIMIT = 1L shl 20

    private fun files(directory: String, log: Boolean = false) = mapOf(
        config to "$directory/jitter-trial.conf",
        output to if (log) "$directory/$LOG_FILE" else "/dev/null",
        "JITTER_TRIAL_SHM" to "$directory/jitter-state.bin",
        "JITTER_TRIAL_AUTOSKIP" to "$directory/auto-skip.state",
    )

    private fun clean(base: Map<String, String?>, previous: List<String>): Map<String, String?> {
        // A file inside an earlier directory is ours, even after that install's config entry is gone.
        val left = files("").keys.filter { key ->
            val value = base[key]
            value != null && "/../" !in "$value/" && previous.any { value.startsWith("$it/") }
        }
        val old = previous.firstOrNull { base[config] == "$it/jitter-trial.conf" }
            ?: return if (left.isEmpty()) base else base - left
        val out = (base - left).toMutableMap()
        fun remove(key: String, item: String, separator: String) {
            val tokens = out[key]?.split(separator) ?: return
            if (item !in tokens) return
            val rest = tokens.filter { it != item }
            if (rest.isEmpty()) out.remove(key) else out[key] = rest.joinToString(separator)
        }
        remove(paths, old, ":")
        remove(explicit, old, ":")
        remove(layers, name, ",")
        files(old).forEach { (key, value) -> if (out[key] == value) out.remove(key) }
        return out
    }

    /**
     * The guest overlays games[id] on shared, including nulls. For a list override,
     * prepend only Zero to that game's value. A null clears all inherited entries.
     * Preserve the original maps on conflicts so stock launch remains possible.
     * With log, the layer writes to LOG_FILE in directory instead of /dev/null.
     */
    fun merge(shared: Map<String, String?>, games: Map<String, Map<String, String?>>,
              directory: String, attach: Boolean, previous: List<String> = emptyList(),
              game: String? = null, log: Boolean = false): Merged {
        val sharedBase = clean(shared, previous)
        val gameBase = games.mapValues { (id, values) ->
            if (game == null || id == game) clean(values, previous) else values
        }
        val base = Merged(sharedBase, gameBase)
        if (!attach) return base
        val owned = files(directory, log)
        // The log has two values of ours in this directory. The one for the other position of
        // the switch, beside this directory's config entry, is an earlier launch of this
        // install. clean() cannot remove it when the caller does not list this directory.
        val other = files(directory, !log).getValue(output)
        fun add(given: Map<String, String?>, global: Boolean): Map<String, String?>? {
            val input = if (given[config] == owned[config] && given[output] == other)
                given + (output to owned[output]) else given
            if (owned.any { (k, v) -> k in input && input[k] != v }) return null
            if (input[disable]?.split(',')?.any { it.trim() in blocked } == true)
                return null
            if (!global && paths !in input && layers !in input && input[explicit].isNullOrEmpty()) return input
            val out = input.toMutableMap()
            fun prepend(key: String, item: String, separator: String) {
                val value = input[key]
                out[key] = if (value.isNullOrEmpty()) item else
                    (listOf(item) + value.split(separator).filter { it != item }).joinToString(separator)
            }
            if (global || paths in input) prepend(paths, directory, ":")
            // An explicit search path takes precedence over the additive path.
            if (!input[explicit].isNullOrEmpty()) prepend(explicit, directory, ":")
            if (global || layers in input) prepend(layers, name, ",")
            if (global) out.putAll(owned)
            if (out.values.any { it != null && (it.length > 8192 || '\u0000' in it) }) return null
            return out
        }
        val merged = add(sharedBase, true)
        if (merged == null) {
            // A title can explicitly clear or replace the conflicting shared value.
            if (game == null) return base.copy(conflict = true)
            val row = gameBase[game] ?: return base.copy(conflict = true)
            val effective = sharedBase + row
            val scoped = add(effective, true) ?: return base.copy(conflict = true)
            val changes = scoped.filter { (key, value) -> value != effective[key] }
            return base.copy(games = gameBase + (game to (row + changes)))
        }
        val scoped = gameBase.mapValues { (id, values) ->
            if (game != null && game != id) values
            else add(values, false) ?: return base.copy(conflict = true)
        }
        return Merged(merged, scoped)
    }
}
