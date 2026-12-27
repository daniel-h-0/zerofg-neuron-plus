package com.droiddeck.launcher.session.zero

internal enum class ZeroProbe(val title: String, val sr: Boolean = false, val fgHeight: Int? = null) {
    NPU("NPU pair", sr = true, fgHeight = 1080),
    SR("NPU SR only", sr = true),
    FEATURES("NPU SR features at 75%", sr = true),
    KNOTS("ZeroSR NPU at 1365×767", sr = true),
    NEURON_720("Neuron+ 720p only", fgHeight = 720),
    NEURON_1080("Neuron+ 1080p only", fgHeight = 1080),
    TURNIP("Turnip"),
    SYSTEM("System GPU");

    companion object {
        // The offscreen probe in gpu/check.c has a higher minimum than the app.
        fun gpuSupported(api: Int) = api >= 28
        const val GPU_REQUIREMENT = "GPU checks require Android 9 (API 28) or newer."
    }

    val neural get() = sr || fgHeight != null

    // One independent child per request. A second size or engine cannot
    // make a completed check fail, or prevent another check from starting.
    fun neuralArgs(): List<String> = when (this) {
        NPU -> listOf("720", "3", "2", "6", "70")
        SR -> listOf("--sr")
        FEATURES -> listOf("--features")
        KNOTS -> listOf("--knots")
        NEURON_720, NEURON_1080 -> listOf("--neuron", fgHeight.toString())
        else -> error("GPU check")
    }
}

/** Share versioned DD labels only. Imported driver names may include personal information. */
internal data class ZeroDriver(val id: String, val bundled: Boolean) {
    val label get() = if (knownName.matches(id)) id else "Selected Turnip"

    companion object {
        private val knownName = Regex("""(?:DD-Turnip_v\d{1,3}(?:\.\d{1,3}){2}(?:-thor)?|turnip(?:\d{1,3}(?:\.\d{1,3}){2}(?:-a6xx)?|-sdk36))""")
    }
}

internal data class ZeroResult(
    val probe: ZeroProbe,
    val passed: Boolean,
    val message: String,
    val driver: ZeroDriver? = null,
    val elapsedMs: Long? = null,
)

/** Only this process retains verdicts. Changing drivers retires the old verdict. */
internal data class ZeroHistory(
    val driver: ZeroDriver? = null,
    val results: Map<ZeroProbe, ZeroResult> = emptyMap(),
) {
    fun select(value: ZeroDriver?) = if (driver == value) this else
        ZeroHistory(value, results - ZeroProbe.TURNIP)

    fun record(result: ZeroResult): ZeroHistory {
        if (result.probe == ZeroProbe.TURNIP && (driver == null || driver != result.driver)) return this
        return copy(results = results + (result.probe to result))
    }
}

/** Convert native results to a bounded, human-readable subset. No raw logs or paths. */
internal object ZeroVerdict {
    // Keep the last known checkpoint, never a path, vendor message or arbitrary suffix.
    // A checkpoint identifies progress only. It is never proof of a successful operation.
    private val startup = mapOf(
        "loader" to "QNN loader", "provider" to "QNN provider", "backend" to "QNN backend",
        "device" to "QNN device", "rpc" to "RPC memory interface", "hello" to "client handshake",
        "context_file" to "model file or system library", "metadata" to "model metadata",
        "restore" to "restore cached model", "graph" to "graph lookup", "tensor" to "tensor layout",
        "allocate" to "buffer allocation", "register" to "buffer registration", "ready" to "ready handshake",
    )

    private const val RESIDUAL = "residual_layout_verified=2073600"
    private const val FEATURES = "feature_layout_verified=9331200"
    private const val KNOTS = "knot_layout_verified=4187820"

    private fun lastStep(lines: List<String>): String {
        if (RESIDUAL in lines || FEATURES in lines || KNOTS in lines) return ""
        val step = lines.lastOrNull { it.startsWith("zero_sr_stage=") }
            ?.removePrefix("zero_sr_stage=")?.let(startup::get) ?: return ""
        return " · Last SR step: $step"
    }

