package com.droiddeck.launcher.session.zero

import android.content.Context
import android.os.SystemClock
import com.droiddeck.launcher.core.TarZst
import com.droiddeck.launcher.gpu.TurnipDriver
import com.droiddeck.launcher.session.SessionPrefs
import com.droiddeck.launcher.session.SessionState
import java.io.File
import java.nio.file.Files
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import org.json.JSONObject

internal object ZeroChecks {
    private val busy = AtomicBoolean()
    @Volatile private var process: Process? = null
    private val library = Regex("""(?:vulkan\.ad[0-9]{2}[0-9Xx]{2}|libvulkan[_-][A-Za-z0-9_-]+)\.so""")

    fun cancelForSession() {
        process?.destroyForcibly()
    }

    /** Pure inventory. Never call TurnipDriver.install() or switch the active driver. */
    fun drivers(context: Context): List<ZeroDriver> = runCatching {
        if (!ZeroDevice.gpuChecks) return emptyList()
        val manager = TurnipDriver(context)
        val selected = SessionPrefs.androidDriver(context)
        val known = TurnipDriver.BUNDLED.filterNot { "quest" in it }
        val device = manager.autoId()
        val imported = manager.enumerateImported().filter {
            (it == selected || it.startsWith("DD-Turnip_v")) && safeId(it) &&
                manager.libraryName(it)?.matches(library) == true
        }
        buildList {
            if (selected in imported || selected in known) add(ZeroDriver(selected, selected in known))
            if (device in known) add(ZeroDriver(device, true))
            for (id in imported.sortedDescending()) add(ZeroDriver(id, false))
        }.distinct()
    }.getOrDefault(emptyList())

    private fun safeId(id: String) =
        id.matches(Regex("""[A-Za-z0-9][A-Za-z0-9_.-]{0,127}""")) && ".." !in id

    // Only messages from this closed set may reach the shareable report.
    // Filesystem, loader and JSON exceptions can include private paths.
    private class Rejected(val reason: String) : Exception()

    private fun turnip(context: Context, choice: ZeroDriver, scratch: File, bin: File): List<String> {
        if (!safeId(choice.id) || choice !in drivers(context)) {
            throw Rejected("The Turnip selection changed. Select a driver and try again.")
        }
        val (dir, name) = if (choice.bundled) {
            val d = File(scratch.canonicalFile, "driver")
            if (!d.mkdir() || !TarZst.extractAsset(context, "graphics_driver/adrenotools-${choice.id}.tzst", d)) {
                throw Rejected("Could not unpack the bundled Turnip driver")
            }
            d to JSONObject(File(d, "meta.json").readText()).optString("libraryName", "")
        } else {
            val manager = TurnipDriver(context)
            val root = File(context.filesDir, "graphics_driver").canonicalFile
            val d = File(root, choice.id)
            if (d.canonicalFile != d || File(manager.driverPath(choice.id)).canonicalFile != d ||
                !manager.isInstalled(choice.id)) throw Rejected("The imported Turnip folder is unavailable")
            d to manager.libraryName(choice.id).orEmpty()
        }
        if (!library.matches(name)) throw Rejected("Unrecognized Vulkan driver filename")
        val so = File(dir, name)
        if (!so.isFile || so.canonicalFile != so) throw Rejected("The Turnip driver file is unavailable")
        return listOf("--turnip", dir.absolutePath, name, bin.absolutePath)
    }

    suspend fun run(context: Context, probe: ZeroProbe, driver: ZeroDriver? = null): ZeroResult {
        // Include setup, process startup and teardown on every result, including timeouts.
        val start = SystemClock.elapsedRealtime()
        val result = runProbe(context, probe, driver)
        return result.copy(elapsedMs = SystemClock.elapsedRealtime() - start)
    }

    private suspend fun runProbe(context: Context, probe: ZeroProbe, driver: ZeroDriver?): ZeroResult =
        withContext(Dispatchers.IO) {
            fun failed(why: String) = ZeroResult(probe, false, why)
            if (!probe.neural && !ZeroDevice.gpuChecks) return@withContext failed(ZeroProbe.GPU_REQUIREMENT)
            if (!busy.compareAndSet(false, true)) return@withContext failed("Another check is running")
            var scratch: File? = null
            var child: Process? = null
            var stage = "Could not prepare the runtime. Check installation and free space."
            try {
                if (SessionState.running || ZeroController.live(context).hasFrames) {
                    return@withContext failed("End the game session before running a check")
                }
                val neural = probe.neural
                if (neural && !ZeroDevice.available()) return@withContext failed("NPU access unavailable")
                ZeroController.prepareCheck(context, probe)
                val bin = ZeroPlatform.libraryDir(context)
                val work = Files.createTempDirectory(context.cacheDir.toPath(), "zero-probe-").toFile()
                scratch = work
                stage = "Could not read the selected driver"
                val args = when (probe) {
                    ZeroProbe.TURNIP -> turnip(context, driver ?: throw Rejected("Select a Turnip driver"), work, bin)
                    ZeroProbe.SYSTEM -> emptyList()
                    else -> probe.neuralArgs()
                }
                stage = "Could not launch the device check"
                val exe = File(bin, if (neural) "libzerocheck.so" else "libzerogpucheck.so")
                val out = File(work, "result")
                fun interrupted(reason: String) =
                    if (neural) ZeroVerdict.interrupted(reason, out, probe) else failed(reason)
                val builder = ProcessBuilder(listOf(exe.absolutePath) + args)
                    .directory(work).redirectErrorStream(true).redirectOutput(out)
                builder.environment().apply {
                    clear()
                    put("LD_LIBRARY_PATH", bin.absolutePath + ":/system/lib64:/vendor/lib64")
                    put("PATH", "/system/bin:/vendor/bin")
                    put("ANDROID_ROOT", "/system")
                    put("ANDROID_DATA", "/data")
                }
                currentCoroutineContext().ensureActive()
                if (SessionState.running) return@withContext failed("A game session started")
                val p = builder.start()
                child = p
                process = p
                stage = "Could not finish the device check"
                val deadline = SystemClock.elapsedRealtime() + if (neural) 25000L else 20000L
                while (!p.waitFor(100, TimeUnit.MILLISECONDS)) {
                    currentCoroutineContext().ensureActive()
                    if (SessionState.running) return@withContext failed("Stopped for a game session")
                    if (SystemClock.elapsedRealtime() > deadline) return@withContext interrupted("Check timed out")
                }
                if (SessionState.running) return@withContext failed("Stopped for a game session")
                if (out.length() !in 1..65536L) return@withContext interrupted("No usable result (exit ${p.exitValue()})")
                stage = "Invalid device check report"
                val lines = out.readLines()
                if (neural) ZeroVerdict.npu(p.exitValue(), lines, probe) else {
                    val json = lines.singleOrNull { it.startsWith("{") && it.endsWith("}") }
                        ?: return@withContext failed("No GPU report (exit ${p.exitValue()})")
                    val obj = JSONObject(json)
                    ZeroVerdict.gpu(probe, p.exitValue(), obj.keys().asSequence().associateWith { obj.get(it) as Int })
                }
            } catch (e: CancellationException) {
                throw e
            } catch (e: Rejected) {
                failed(e.reason)
            } catch (_: Exception) {
                failed(stage)
            } finally {
                process = null
                runCatching { child?.takeIf { it.isAlive }?.destroyForcibly()?.waitFor(1, TimeUnit.SECONDS) }
                runCatching { scratch?.deleteRecursively() }
                busy.set(false)
            }
        }
}
