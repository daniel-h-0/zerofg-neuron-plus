package com.droiddeck.launcher.session.zero

import java.io.File

/**
 * Runs background work on the cores that games leave free.
 *
 * DroidDeck lists the whole game library again after it has trimmed the file cache. On an SD card Android's storage
 * service does most of that work, at its own priority but on the cores of the thread that asks. On the Thor's three
 * small cores a full-speed list makes Skyrim wait for a core about as often as no list does. Resting in between, as
 * up to Zero 11, took ten times as long and made more waits in total.
 */
internal class ZeroFreeCores(
    /** DroidDeck's "Game cores" setting, such as 3,4,5,6,7. Empty if games may use every core. */
    private val games: () -> String,
    /** What single games have in its place. Which game runs is not known here. */
    private val single: () -> Collection<String>,
    private val affinity: () -> ByteArray?,
    private val bind: (ByteArray) -> Int,
    private val cpus: File = File("/sys/devices/system/cpu"),
) {
    /** For the log: the cores the last [run] was bound to, as the kernel has them. Empty if it was not bound. */
    var note = ""
        private set

    fun <T> run(work: () -> T): T {
        note = ""
        val mask = runCatching { mask() }.getOrNull()
        if (mask == null || bind(mask) != 0) return work()
        try {
            note = ", on cores " + (affinity()?.let(::cores)?.sorted()?.joinToString(",") ?: "unknown")
            return work()
        } finally {
            // Every core, not the old mask: Android may have moved DroidDeck to another set, and the kernel keeps to that.
            bind(ByteArray(mask.size) { -1 })
        }
    }

    private fun mask(): ByteArray? {
        val now = affinity() ?: return null
        val free = choose(cores(now), ranges(games()), single().flatMapTo(HashSet(), ::ranges), capacities())
        if (free.isEmpty()) return null
        return ByteArray(now.size).also { for (core in free) it[core / 8] = (it[core / 8].toInt() or (1 shl core % 8)).toByte() }
    }

    /** How fast each core is compared with the others. Empty unless the kernel says it for all of them. */
    private fun capacities(): Map<Int, Int> {
        val all = cpus.list().orEmpty().mapNotNull { CPU.matchEntire(it)?.groupValues?.get(1)?.toInt() }
        val known = all.mapNotNull { core ->
            runCatching { File(cpus, "cpu$core/cpu_capacity").readText().trim().toInt() }.getOrNull()?.takeIf { it > 0 }?.let { core to it }
        }
        return if (known.size == all.size) known.toMap() else emptyMap()
    }

    companion object {
        private val CPU = Regex("cpu([0-9]{1,3})")
        private val RANGE = Regex("([0-9]{1,3})(?:-([0-9]{1,3}))?")

        /**
         * The cores games are kept off, or the small ones if games may use every core. Never one that a single game
         * was given. Of several sizes the slowest: nothing waits for this work. Empty if there are none.
         */
        fun choose(allowed: Set<Int>, games: Set<Int>, single: Set<Int>, capacity: Map<Int, Int>): Set<Int> {
            // Less than half the fastest core: a game needs the middle one of three sizes.
            val fastest = capacity.values.maxOrNull() ?: 0
            val unused = if (games.isEmpty()) allowed.filter { core -> capacity[core]?.let { it * 2 < fastest } == true }
                else allowed - games
            val free = unused.toSet() - single
            if (free.any { it !in capacity }) return free
            val slowest = free.minOfOrNull(capacity::getValue)
            return free.filterTo(HashSet()) { capacity[it] == slowest }
        }

        /** Reads 0,1,2 and 0-2. DroidDeck ignores a list with a part it cannot read, so this does too. */
        fun ranges(list: String): Set<Int> {
            val cores = HashSet<Int>()
            for (part in list.replace(" ", "").split(',')) {
                val (first, last) = RANGE.matchEntire(part)?.destructured ?: return emptySet()
                cores += first.toInt()..last.ifEmpty { first }.toInt()
            }
            return cores
        }

        private fun cores(mask: ByteArray) = (0 until mask.size * 8).filterTo(HashSet()) { mask[it / 8].toInt() shr it % 8 and 1 == 1 }
    }
}
