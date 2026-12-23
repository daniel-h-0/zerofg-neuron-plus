package com.droiddeck.launcher.ui

import android.content.Context
import android.util.AtomicFile
import com.droiddeck.launcher.session.UpscaleComponent
import org.json.JSONObject
import java.io.File
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.security.MessageDigest
import java.util.concurrent.TimeUnit

internal typealias SettingsMap = Map<String, String>

internal object ZeroLab {
    private val assets = mapOf(
        "VkLayer_thor_jitter_trial.json" to "14833accf3ad700a61643f5f92c77c69cec221f66b2df637c8abff7dee80f076",
        "libVkLayer_thor_jitter_trial.so" to "1bb0e8e9605b20bb90d10c7b77a5e8dc55d1fefc7169f941c077fe1444ef3b67",
        "v81/workers/1080/libresident_skel.so" to "b719908ec7125d54a4e2f9e7a7f526ddf782094a5d6edd2edf11cf9e6fdf0fed",
        "v81/workers/720/libresident_skel.so" to "0096d4a3a572add8601c0d348a7714c0edc306a84c9a1b103b15e46db1cbce0f",
        "v81/workers/sr/ctx/zerosr15_opt3.ctx" to "9ebcc7cde0e6ea1e6a0c8ee90113a268845e1f6e4a1e3b07f28311a4060e0f0d",
        "v81/workers/sr/ctx/zerosr20_opt3.ctx" to "24f842e9b04ca024c35a7e5194308c71778682a123df2da99b8d0d7358f89e46",
        "v81/workers/sr/libQnnHtpV81Skel.so" to "7e7f3400b302d023e406b6f2581950ce4e6c456a0f460167fb3cae3c232c6610",
        "workers/1080/libresident_skel.so" to "18c30fc67288d57239d9f138a92274d1740d43235074798fbedbb42b447da0e3",
        "workers/720/libresident_skel.so" to "b448235479c0922e95b28e7908dd5d129534c46fc929a584eaa0c7e05238b613",
        "workers/sr/ctx/zerosr15_opt3.ctx" to "a4b78992f0be3a9b7722312fbbb587e709c117c0d836e8800f5a161b0505f546",
        "workers/sr/ctx/zerosr20_opt3.ctx" to "6492834c64512770b8d193c18fa6bcf8a50df448e96caeb11e3e28cebfc9032d",
        "workers/sr/libQnnHtpV73Skel.so" to "e62cfd3e822b8a4ac06350f419912180ac4a3f2d3538e09e62874dfcedb92c44",
    )
    private const val layerName = "VK_LAYER_THOR_jitter_trial"
    val defaults = linkedMapOf(
        "sr" to "off", "mode" to "1", "sharp" to "0.40", "grid_strength" to "1.0",
        "phase_lag" to "0", "sign" to "1", "auto_skip_taa" to "1", "sigma_inv" to "7.0",
        "static_thresh" to "0.008", "motion_lo" to "0.012", "motion_hi" to "0.032",
        "cam_lo" to "0.22", "cam_hi" to "0.38", "npu_sync" to "0",
        "fg" to "ui", "mult" to "2", "neuron_mode" to "70",
        "neuron_workers" to "4", "neuron_corner" to "1", "pattern" to "off",
        "pace_fps" to "0", "queue_us" to "0", "flip_y" to "auto", "w_guard" to "1",
        "require_depth" to "1", "require_depth_state" to "1", "auto_skip_upscale" to "1",
        "auto_skip_scaled" to "1",
    )
    private val layerKeys = defaults.keys.dropWhile { it != "pattern" }.toSet()
    fun preset(sr: String, fg: String, cap: String = "0", wait: String = "0") =
        defaults + mapOf("sr" to sr, "fg" to fg, "pattern" to if (sr == "off") "off" else "rgss4",
            "pace_fps" to cap, "queue_us" to wait)

