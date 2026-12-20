package com.droiddeck.launcher.session.zero

import android.content.Context
import android.util.AtomicFile
import org.json.JSONObject
import java.io.File
import java.security.MessageDigest

/**
 * Called under the controller's writer lock. V1 JSON files remain intact for
 * downgrade. New profiles are separate from DroidDeck's screen effect choices.
 */
internal class ZeroStorage(private val context: Context) {
    private companion object {
        val taa = ZeroTaaEpoch()
    }

    val directory = File(context.filesDir, ZeroPlatform.folder)
    fun issue() = ZeroInstallIssue.detect(directory.absolutePath == ZeroAssets.root, ZeroPlatform.lab) {
        ZeroPlatform.requireRuntime(context)
    }
    private val profiles = File(directory, "profiles-v2")
    // Never publish files over the older Lab's runtime or change its saved choices.
    private val previousDirectory = if (ZeroPlatform.lab) File(context.filesDir, "zero-lab") else directory
    private val legacy by lazy { context.getSharedPreferences("zero_lab", Context.MODE_PRIVATE) }

    private fun path(session: ZeroSession, target: ZeroTarget): File = File(profiles, when (target) {
        ZeroTarget.TITLE -> "title-" + requireNotNull(session.scope).fileKey + ".json"
        ZeroTarget.GENERAL -> "general.json"
        ZeroTarget.A -> "A.json"
        ZeroTarget.B -> "B.json"
    })

    private fun previous(target: ZeroTarget): File? = when (target) {
        ZeroTarget.TITLE -> null
        ZeroTarget.GENERAL -> File(previousDirectory, "current.json")
        else -> File(previousDirectory, target.name + ".json")
    }

    private fun exists(file: File) = file.exists() || File(file.path + ".bak").isFile

    fun read(session: ZeroSession, slots: Boolean = true): ZeroSnapshot {
        val saved = mutableMapOf<ZeroTarget, ZeroSettings>()
        val unreadable = mutableSetOf<ZeroTarget>()
        val versions = mutableMapOf<ZeroTarget, String>()
        val retired = mutableSetOf<ZeroTarget>()
        for (target in ZeroTarget.entries) {
            if (target == ZeroTarget.TITLE && session.scope == null) continue
            if (!slots && target in listOf(ZeroTarget.A, ZeroTarget.B)) continue
            val current = path(session, target)
            val migrate = !exists(current)
            val file = if (migrate) previous(target)?.takeIf(::exists) else current
            var content: String? = null
            try {
                // V1 preloaded the layer by default. A fresh install still uses Auto.
                val inject = when {
                    !migrate -> null
                    file != null || (target == ZeroTarget.GENERAL && legacy.contains("inject")) ->
                        legacy.getBoolean("inject", true)
                    else -> null
                }
                if (file == null) {
                    if (target == ZeroTarget.GENERAL && inject != null) {
                        saved[target] = ZeroSettings.decode(emptyMap(), legacy = true, oldInject = inject)
                    }
                    continue
                }
                content = readSmall(file)
                val json = JSONObject(content)
                val settings = if (migrate) json else {
                    require(json.get("version") == 2 && json.length() == 2)
                    json.getJSONObject("settings")
                }
                val raw = settings.keys().asSequence().associateWith { settings.get(it) as String }
                if (migrate) {
                    require(raw.keys.containsAll(listOf("sr", "fg")))
                    if (raw["pattern"] in listOf("halton8", "diag2")) retired.add(target)
                }
                saved[target] = ZeroSettings.decode(raw, migrate, inject)
            } catch (_: Exception) {
                unreadable.add(target)
                if (file != null) {
                    // Keep revision evidence only. Never store raw future settings in the snapshot.
                    val stamp = content?.let {
                        MessageDigest.getInstance("SHA-256").digest(it.toByteArray()).joinToString("") { b -> "%02x".format(b) }
                    } ?: "${file.lastModified()}:${file.length()}"
                    versions[target] = "$migrate:$stamp"
                }
            }
        }
        return ZeroSnapshot(session, saved, unreadable, retired, versions)
    }

    fun save(session: ZeroSession, target: ZeroTarget, value: ZeroSettings?) {
        val file = path(session, target)
        if (value == null) {
            require(target == ZeroTarget.TITLE)
            AtomicFile(file).delete()
            check(!exists(file))
        } else {
            val json = JSONObject().put("version", 2).put("settings", JSONObject(value.profile()))
            write(file, json.toString().toByteArray())
        }
    }

    private fun readSmall(file: File): String =
        AtomicFile(file).openRead().bufferedReader(Charsets.UTF_8).use { reader ->
            val buffer = CharArray(4097)
            var n = 0
            while (n < buffer.size) {
                val count = reader.read(buffer, n, buffer.size - n)
                if (count <= 0) break
                n += count
            }
            require(n <= 4096)
            String(buffer, 0, n)
        }

    private fun write(file: File, bytes: ByteArray) {
        val atomic = AtomicFile(file)
        if (exists(file) && file.length() == bytes.size.toLong() &&
            runCatching { atomic.readFully().contentEquals(bytes) }.getOrDefault(false)) return
        check(file.parentFile!!.isDirectory || file.parentFile!!.mkdirs())
        val stream = atomic.startWrite()
        try {
            stream.write(bytes)
            atomic.finishWrite(stream)
        } catch (e: Exception) {
            atomic.failWrite(stream)
            throw e
        }
        // AtomicFile can log a failed rename without throwing on some releases.
        check(file.isFile && file.length() == bytes.size.toLong() && atomic.readFully().contentEquals(bytes))
    }

    fun install(names: Collection<String>) {
        check(directory.absolutePath == ZeroAssets.root)
        ZeroPlatform.requireRuntime(context)
        for (name in names) {
            val hash = ZeroAssets.hashes.getValue(name)
            val data = ZeroPlatform.asset(context, name)
            val actual = MessageDigest.getInstance("SHA-256").digest(data).joinToString("") { "%02x".format(it) }
            check(actual == hash)
            write(File(directory, name.removePrefix("v81/")), data)
        }
    }

    /**
     * The compositor starts before the guest gets its environment. Its first
     * draw must not inherit work from a previous process. Only touch the
     * generated compositor settings here, never profiles, layer or assets.
     */
    fun parkPreviousCompositor() {
        taa.select(false)
        val target = File(directory, "compositor.conf")
        if (!exists(target)) return
        val prior = runCatching { readSmall(target) }.getOrNull()
        val useHost = prior?.lineSequence()?.filter { it.startsWith("fg=") }?.singleOrNull() == "fg=ui"
        val idle = (if (useHost) ZeroSettings.defaults else ZeroSettings.disabled).encode().compositor
        if (prior != idle) write(target, idle.toByteArray())
    }

    fun publish(settings: ZeroSettings, paused: Boolean = false) {
        val compositor = File(directory, "compositor.conf")
        val layer = File(directory, "jitter-trial.conf")
        if (settings.same(ZeroSettings.defaults) && !exists(compositor) && !exists(layer)) return
        val epoch = taa.select(settings.detectTaa)
        val files = ZeroFocus.files(settings, paused, epoch)
        write(compositor, files.compositor.toByteArray())
        write(layer, files.layer.toByteArray())
        if (epoch == 0) File(directory, "auto-skip.state").delete()
    }
}
