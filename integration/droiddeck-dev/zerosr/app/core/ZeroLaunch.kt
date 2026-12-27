package com.droiddeck.launcher.session.zero

/** Keep APK extraction out of the stock and GPU-only paths. */
internal object ZeroPayload {
    private fun workers(arch: String?, sr: Boolean, ratios: List<Int>, heights: List<Int>): Set<String> {
        if (!sr && heights.isEmpty()) return emptySet()
        require(arch == "v73" || arch == "v81")
        val root = if (arch == "v81") "v81/workers" else "workers"
        return buildSet {
            if (sr) {
                add("$root/sr/libQnnHtpV${arch!!.drop(1)}Skel.so")
                for (ratio in ratios) add("$root/sr/ctx/zerosr${ratio}_opt3.ctx")
            }
            for (h in heights) add("$root/$h/libresident_skel.so")
        }
    }

    fun select(probe: ZeroProbe, arch: String?, assets: Collection<String>): Set<String> {
        // The fractional graph is built at runtime. Fixed SR needs the
        // 1.5× context. Only the paired check also needs a 1080p owner.
        val ratios = if (probe == ZeroProbe.FEATURES || probe == ZeroProbe.KNOTS) emptyList() else listOf(15)
        val names = workers(arch, probe.sr, ratios, listOfNotNull(probe.fgHeight))
        require(assets.containsAll(names))
        return names
    }

    fun select(settings: ZeroSettings, arch: String?, assets: Collection<String>): Set<String> {
        val ratios = if (settings.useNpuKnots) emptyList() else listOf(15, 20)
        val names = workers(arch, settings.sr == "npu", ratios,
            if (settings.fg == "neuron") listOf(720, 1080) else emptyList()).toMutableSet()
        if (settings.wantsLayer) {
            for (prefix in listOf("", "glibc/")) {
                names.add(prefix + "libVkLayer_thor_jitter_trial.so")
                names.add(prefix + "VkLayer_thor_jitter_trial.json")
            }
        }
        require(assets.containsAll(names))
        return names
    }
}

/** The UI may outlive a title or a complete session. Apply to the exact revision it displayed. */
internal class ZeroConflict : IllegalStateException("Settings changed. Reload the panel and try again.")

/**
 * Protect the one-shot guest launch environment. A delayed response must not
 * release a newer Steam request, even when both launches name the same game.
 * Keep this lock out of file operations and the host's environment monitor.
 */
internal class ZeroLaunchGate {
    enum class Status { NONE, PUBLISHED, FAILED }
    class Ticket(val session: ZeroSession, val deadline: Long?)

    private var pending: Ticket? = null
    private var owner: ZeroSession? = null
    private var result = Status.NONE

    @Synchronized fun reset() {
        pending = null
        owner = null
        result = Status.NONE
    }

    @Synchronized fun begin(who: ZeroSession, now: Long): Ticket {
        owner = who
        result = Status.NONE
        return Ticket(who, now + 2500L).also { pending = it }
    }

    /** A normal DD publish already holds the store monitor and can serve a queued request. */
    @Synchronized fun ordinary(who: ZeroSession): Ticket? {
        val request = pending
        if (request?.deadline != null) return request.takeIf { it.session == who }
        result = Status.NONE
        owner = who
        return Ticket(who, null).also { pending = it }
    }

    @Synchronized fun waiting(now: Long): Boolean {
        val deadline = pending?.deadline ?: return false
        if (now < deadline) return true
        pending = null
        result = Status.FAILED
        return false
    }

    @Synchronized fun active(token: Ticket, who: ZeroSession, now: Long): Boolean {
        waiting(now)
        return pending === token && token.session == who
    }

    @Synchronized fun complete(token: Ticket, now: Long, status: Status) {
        if (!active(token, token.session, now)) return
        result = status
        pending = null
    }

    /** Check again after JSON generation. Do not hold the gate across the host's write. */
    fun commit(token: Ticket, status: Status, who: () -> ZeroSession, now: () -> Long, write: () -> Unit) {
        if (!active(token, who(), now())) return
        var outcome = Status.FAILED
        try {
            write()
            if (token.session == who()) outcome = status
        } finally {
            complete(token, now(), outcome)
        }
    }

    @Synchronized fun status(who: ZeroSession, now: Long): Status {
        waiting(now)
        return if (owner == who) result else Status.NONE
    }
}
