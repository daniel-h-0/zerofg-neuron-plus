package com.droiddeck.launcher.session.zero

internal enum class ZeroProbe(val title: String) {
    NPU("NPU pair"),
    TURNIP("Turnip"),
    SYSTEM("System GPU"),
}

/** Share versioned DD labels only. Imported driver names may include personal information. */
internal data class ZeroDriver(val id: String, val bundled: Boolean) {
    val label get() = if (knownName.matches(id)) id else "Selected Turnip"

    companion object {
        private val knownName = Regex("""(?:DD-Turnip_v\d{1,3}(?:\.\d{1,3}){2}(?:-thor)?|turnip(?:\d{1,3}(?:\.\d{1,3}){2}(?:-a6xx)?|-sdk36))""")
    }
}

internal data class ZeroResult(val probe: ZeroProbe, val passed: Boolean, val message: String, val driver: ZeroDriver? = null)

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

    private fun lastStep(lines: List<String>): String {
        if ("residual_layout_verified=2073600" in lines) return ""
        val step = lines.lastOrNull { it.startsWith("zero_sr_stage=") }
            ?.removePrefix("zero_sr_stage=")?.let(startup::get) ?: return ""
        return " · Last SR step: $step"
    }

    // A timeout or oversized report is always a failure. Inspect only complete
    // lines at the start of the file so a truncated log cannot invent a tag.
    fun interrupted(reason: String, log: java.io.File): ZeroResult {
        val step = runCatching {
            val bytes = ByteArray(65536)
            val size = log.inputStream().use { it.read(bytes) }
            if (size <= 0) "" else lastStep(String(bytes, 0, size, Charsets.UTF_8)
                .substringBeforeLast('\n', "").lines())
        }.getOrDefault("")
        return ZeroResult(ZeroProbe.NPU, false, reason + step)
    }

    fun npu(code: Int, lines: List<String>): ZeroResult {
        val layout = lines.singleOrNull { it.startsWith("residual_layout_verified=") } == "residual_layout_verified=2073600"
        val htp = lines.singleOrNull { it.startsWith("HTP ready ") }
            ?.matches(Regex("""HTP ready \d{1,10} us \+ \d{1,10} us""")) == true
        val proof = lines.singleOrNull { it.startsWith("pair_check=") }
        val pass = lines.singleOrNull { it.startsWith("PASS pairs=") }
        fun has(part: String) = lines.any { part in it }
        val counts = lines.singleOrNull {
            it.matches(Regex("""local calls=\d{1,8} reloads=\d{1,8} losses=\d{1,8}"""))
        }
        val error = when {
            has("FAIL: HTP adoption") -> "Could not attach the SR client"
            has("FAIL: HTP input") -> "No SR input buffer"
            has("FAIL: fixture open") || has("FAIL: fixture size") -> "Could not load the test frames"
            has("FAIL: HTP submit") -> "Could not submit the SR input"
            has("FAIL: HTP completion") -> "No completed SR response"
            has("FAIL: HTP output is not packed") || has("FAIL: residual layout mismatch") ->
                "Unexpected SR output layout"
            has("FAIL: HTP ready") -> "SR worker did not become ready"
            has("FAIL: worker launch") -> "Could not start the NPU worker"
            has("FAIL: stale or empty SR output") -> "The SR output was empty or did not change"
            has("FAIL: unexpected midpoint pixels") -> "A generated frame did not match the moving test pattern"
            !layout -> "SR startup or residual layout failed"
            !htp -> "No completed SR response"
            has("HVX handshake") -> "Neuron+ could not open alongside SR"
            has("HVX generation") -> "Neuron+ could not produce the midpoint"
            code != 0 || has("FAIL:") -> "Paired output failed"
            proof != "pair_check=1 samples=13299 verified=6 slot3=3 slot6=3" ||
                pass != "PASS pairs=6" || lines.indexOf(proof) > lines.indexOf(pass) -> "Incomplete image verification"
            else -> null
        }
        val stage = if (error != null) lastStep(lines) else ""
        val report = if (error == null) "Verified 6 pairs at 720p → 1080p across both output buffers" else "$error (exit $code)$stage"
        return ZeroResult(ZeroProbe.NPU, error == null, listOfNotNull(report, counts).joinToString("\n"))
    }

    private val keys = "v code turnip api driver grid fg backend samples changed mid left right ms".split(' ').toSet()
    private val reasons = listOf(
        "Unexpected result", "Invalid test configuration", "GPU test timed out", "Vulkan loader unavailable",
        "Incompatible Vulkan device", "Selected Turnip driver did not load", "Grid Lite unsupported",
        "Vulkan command failed", "Image allocation failed", "GPU fence timed out", "Buffer check failed",
        "Grid Lite pixel check failed", "ZeroFG unavailable", "ZeroFG initialization failed",
        "Midpoint pixel check failed",
    )

    fun gpu(probe: ZeroProbe, exit: Int, values: Map<String, Int>): ZeroResult {
        require(probe != ZeroProbe.NPU)
        fun fail(reason: String) = ZeroResult(probe, false, reason)
        if (values.keys != keys || values.values.any { it < 0 } ||
            values["v"] != 1 || values["code"] != exit || exit !in reasons.indices ||
            values["turnip"] != (if (probe == ZeroProbe.TURNIP) 1 else 0)) {
            return fail("No valid GPU report (exit $exit)")
        }
        if (exit != 0) return fail(reasons[exit])
        fun v(name: String) = values.getValue(name)
        if (probe == ZeroProbe.TURNIP && v("driver") != 18) return fail(reasons[5])
        if (v("api") !in 11..19 || v("grid") != 3 || v("fg") != 2 || v("backend") !in 1..2 ||
            v("samples") != 32400 || v("changed") !in 324..32400 || v("ms") > 20000 ||
            v("mid") >= minOf(v("left"), v("right")) || v("left") !in 251..25500 || v("right") !in 251..25500) {
            return fail("Incomplete GPU pixel checks")
        }
        val engine = if (v("backend") == 1) "Auto" else "Compat"
        return ZeroResult(probe, true, "Passed 3 Grid Lite renders and 2 ZeroFG midpoints ($engine) at 720p → 1080p")
    }
}