    // A timeout or oversized report is always a failure. Inspect only complete
    // lines at the start of the file so a truncated log cannot invent a tag.
    fun interrupted(reason: String, log: java.io.File, probe: ZeroProbe = ZeroProbe.NPU): ZeroResult {
        if (!probe.sr) return ZeroResult(probe, false, reason)
        val step = runCatching {
            val bytes = ByteArray(65536)
            val size = log.inputStream().use { it.read(bytes) }
            if (size <= 0) "" else lastStep(String(bytes, 0, size, Charsets.UTF_8)
                .substringBeforeLast('\n', "").lines())
        }.getOrDefault("")
        return ZeroResult(probe, false, reason + step)
    }

    fun npu(code: Int, lines: List<String>, probe: ZeroProbe = ZeroProbe.NPU): ZeroResult {
        require(probe.neural)
        val expectedLayout = when (probe) {
            ZeroProbe.FEATURES -> FEATURES
            ZeroProbe.KNOTS -> KNOTS
            else -> RESIDUAL
        }
        val layout = lines.singleOrNull {
            it.startsWith("residual_layout_verified=") || it.startsWith("feature_layout_verified=") || it.startsWith("knot_layout_verified=")
        }
        val htp = lines.singleOrNull { it.startsWith("HTP ready ") }
            ?.takeIf { it.matches(Regex("""HTP ready \d{1,10} us \+ \d{1,10} us""")) }
        val proof = lines.singleOrNull {
            it.startsWith("pair_check=") || it.startsWith("neuron_check=") || it.startsWith("sr_check=") ||
                it.startsWith("feature_check=") || it.startsWith("knot_check=")
        }
        val pass = lines.singleOrNull { it.startsWith("PASS ") }
        val expectedProof = when (probe) {
            ZeroProbe.NPU -> "pair_check=1 samples=13299 verified=6 slot3=3 slot6=3"
            ZeroProbe.SR -> "sr_check=1 samples=13299 verified=6"
            ZeroProbe.FEATURES -> "feature_check=1 samples=4608 verified=6"
            ZeroProbe.KNOTS -> "knot_check=1 samples=2304 verified=6"
            else -> {
                val samples = if (probe.fgHeight == 720) 5640 else 13299
                "neuron_check=1 samples=$samples verified=6 slot3=3 slot6=3"
            }
        }
        val expectedPass = when (probe) {
            ZeroProbe.NPU -> "PASS pairs=6"
            ZeroProbe.SR -> "PASS sr=720"
            ZeroProbe.FEATURES -> "PASS features=810"
            ZeroProbe.KNOTS -> "PASS knots=767"
            else -> "PASS neuron=${probe.fgHeight}"
        }
        fun has(part: String) = lines.any { part in it }
        val error = when {
            has("FAIL: HTP adoption") -> "Could not attach the SR client"
            has("FAIL: HTP input") -> "No SR input buffer"
            has("FAIL: fixture open") || has("FAIL: fixture size") -> "Could not load the test frames"
            has("FAIL: HTP submit") -> "Could not submit the SR input"
            has("FAIL: HTP completion") -> "No completed SR response"
            has("FAIL: HTP output is not packed") || has("FAIL: residual layout mismatch") ->
                "Unexpected SR output layout"
            has("FAIL: knot layout mismatch") -> "Unexpected ZeroSR NPU output layout"
            has("FAIL: unexpected SR knots") -> "The ZeroSR NPU output did not follow the test pattern"
            has("FAIL: feature layout mismatch") -> "Unexpected SR feature layout"
            has("FAIL: stale or empty SR features") -> "The SR features were empty or did not change"
            has("FAIL: HTP ready") -> "SR worker did not become ready"
            has("FAIL: worker launch") -> "Could not start the NPU worker"
            has("FAIL: empty SR residual") || has("FAIL: stale or empty SR output") ->
                "The SR output was empty or did not change"
            has("FAIL: write lock") || has("FAIL: write unlock") ||
                has("FAIL: midpoint lock") || has("FAIL: midpoint unlock") ->
                "Could not access a Neuron+ frame buffer"
            has("FAIL: midpoint slot") -> "Unexpected Neuron+ output buffer"
            has("FAIL: unexpected midpoint pixels") -> "A generated frame did not match the moving test pattern"
            probe.sr && layout != expectedLayout -> when (probe) {
                ZeroProbe.FEATURES -> "SR startup or feature layout failed"
                ZeroProbe.KNOTS -> "ZeroSR NPU startup or output layout failed"
                else -> "SR startup or residual layout failed"
            }
            probe.sr && htp == null -> "No completed SR response"
            has("HVX handshake") -> if (probe.sr) "Neuron+ could not open alongside SR" else "Neuron+ could not open"
            has("HVX generation") -> "Neuron+ could not produce the midpoint"
            has("FAIL: owner drain") -> "The worker did not close cleanly"
            code != 0 || has("FAIL:") -> if (probe == ZeroProbe.NPU) "Paired output failed" else "Worker check failed"
            proof != expectedProof || pass != expectedPass || lines.indexOf(proof) > lines.indexOf(pass) ||
                (probe.sr && (lines.indexOf(layout) > lines.indexOf(htp) || lines.indexOf(htp) > lines.indexOf(proof))) ->
                "Incomplete image verification"
            else -> null
        }
        val stage = if (error != null && probe.sr) lastStep(lines) else ""
        val report = if (error != null) "$error (exit $code)$stage" else when (probe) {
            ZeroProbe.NPU -> "Verified 6 pairs at 720p → 1080p across both output buffers"
            ZeroProbe.SR -> "Verified the 720p → 1080p layout and 6 changing SR outputs"
            ZeroProbe.KNOTS -> "Verified neutral areas and 6 changing ZeroSR outputs at 1365×767"
            ZeroProbe.FEATURES -> "Verified 6 packed feature maps at 1440×810 for 1920×1080"
            else -> "Verified 6 midpoints at ${probe.fgHeight}p across both output buffers"
        }
        return ZeroResult(probe, error == null, report)
    }

