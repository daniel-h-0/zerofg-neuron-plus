package com.droiddeck.launcher.session.zero

import java.io.File
import java.io.IOException
import java.nio.file.DirectoryIteratorException
import java.nio.file.Files
import java.nio.file.LinkOption.NOFOLLOW_LINKS
import java.nio.file.Path
import java.nio.file.SecureDirectoryStream
import java.nio.file.attribute.BasicFileAttributeView

/**
 * Lists a game library again at about a tenth of the speed.
 *
 * DroidDeck lists the whole library after it has trimmed the file cache. On an SD card Android's storage service
 * does that work, on the game's cores, for most of a minute. Here every few milliseconds of work are followed by a
 * rest nine times as long. DroidDeck goes on using the list it has until this one is ready.
 *
 * Each file is looked up from its open folder, as DroidDeck's own walk does. By its full path the storage service
 * checks every folder above it again: 6.4 ms of CPU a file on the Thor's card, instead of 1.4.
 */
internal class ZeroGentleWalk(
    private val active: () -> Boolean,
    private val clock: () -> Long = System::nanoTime,
    private val rest: (Long) -> Unit = { Thread.sleep(it / 1_000_000, (it % 1_000_000).toInt()) },
) {
    private var workSince = 0L
    private var owed = 0L

    /**
     * The paths of the files of [minimum] bytes or more. Stops early once [active] says no.
     * Null if this system cannot look files up from an open folder (Android can).
     */
    fun list(root: File, minimum: Long): List<ByteArray>? {
        val found = ArrayList<ByteArray>()
        workSince = clock()
        owed = 0
        try {
            val start = root.toPath().let { if (Files.isSymbolicLink(it)) it.toRealPath() else it }
            Files.newDirectoryStream(start).use {
                if (it !is SecureDirectoryStream<Path>) return null
                inside(it, start, minimum, found)
            }
        } catch (_: IOException) {
            // A folder that is not there or cannot be read has no files for us.
        }
        return found
    }

    /** False once the walk is to stop. */
    private fun inside(folder: SecureDirectoryStream<Path>, path: Path, minimum: Long, found: MutableList<ByteArray>): Boolean {
        val entries = folder.iterator()
        while (true) {
            val name = try {
                if (!entries.hasNext()) return true
                entries.next().fileName
            } catch (_: DirectoryIteratorException) {
                return true
            }
            val file = try {
                folder.getFileAttributeView(name, BasicFileAttributeView::class.java, NOFOLLOW_LINKS).readAttributes()
            } catch (_: IOException) {
                null
            }
            if (file != null && file.isRegularFile && file.size() >= minimum)
                found.add(path.resolve(name).toString().toByteArray())
            if (!next()) return false
            if (file == null || !file.isDirectory) continue
            try {
                folder.newDirectoryStream(name, NOFOLLOW_LINKS).use {
                    if (!inside(it, path.resolve(name), minimum, found)) return false
                }
            } catch (_: IOException) {
                // Gone or unreadable: the rest of the library still counts.
            }
        }
    }

    private fun next(): Boolean {
        val now = clock()
        val worked = now - workSince
        if (worked < WORK_NS) return true
        if (!active()) return false
        workSince = now
        owed += (worked * RESTS).coerceAtMost(LONGEST_REST_NS)
        if (owed <= 0) return true
        rest(owed)
        workSince = clock()
        // Android may wake a background thread late (not seen on the Thor). That counts as rest for the next stretch of work.
        owed = (owed - (workSince - now)).coerceAtLeast(-LONGEST_REST_NS)
        return active()
    }

    private companion object {
        const val WORK_NS = 2_000_000L
        const val RESTS = 9
        // One slow answer of the card is waiting, not work.
        const val LONGEST_REST_NS = 100_000_000L
    }
}