    val presets = linkedMapOf(
        "DroidDeck" to defaults, "All off" to preset("off", "off"),
        "Paired 60" to preset("npu", "neuron", "60", "25000"),
        "Paired 40" to preset("npu", "neuron", "40"),
        "Adaptive" to preset("npu", "neuron", "0", "25000"),
        "Lite + N+" to preset("lite", "neuron"), "Lite + GPU" to preset("lite", "gpu"),
        "HTP + GPU" to preset("npu", "gpu"), "HTP only" to preset("npu", "off"),
        "N+ only" to preset("off", "neuron"), "Neuron Light" to preset("hybrid","neuron"),
        "Paired uncapped" to preset("npu","neuron"),
    )

    fun directory(c: Context) = File(c.filesDir, "jitter-trial")
    fun loadLayer(c: Context) = c.getSharedPreferences("zero_lab",0).getBoolean("inject",true)
    fun setLoadLayer(c: Context, enabled: Boolean) {
        c.getSharedPreferences("zero_lab",0).edit().putBoolean("inject",enabled).apply()
    }
    fun capable() = Phone.available()

    private fun write(file: File, bytes: ByteArray) {
        if (file.isFile && file.length() == bytes.size.toLong() && file.readBytes().contentEquals(bytes)) return
        file.parentFile!!.mkdirs()
        val af = AtomicFile(file)
        val stream = af.startWrite()
        try {
            stream.write(bytes)
            af.finishWrite(stream)
        } catch (e: Exception) {
            af.failWrite(stream)
            throw e
        }
    }

    @Volatile private var staged = false
    @Synchronized fun stage(c: Context) {
        if (staged) return
        val dir = directory(c)
        check(dir.absolutePath == "/data/user/0/com.droiddeck.launcher.zero/files/jitter-trial") {
            "Use Android's primary user for this build."
        }
        assets.forEach { (name, hash) ->
            val relative = Phone.destination(name) ?: return@forEach
            val bytes = c.assets.open("zero/" + name).use { it.readBytes() }
            val sha = MessageDigest.getInstance("SHA-256").digest(bytes).joinToString("") { "%02x".format(it) }
            check(sha == hash) { "Damaged asset " + name }
            write(File(dir, relative), bytes)
        }
        staged = true
    }

    fun read(c: Context, slot: String = "current"): SettingsMap? {
        val file = File(directory(c), slot + ".json")
        if (!file.exists()) return null
        val obj = JSONObject(file.readText())
        return defaults.mapValues { (k,v) -> obj.optString(k,v).also {
            require(it.matches(Regex("[-.a-z0-9]{1,16}")))
        } }
    }

    @Synchronized fun save(c: Context, slot: String, s: SettingsMap) {
        require(slot in listOf("A","B","current"))
        write(File(directory(c), slot+".json"), JSONObject(s).toString().toByteArray())
    }

    fun encode(s: SettingsMap): Pair<String,String> {
        val enabled = s["sr"] != "off"
        val grid = if (s["sr"] == "hybrid") "off" else s.getValue("sr")
        val comp = buildString {
            appendLine("enable=" + if (enabled) 1 else 0)
            appendLine("grid=" + grid)
            appendLine("fg_force_mult=" + if (s["fg"] in listOf("gpu","neuron")) s["mult"] else "0")
            for (k in defaults.keys - layerKeys - setOf("sr","mult")) appendLine(k + "=" + s.getValue(k))
            appendLine("dump_frames=0")
        }
        val layer = buildString {
            appendLine("arm=1")
            appendLine("mode=" + if (enabled && s["pattern"] != "off") "spirv" else "off")
            for (k in layerKeys) {
                val value = when {
                    k == "queue_us" && (grid != "npu" || s["pattern"] == "off") -> "0"
                    k == "pattern" && !enabled -> "off"
                    else -> s.getValue(k)
                }
                appendLine(k + "=" + value)
            }
            appendLine("log_every=0")
        }
        return comp to layer
    }

    private fun publish(c: Context, s: SettingsMap) {
        val (comp, layer) = encode(s)
        val dir = directory(c)
        write(File(dir, "compositor.conf"), comp.toByteArray())
        write(File(dir, "jitter-trial.conf"), layer.toByteArray())
    }

