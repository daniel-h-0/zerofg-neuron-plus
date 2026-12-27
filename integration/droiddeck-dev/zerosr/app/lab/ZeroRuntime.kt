package com.droiddeck.launcher.ui

import android.app.Activity
import android.app.Application
import android.content.Context
import android.content.pm.PackageManager
import android.os.Bundle
import android.os.Looper
import android.util.Log
import com.droiddeck.launcher.lab.LabOverlay
import com.droiddeck.launcher.session.zero.ZeroLabStarts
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
    private var watching = false
    @Volatile private var failure = "Restart DroidDeck to load the signed Zero runtime"

    /** App.onCreate calls this in DroidDeck's processes, before any window opens. */
    fun started(context: Context) {
        attach(context)
        runCatching { watchStarts(context.applicationContext as Application) }
            .onFailure { Log.w("ZeroLab", "Background starts stay counted", it) }
    }

    private fun watchStarts(app: Application) {
        if (watching || LabOverlay.active == null || Application.getProcessName() != app.packageName) return
        watching = true
        val starts = ZeroLabStarts(File(LabOverlay.root(app), "starts"))
        app.registerActivityLifecycleCallbacks(object : Application.ActivityLifecycleCallbacks {
            override fun onActivityPreCreated(activity: Activity, savedInstanceState: Bundle?) = starts.window()
            override fun onActivityCreated(activity: Activity, savedInstanceState: Bundle?) = Unit
            override fun onActivityStarted(activity: Activity) = Unit
            override fun onActivityResumed(activity: Activity) = Unit
            override fun onActivityPaused(activity: Activity) = Unit
            override fun onActivityStopped(activity: Activity) = Unit
            override fun onActivitySaveInstanceState(activity: Activity, outState: Bundle) = Unit
            override fun onActivityDestroyed(activity: Activity) = Unit
        })
        // Idle means App.onCreate returned and what it left for the main thread is done. Android may end a start
        // without a window a few seconds in, and then it would stay counted, so nothing is waited for.
        Looper.myQueue().addIdleHandler { starts.quiet(); false }
    }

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

    @Synchronized fun hasFilter() = lib != null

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