    private val keys = "v code turnip api driver grid fg backend samples changed mid left right ms".split(' ').toSet()
    private val reasons = listOf(
        "Unexpected result", "Invalid test configuration", "GPU test timed out", "Vulkan loader unavailable",
        "Incompatible Vulkan device", "Selected Turnip driver did not load", "Grid Lite unsupported",
        "Vulkan command failed", "Image allocation failed", "GPU fence timed out", "Buffer check failed",
        "Grid Lite pixel check failed", "ZeroFG unavailable", "ZeroFG initialization failed",
        "ZeroFG midpoint generation or pixel check failed",
    )

    fun gpu(probe: ZeroProbe, exit: Int, values: Map<String, Int>): ZeroResult {
        require(!probe.neural)
        fun fail(reason: String) = ZeroResult(probe, false, reason)
        if (values.keys != keys || values.values.any { it < 0 } ||
            values["v"] != 1 || values["code"] != exit || exit !in reasons.indices ||
            values["turnip"] != (if (probe == ZeroProbe.TURNIP) 1 else 0)) {
            return fail("No valid GPU report (exit $exit)")
        }
        if (exit != 0 && exit != 12) return fail(reasons[exit])
        fun v(name: String) = values.getValue(name)
        if (probe == ZeroProbe.TURNIP && v("driver") != 18) return fail(reasons[5])
        // The v1 probe caps Vulkan at 1.3 and requires it for ZeroFG.
        val gridVerified = v("api") in 11..13 && v("grid") == 3 && v("samples") == 32400 &&
            v("changed") in 324..32400 && v("ms") <= 20000
        if (exit == 12) {
            val skipped = v("fg") == 0 && v("backend") == 0 && v("mid") == 0 && v("left") == 0 && v("right") == 0
            return fail(if (gridVerified && skipped) "ZeroFG unavailable after 3 verified Grid Lite renders" else reasons[exit])
        }
        if (!gridVerified || v("api") < 13 || v("fg") != 2 || v("backend") !in 1..2 ||
            v("mid") >= minOf(v("left"), v("right")) || v("left") !in 251..25500 || v("right") !in 251..25500) {
            return fail("Incomplete GPU pixel checks")
        }
        val engine = if (v("backend") == 1) "Auto" else "Compat"
        return ZeroResult(probe, true, "3 Grid Lite renders and 2 ZeroFG midpoints ($engine), 720p → 1080p")
    }
}
