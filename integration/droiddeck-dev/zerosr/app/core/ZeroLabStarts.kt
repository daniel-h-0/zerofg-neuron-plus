package com.droiddeck.launcher.session.zero

import java.io.File

/**
 * Keeps DroidDeck from turning the Lab off when Android starts it without a window.
 *
 * DroidDeck's LabOverlay adds one to [file] each time its main process starts, and deletes the file ten
 * seconds after a window opened. A third start in a row turns the Lab off. Android also starts the
 * process for a broadcast, such as another app's installation, or for a service. No window opens
 * then, so healthy starts add up to "did not start on it twice".
 *
 * A start without a window gives back only its own count. Crashed starts stay counted.
 * All calls come from the main thread.
 */
internal class ZeroLabStarts(private val file: File) {
    private var givenBack = 0
    private var windowOpened = false

    /** The app finished starting and no window has opened: put the count back as it was before this start. */
    fun quiet() {
        if (windowOpened || givenBack > 0) return
        val count = runCatching { file.readText() }.getOrNull()?.toIntOrNull() ?: return
        if (count in 1..2 && write(count - 1)) givenBack = count
    }

    /** Call before a window's own code runs. If it crashes, this start counts after all. */
    fun window() {
        if (windowOpened) return
        windowOpened = true
        if (givenBack > 0) write(givenBack)
    }

    /** One digit without a newline, as DroidDeck writes it. The Lab installer accepts nothing else. */
    private fun write(count: Int) = runCatching {
        if (count == 0) return@runCatching file.delete()
        val part = File(file.path + ".zero")
        part.writeText(count.toString())
        part.renameTo(file)
    }.getOrDefault(false)
}
