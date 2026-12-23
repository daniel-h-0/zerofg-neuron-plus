package com.droiddeck.launcher.ui

import android.content.Context
import android.content.pm.PackageManager
import android.util.Log
import com.droiddeck.launcher.lab.LabOverlay
import java.io.File
import java.security.MessageDigest
import java.util.zip.ZipFile

/** Only the supported Lab classloader reaches this code. No changes to base app files. */
object ZeroRuntime {
    private const val PKG = "com.droiddeck.zerolab.runtime.v2"
    private const val SIGNER = "@SIGNER@"
    private const val VERSION = 2L
    // One version code may serve multiple DD installations or worker builds.
    // The signed manifest binds the overlay to its exact native payload.
    private const val RUNTIME_ID = "@RUNTIME_ID@"
    private var lib: File? = null
    private var apk: File? = null
    private var loading = false
    private var loaded = false
    @Volatile private var failure = "Restart DroidDeck to load the signed Zero runtime"

    @Synchronized fun attach(context: Context) {
        if (loaded || lib != null || LabOverlay.active == null) return
        runCatching {
            val info = context.packageManager.getPackageInfo(PKG, PackageManager.GET_SIGNING_CERTIFICATES)
            val signing = checkNotNull(info.signingInfo)
            check(!signing.hasMultipleSigners() && info.longVersionCode == VERSION)
            check(info.versionName == RUNTIME_ID) { "This runtime belongs to a different Zero Lab build" }
            val cert = signing.signingCertificateHistory.last().toByteArray()
            val sha = MessageDigest.getInstance("SHA-256").digest(cert).joinToString("") { "%02x".format(it) }
            check(sha == SIGNER) { "Unexpected Zero runtime signature" }
            val app = checkNotNull(info.applicationInfo)
            val so = File(app.nativeLibraryDir)
            check(File(so,"libdroiddeckwayland.so").isFile)
            apk = File(app.sourceDir)
            lib = so
        }.onFailure {
            failure = "Zero runtime missing or incompatible. Install the matching runtime and restart."
            Log.w("ZeroLab",failure,it)
        }
    }

    @JvmStatic @Synchronized fun load() {
        // JNI_OnLoad resolves WaylandCompositor, which has its own static initializer.
        if (loaded || loading) return
        loading = true
        try {
            val so = lib
            if (so != null) {
                try {
                    System.load(File(so,"libdroiddeckwayland.so").absolutePath)
                    loaded = true
                    Log.i("ZeroLab","Signed runtime loaded")
                    return
                } catch (e: UnsatisfiedLinkError) {
                    failure = "Compositor unavailable. Turn off this Lab build in Updates."
                    Log.e("ZeroLab",failure,e)
                    lib = null
                }
            }
            // Preserve normal DroidDeck operation if the companion has gone away.
            // No Zero config is published and no alternate Zero engine is selected.
            System.loadLibrary("droiddeckwayland")
            loaded = true
        } finally {
            loading = false
        }
    }

    fun libraryDir(): File {
        load()
        return checkNotNull(lib) { failure }
    }
    fun asset(name: String): ByteArray {
        libraryDir()
        return ZipFile(checkNotNull(apk)).use { z ->
            z.getInputStream(checkNotNull(z.getEntry("assets/zero/" + name))).use { it.readBytes() }
        }
    }

}
