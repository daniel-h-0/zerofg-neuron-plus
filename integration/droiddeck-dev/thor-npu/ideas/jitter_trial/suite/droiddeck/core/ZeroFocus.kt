package com.droiddeck.launcher.session.zero

/**
 * A queued Steam title is sufficient to prepare the Vulkan layer, but the
 * compositor is already drawing the Steam client at that point. Only a
 * current focus result from DroidDeck's installed-game check can start
 * Zero on that surface. Keep the two decisions independent.
 */
internal data class ZeroFocus(
    val sessionId: String,
    val steamId: Long?,
    val pip: Boolean,
) {
    private val title = steamId?.takeIf { it > 0 }?.let { ZeroScope.from("game:$it") }

    companion object {
        fun paused(session: ZeroSession, steam: Boolean, focus: ZeroFocus?): Boolean {
            if (!session.running) return false
            val current = focus?.takeIf { it.sessionId == session.sessionId }
            if (current?.pip == true) return true
            if (!steam) return false
            val active = current?.title ?: return true
            return session.scope != null && session.scope != active
        }

        fun files(settings: ZeroSettings, paused: Boolean, taaEpoch: Int? = null): ZeroFiles {
            val files = settings.encode(taaEpoch)
            if (!paused) return files
            // Preserve DroidDeck's own selection when it owns generation.
            // An explicitly selected Zero engine must never switch to it.
            val idle = if (settings.fg == "ui") ZeroSettings.defaults else ZeroSettings.disabled
            return files.copy(compositor = idle.encode().compositor)
        }
    }
}