    @Synchronized fun apply(c: Context, s: SettingsMap) {
        stage(c)
        val prior = read(c) ?: defaults
        if (s["fg"] == "neuron" || s["sr"] == "npu") check(capable()) {
            "No matching FastRPC access. Choose Lite + GPU."
        }
        try {
            publish(c, s)
            if (s["auto_skip_taa"] == "0") File(directory(c),"auto-skip.state").delete()
            save(c, "current", s)
        } catch (e: Exception) {
            publish(c, prior)
            throw e
        }
    }

    @Synchronized fun environment(c: Context, base: Map<String,String?>): Map<String,String?> {
        try {
            stage(c)
            val saved = read(c) ?: defaults
            val npu = saved["fg"] == "neuron" || saved["sr"] == "npu"
            publish(c, if (npu && !capable()) presets.getValue("All off") else saved)
        } catch (e: Exception) {
            android.util.Log.e("ZeroLab", "Could not prepare the layer", e)
            return base
        }
        if (!loadLayer(c)) return base
        val dir = directory(c).absolutePath
        fun join(k: String, v: String, sep: String) =
            (listOf(v) + base[k].orEmpty().split(sep)).filter { it.isNotBlank() }.distinct().joinToString(sep)
        return base + mapOf(
            "VK_ADD_LAYER_PATH" to join("VK_ADD_LAYER_PATH", dir, ":"),
            "VK_LOADER_LAYERS_ENABLE" to join("VK_LOADER_LAYERS_ENABLE", layerName, ","),
            "JITTER_TRIAL_CONFIG" to dir + "/jitter-trial.conf",
            "JITTER_TRIAL_LOG" to "/dev/null",
            "JITTER_TRIAL_SHM" to dir + "/jitter-state.bin",
            "JITTER_TRIAL_AUTOSKIP" to dir + "/auto-skip.state",
        )
    }

    private fun recent(file: File) = file.isFile && System.currentTimeMillis() - file.lastModified() in 0..2000
    fun status(c: Context): String {
        val dir = directory(c)
        val lines = mutableListOf<String>()
        val ledger = File(dir,"jitter-state.bin")
        if (recent(ledger)) runCatching {
            val bytes = ByteArray(384)
            RandomAccessFile(ledger, "r").use { it.readFully(bytes) }
            val buf = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
            val seq = buf.getInt(0)
            val frame = buf.getLong(48)
            val at = 56 + ((frame and 7L).toInt() * 40)
            if (seq != 0 && seq % 2 == 0 && seq == buf.getInt(376) &&
                buf.getInt(4) == 0x544a4954 && buf.getInt(8) == 1 && buf.getLong(at) == frame) {
                val state = if (buf.getInt(12) and 1 == 1) "active" else "idle"
                lines.add("Vulkan  " + buf.getInt(32) + "×" + buf.getInt(36) +
                    "   frame " + frame + "   jitter " + state + "   draws " + buf.getInt(at+36))
            }
        }
        for (name in listOf("sr.live","fg.live")) {
            val f = File(dir,name)
            if (recent(f) && f.length() in 1L..200L) lines.add(f.readText())
        }
        return if (lines.isEmpty()) "Waiting for game frames" else lines.joinToString("\n")
    }

    @Synchronized fun probe(c: Context): String {
        stage(c)
        check(capable()) { "No matching FastRPC access." }
        check(status(c) == "Waiting for game frames") { "Close the game before testing." }
        System.loadLibrary("droiddeckwayland")
        val exe = File(c.applicationInfo.nativeLibraryDir, "libzerocheck.so")
        val out = File(c.cacheDir, "zero-test.txt")
        val p = ProcessBuilder(exe.absolutePath, "720","3","2","6","70")
            .directory(c.cacheDir).redirectErrorStream(true).redirectOutput(out).start()
        if (!p.waitFor(25, TimeUnit.SECONDS)) {
            p.destroyForcibly()
            error("Worker test timed out")
        }
        val lines = out.readLines()
        return Phone.verdict(p.exitValue(), lines)
    }
}
