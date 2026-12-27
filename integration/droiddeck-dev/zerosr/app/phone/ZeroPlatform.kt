package com.droiddeck.launcher.session.zero

import android.content.Context
import java.io.File

/** The installable build owns a separate application ID and data directory. */
internal object ZeroPlatform {
    const val name = "DroidDeck " + ZeroAssets.phoneLabel + " · DD " + ZeroAssets.build
    const val lab = false
    const val displayFilter = true
    const val folder = "jitter-trial"

    fun requireRuntime(context: Context) {
        check(File(context.applicationInfo.nativeLibraryDir, "libdroiddeckwayland.so").isFile)
    }
    fun libraryDir(context: Context): File = File(context.applicationInfo.nativeLibraryDir)
    fun asset(context: Context, name: String): ByteArray =
        context.assets.open("zero/$name").use { it.readBytes() }
}
