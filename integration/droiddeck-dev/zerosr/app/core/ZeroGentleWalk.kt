package com.droiddeck.launcher.session.zero

import java.io.File
import java.io.IOException
import java.nio.file.FileVisitResult
import java.nio.file.Files
import java.nio.file.Path
import java.nio.file.SimpleFileVisitor
import java.nio.file.attribute.BasicFileAttributes

/**
 * Lists a game library again at about a tenth of the speed.
 *
 * DroidDeck lists the whole library after it has trimmed the file cache. On an SD card Android's storage service
 * does that work, on the game's cores, for most of a minute. Here every few milliseconds of work are followed by a
 * rest nine times as long. DroidDeck goes on using the list it has until this one is ready.
 */
internal class ZeroGentleWalk(
    private val active: () -> Boolean,
    private val clock: () -> Long = System::nanoTime,
    private val rest: (Long) -> Unit = { Thread.sleep(it / 1_000_000, (it % 1_000_000).toInt()) },
) {
    private var workSince = 0L
    private var owed = 0L

    /** The paths of the files of [minimum] bytes or more. Stops early once [active] says no. */
    fun list(root: File, minimum: Long): List<ByteArray> {
        val found = ArrayList<ByteArray>()
        val start = try {
            root.toPath().let { if (Files.isSymbolicLink(it)) it.toRealPath() else it }
        } catch (_: IOException) {
            return found
        }
        workSince = clock()
        owed = 0
        Files.walkFileTree(start, object : SimpleFileVisitor<Path>() {
            override fun preVisitDirectory(dir: Path, attrs: BasicFileAttributes) = next()
            override fun visitFile(file: Path, attrs: BasicFileAttributes): FileVisitResult {
                if (attrs.isRegularFile && attrs.size() >= minimum) found.add(file.toString().toByteArray())
                return next()
            }
            override fun visitFileFailed(file: Path, error: IOException) = next()
            override fun postVisitDirectory(dir: Path, error: IOException?) = FileVisitResult.CONTINUE
        })
        return found
    }

    private fun next(): FileVisitResult {
        val now = clock()
        val worked = now - workSince
        if (worked < WORK_NS) return FileVisitResult.CONTINUE
        if (!active()) return FileVisitResult.TERMINATE
        workSince = now
        owed += (worked * RESTS).coerceAtMost(LONGEST_REST_NS)
        if (owed <= 0) return FileVisitResult.CONTINUE
        rest(owed)
        workSince = clock()
        // Android may wake a background thread late (not seen on the Thor). That counts as rest for the next stretch of work.
        owed = (owed - (workSince - now)).coerceAtLeast(-LONGEST_REST_NS)
        return if (active()) FileVisitResult.CONTINUE else FileVisitResult.TERMINATE
    }

    private companion object {
        const val WORK_NS = 2_000_000L
        const val RESTS = 9
        // One slow answer of the card is waiting, not work.
        const val LONGEST_REST_NS = 100_000_000L
    }
}
