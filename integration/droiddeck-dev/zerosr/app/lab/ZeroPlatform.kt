package com.droiddeck.launcher.session.zero

import android.content.Context
import com.droiddeck.launcher.ui.ZeroRuntime
import java.io.File

/** Official DD keeps its own library and settings. Only the signed companion supplies assets. */
internal object ZeroPlatform {
    const val name = "Zero Lab 02 · DD " + ZeroAssets.build
    const val lab = true
    val displayFilter get() = ZeroRuntime.hasFilter()
    const val folder = "zero-lab-02"

    fun requireRuntime(context: Context) {
        ZeroRuntime.attach(context)
        ZeroRuntime.libraryDir()
    }
    fun libraryDir(context: Context): File {
        requireRuntime(context)
        return ZeroRuntime.libraryDir()
    }
    fun asset(context: Context, name: String): ByteArray {
        requireRuntime(context)
        return ZeroRuntime.asset(name)
    }
}
