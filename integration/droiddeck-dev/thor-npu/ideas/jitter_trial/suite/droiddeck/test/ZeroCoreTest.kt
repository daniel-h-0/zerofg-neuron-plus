package com.droiddeck.launcher.session.zero

/** Plain JVM entrypoint. Neither Android nor an active NPU is required. */
private fun String.fields(): Map<String, String> {
    val lines = trimEnd().lines()
    return lines.associate {
        check(it.count { c -> c == '=' } == 1)
        it.substringBefore('=') to it.substringAfter('=')
    }.also { check(it.size == lines.size) }
}

private fun settingsTest() {
    val base = ZeroSettings.defaults
    check(base.encode().compositor.fields()["enable"] == "0")
    check(base.encode().compositor.fields()["fg"] == "ui")
    check(!base.wantsLayer && !base.usesNpu)
    check(ZeroSettings.disabled.encode().compositor.fields()["fg"] == "off")
    check(base.entries().size == ZeroKey.entries.size)
    var cases = 0
    for (profile in ZeroPreset.entries) {
        val cfg = profile.settings()
        check(cfg.usesNpu == profile.usesNpu)
        check(cfg.resolve(true) == cfg)
        check(cfg.resolve(false) == if (profile.usesNpu) ZeroSettings.disabled else cfg)
        for (key in ZeroKey.entries) {
            check(key.initial in key.values)
            check(key.values.toSet().size == key.values.size)
            check(runCatching { cfg.with(key, "1\nfg=gpu") }.isFailure)
            for (value in key.values) {
                val s = cfg.with(key, value)
                val restored = ZeroSettings.decode(s.entries())
                check(s == restored && s.hashCode() == restored.hashCode())
                check(s == ZeroSettings.decode(s.profile()))
                val (c, l) = s.encode()
                val comp = c.fields()
                val layer = l.fields()
                check(comp["fg"] == s.fg)
                check(comp["grid"] == if (s.sr == "hybrid") "off" else s.sr)
                check(comp["fg_force_mult"] == if (s.forcedGeneration) s[ZeroKey.MULTIPLIER] else "0")
                if (s.paired) check(comp["npu_sync"] == "0")
                val timing = s[ZeroKey.SCHEDULE]
                check(comp["early_fold"] == when {
                    !s.paired -> null
                    timing == "normal" -> "0"
                    else -> "1"
                })
                check(comp["same_source"] == if (s.paired && timing in listOf("current", "parallel")) "1" else null)
                check(comp["async_source"] == if (s.paired && timing == "parallel") "1" else null)
                check((comp["temporal"] == "1") == (layer["mode"] == "spirv"))
                check((layer["arm"] == "1") == s.wantsLayer)
                check(layer["pattern"] in listOf("off", "rgss4", "grid2x2"))
                if (!s.wantsLayer || !s.requestsJitter) {
                    check(layer["pattern"] == "off" && comp["temporal_detail"] == "0")
                    check(layer["queue_us"] == "0")
                }
                if (!s.paired) check(layer["queue_us"] == "0")
                if (!s.wantsLayer) check(layer["pace_fps"] == "0")
                if (layer["pattern"] != "rgss4") check(comp["auto_skip_taa"] == "0")
                if (s.usesNpu) {
                    val blocked = s.resolve(false).encode().compositor.fields()
                    check(blocked["fg"] == "off" && blocked["enable"] == "0" && blocked["grid"] == "off")
                }
                cases++
            }
        }
    }
    for (bad in listOf("1\nfg=gpu", "nan", "0.401", "1e3", "")) {
        check(runCatching { ZeroSettings.decode(base.entries() + ("sharp" to bad)) }.isFailure)
    }
    check(runCatching { ZeroSettings.decode(base.entries() - "mult") }.isFailure)
    val pair = ZeroPreset.PAIRED_60.settings()
    val prior = pair.profile() - "early_fold"
    check(ZeroSettings.decode(prior) == pair)
    check(ZeroSettings.decode(prior + ("early_fold" to "1"))[ZeroKey.SCHEDULE] == "early")
    check(runCatching { ZeroSettings.decode(pair.entries() + ("early_fold" to "1")) }.isFailure)
    check(runCatching { ZeroSettings.decode(prior + ("npu_schedule" to "1")) }.isFailure)
    check(runCatching { ZeroSettings.decode(prior - "queue_us") }.isFailure)
    check(runCatching { ZeroSettings.decode(prior + ("early_fold" to "2")) }.isFailure)
    check(ZeroSettings.decode(prior + ("early_fold" to "1"), legacy = true)[ZeroKey.SCHEDULE] == "normal")
    check(runCatching { ZeroSettings.decode(base.entries() + ("bogus" to "1")) }.isFailure)
    for (old in listOf("halton8", "diag2")) {
        val recovered = ZeroSettings.decode(mapOf("sr" to "npu", "pattern" to old), true, false)
        check(recovered.usesNpu && !recovered.wantsLayer && recovered[ZeroKey.PATTERN] == "off")
        check(recovered[ZeroKey.LAYER] == "never")
    }
    val capped = base.with(ZeroKey.CAP, "45")
    check(capped.wantsLayer && capped.encode().layer.fields()["pace_fps"] == "45")
    check(capped.encode().layer.fields()["mode"] == "off")
    val omitted = base.with(ZeroKey.LAYER, "never")
    check(!ZeroPreset.AUTO.settings(omitted).wantsLayer)
    check(ZeroPreset.AUTO.settings().encode().layer.fields()["queue_us"] == "25000")
    check(ZeroPreset.STOCK.settings(ZeroPreset.AUTO.settings()) == base)
    println("PASS settings cases=$cases")
}

private fun focusTest() {
    val queued = ZeroSession(true, "new", ZeroScope.from("game:123"))
    val confirmed = ZeroFocus("new", 123, false)
    val client = confirmed.copy(steamId = null)
    check(ZeroFocus.paused(queued, true, null))
    check(ZeroFocus.paused(queued, true, client))
    check(ZeroFocus.paused(queued, true, confirmed.copy(sessionId = "old")))
    check(ZeroFocus.paused(queued, true, confirmed.copy(steamId = 321)))
    check(ZeroFocus.paused(queued, true, confirmed.copy(pip = true)))
    check(ZeroFocus.paused(queued, false, confirmed.copy(pip = true)))
    check(!ZeroFocus.paused(queued, true, confirmed))
    check(!ZeroFocus.paused(queued.copy(scope = null), true, confirmed))
    check(!ZeroFocus.paused(queued, false, client))
    check(!ZeroFocus.paused(queued.copy(running = false), true, null))
    for (s in ZeroPreset.entries.map { it.settings() } + ZeroSettings.defaults) {
        val label = ZeroSummary.sessionEngine(s, false, true)
        val stopped = ZeroSummary.sessionEngine(s, true, true)
        if (s.fg == "ui") check(label == null && stopped == null)
        else if (s.fg == "off") check(label == "Off" && stopped == "Off")
        else {
            check(label == "${ZeroSummary.fg(s.fg)} ×${s[ZeroKey.MULTIPLIER]}" && stopped == "Paused")
            if (s.usesNpu) check(ZeroSummary.sessionEngine(s.resolve(false), false, false) == "Off · NPU unavailable")
        }
        val idle = ZeroFocus.files(s, true)
        val live = ZeroFocus.files(s, false)
        check(live == s.encode() && live.layer == idle.layer)
        val keys = idle.compositor.fields()
        check(keys["enable"] == "0" && keys["fg_force_mult"] == "0")
        check(keys["fg"] == if (s.fg == "ui") "ui" else "off")
    }
    val report = ZeroSummary.report("Test", 33, "SM8550", "v73", true,
        ZeroPreset.AUTO.settings(), ZeroLive(), emptyMap(), paused = true)
    check("Status · Paused outside gameplay" in report)
    println("PASS Steam focus, PiP, stale launches and pre-launch layer configuration")
}

private fun profileTest() {
    val global = ZeroPreset.GPU.settings()
    val title = ZeroPreset.PAIRED_40.settings()
    val key = checkNotNull(ZeroScope.from("program:/private/path/game.exe"))
    check(key.fileKey.matches(Regex("[a-f0-9]{64}")) && !key.desktop)
    check(key == ZeroScope.from("program:/private/path/game.exe"))
    check(key != ZeroScope.from("game:/private/path/game.exe"))
    check(ZeroScope.from("desktop")!!.desktop)
    check(ZeroScope.from("program:") == null && ZeroScope.from("game") == null)
    val state = ZeroSnapshot(ZeroSession(true, "one", key), mapOf(ZeroTarget.GENERAL to global))
    check(state.selection(ZeroTarget.TITLE) == global && !state.hasOverride)
    val own = state.change(ZeroTarget.TITLE, title).change(ZeroTarget.A, title)
    check(own.selection(own.active) == title && own.active == ZeroTarget.TITLE)
    val edited = own.change(ZeroTarget.GENERAL, ZeroSettings.disabled)
    check(edited.selection(edited.active) == title)
    val reset = edited.change(ZeroTarget.TITLE, null)
    check(reset.selection(reset.active) == ZeroSettings.disabled)
    check(reset.selection(ZeroTarget.A) == title && reset.active == ZeroTarget.GENERAL)
    val bad = state.copy(unreadable = setOf(ZeroTarget.TITLE))
    check(bad.hasOverride && bad.selection(bad.active) == ZeroSettings.disabled)
    check(runCatching { bad.change(ZeroTarget.TITLE, null) }.exceptionOrNull() is ZeroConflict)
    check(bad.change(ZeroTarget.TITLE, null, replace = true).selection(ZeroTarget.TITLE) == global)
    for (target in ZeroTarget.entries) {
        val damaged = state.copy(saved = emptyMap(), unreadable = setOf(target))
        check(damaged.needsConfirmation(target))
        check(runCatching { damaged.change(target, global) }.exceptionOrNull() is ZeroConflict)
        val repaired = damaged.change(target, global, replace = true)
        check(repaired.saved[target] == global && target !in repaired.unreadable)
        val slot = target == ZeroTarget.A || target == ZeroTarget.B
        check(repaired.needsConfirmation(target) == slot)
        if (slot) {
            check(runCatching { repaired.change(target, title) }.exceptionOrNull() is ZeroConflict)
            check(repaired.change(target, title, replace = true).saved[target] == title)
        }
    }
    val inherited = state.copy(saved = emptyMap(), unreadable = setOf(ZeroTarget.GENERAL))
    check(inherited.source(ZeroTarget.TITLE) == ZeroTarget.GENERAL)
    check(inherited.selection(ZeroTarget.TITLE) == ZeroSettings.disabled)
    val overridden = inherited.change(ZeroTarget.TITLE, title)
    check(overridden.selection(ZeroTarget.TITLE) == title && overridden.unreadable == inherited.unreadable)
    check(runCatching { overridden.change(ZeroTarget.TITLE, null, replace = true) }.exceptionOrNull() is ZeroConflict)
    val fixed = overridden.change(ZeroTarget.GENERAL, global, replace = true)
    check(fixed.change(ZeroTarget.TITLE, null).selection(ZeroTarget.TITLE) == global)
    val idle = state.copy(session = ZeroSession(false, null, null))
    check(runCatching { idle.change(ZeroTarget.TITLE, title) }.isFailure)
    check(runCatching { idle.change(ZeroTarget.GENERAL, null) }.isFailure)
    println("PASS profiles")
}

private fun environmentTest() {
    val paths = "VK_ADD_LAYER_PATH"
    val layers = "VK_LOADER_LAYERS_ENABLE"
    val name = "VK_LAYER_THOR_jitter_trial"
    val base = mapOf(paths to "/another", layers to "A,B", "EXTRA" to "keep", "UNSET" to null)
    val dir = "/files/zero"
    fun apply(values: Map<String, String?>, attach: Boolean, old: String? = null) =
        ZeroEnvironment.merge(values, emptyMap(), dir, attach, listOfNotNull(old))
    check(apply(base, false).shared === base)
    val layer = apply(base, true).shared
    check(layer[paths] == "$dir:/another" && layer[layers] == "$name,A,B")
    check(apply(layer, true).shared == layer)
    check(apply(layer, false, "/unrelated").shared == layer)
    check(apply(layer, false, dir).shared == base)
    val custom = layer + ("JITTER_TRIAL_LOG" to "/unrelated/output.log")
    check(apply(custom, false, dir).shared["JITTER_TRIAL_LOG"] == "/unrelated/output.log")
    check(apply(custom, true, dir).conflict)

    val overrides = mapOf(
        "1" to mapOf(paths to "/game:/game", layers to null, "EXTRA" to null),
        "2" to mapOf(paths to null, layers to "C,D", "VK_LAYER_PATH" to "/explicit"),
        "3" to mapOf("WINEDLLOVERRIDES" to "tabtip.exe=d"),
    )
    val original = overrides.mapValues { it.value.toMap() }
    val scoped = ZeroEnvironment.merge(base, overrides, dir, true, game = "1")
    check(!scoped.conflict && scoped.shared == layer)
    check(scoped.games.getValue("1") == mapOf(paths to "$dir:/game:/game", layers to name, "EXTRA" to null))
    check(scoped.games.getValue("2") === overrides.getValue("2"))
    val all = ZeroEnvironment.merge(base, overrides, dir, true)
    check(all.games.getValue("2") == mapOf(paths to dir, layers to "$name,C,D", "VK_LAYER_PATH" to "$dir:/explicit"))
    check(all.games.getValue("3") === overrides.getValue("3"))
    check(ZeroEnvironment.merge(all.shared, all.games, dir, true) == all)
    check(overrides == original && base[paths] == "/another")

    for ((key, prefix) in listOf(paths to dir, "VK_LAYER_PATH" to dir, layers to name)) {
        val limit = "x".repeat(8192 - prefix.length - 1)
        val exact = apply(base + (key to limit), true)
        check(!exact.conflict && exact.shared.getValue(key)!!.length == 8192)
        val tooLong = base + (key to limit + "x")
        check(apply(tooLong, true).let { it.conflict && it.shared == tooLong })
        val perGame = overrides + ("4" to mapOf(key to limit + "x"))
        val failed = ZeroEnvironment.merge(base, perGame, dir, true, game = "4")
        check(failed.conflict && failed.shared == base && failed.games == perGame)
        val other = ZeroEnvironment.merge(base, perGame, dir, true, game = "1")
        check(other.games == scoped.games + ("4" to perGame.getValue("4")) && !other.conflict)
        val cleared = ZeroEnvironment.merge(tooLong, mapOf("4" to mapOf(key to null)), dir, true, game = "4")
        check(!cleared.conflict && cleared.shared == tooLong)
        val restored = cleared.shared + cleared.games.getValue("4")
        check(restored.getValue(paths)!!.startsWith(dir) && restored.getValue(layers)!!.startsWith(name))
        check(restored.values.all { it == null || it.length <= 8192 })
    }
    for ((key, value) in listOf("JITTER_TRIAL_CONFIG" to null, "JITTER_TRIAL_SHM" to "/private",
            "VK_LOADER_LAYERS_DISABLE" to name, paths to "bad\u0000path")) {
        val conflict = mapOf("1" to mapOf(key to value))
        val result = ZeroEnvironment.merge(base, conflict, dir, true)
        check(result.conflict && result.shared == base && result.games == conflict)
    }
    check(ZeroEnvironment.game("game:384") == "384")
    check(ZeroEnvironment.game("game:-1") == "4294967295")
    check(ZeroEnvironment.game("game:" + ((3000000001uL shl 32) or 0x02000000uL)) == "3000000001")
    for (other in listOf(null, "desktop", "game:0", "game:4294967296", "game:+12", "program:/hidden"))
        check(ZeroEnvironment.game(other) == null)
    println("PASS scoped environment, nulls, size bounds, conflicts and cleanup")
}

private fun liveTest() {
    val sr = "S2 750 1280 720 1920 1080 3 23 30 29 28 15"
    val z = checkNotNull(ZeroLive.upscale(sr, 760))
    val timed = sr.replace("S2", "S3")
    check(ZeroLive.upscale("$timed 28 30 24", 760) == z.copy(split = 28, current = 30, timeline = 24))
    check(ZeroLive.upscale("$timed 0 0 0", 760) == z)
    for (invalid in listOf("31 30 30", "30 31 1", "29 30 30", "30 29 30", "30 30 -1", "29 30"))
        check(ZeroLive.upscale("$timed $invalid", 760) == null)
    check(ZeroLive.upscale(timed.replace("3 23", "1 23") + " 30 30 10", 760) == null)
    check(z.supported && z.temporal && z.strength && z.wantsDetail && !z.taaSkip)
    check(z.route == 3 && z.grid == 29 && z.locked == 28 && z.detail == 15)
    for (bad in listOf(null, "", "garbage", sr.dropLast(5), "$sr /data/game", sr.replace("750", "-1"),
            sr.replace("1280", "0"), sr.replace("23", "33"), sr.replace("29", "31"),
            sr.replace("15", "29"), sr.replace("23", "0"), sr.replace("720", "6".repeat(100)))) {
        check(ZeroLive.upscale(bad, 800) == null)
    }
    check(ZeroLive.upscale(sr, 749) == null && ZeroLive.upscale(sr, 2951) == null)
    check(ZeroLive.upscale(sr, 760, 751) == null && ZeroLive.upscale(sr, 760, 750) == z)
    val job = "N2 770 1080 70 30 26 60 52 5027"
    check(ZeroLive.neuron(job, 770)?.completed == 26)
    check(ZeroLive.neuron(job.replace("52", "60"), 770) == null)
    check(ZeroLive.neuron(job.replace("26", "31"), 770) == null)
    check(ZeroLive.neuron("N2 770 720 70 30 0 30 0 0", 770)?.generated == 0)
    val output = checkNotNull(ZeroLive.output("P2 800 0 502 30 30", 830))
    check(output.sourceRate == 60 && output.outputRate == 120 && !output.neuron)
    check(ZeroLive.output("P2 800 1 499 30 20", 830) == null)
    check(ZeroLive.output("P2 800 1 500 30 91", 830) == null)
    check(ZeroLive.output("P2 800 1 500 30 10", 830)?.neuron == true)

    val ledger = java.nio.ByteBuffer.allocate(416).order(java.nio.ByteOrder.LITTLE_ENDIAN)
    ledger.putInt(0, 2).putInt(4, 0x544a4954).putInt(8, 1).putInt(12, 1)
        .putInt(20, 1).putInt(32, 1280).putInt(36, 720).putInt(40, 719)
        .putLong(48, 0).putLong(56, 0).putLong(64, 1_000)
        .putInt(72, 0).putInt(76, 4).putInt(92, 100).putInt(376, 2)
    val bytes = ledger.array()
    check(ZeroLive.layer(bytes, 1000)?.draws == 100)
    check(ZeroLive.layer(bytes.copyOf(384), 1000)?.active == true)
    check(ZeroLive.layer(bytes, 999) == null && ZeroLive.layer(bytes, 3000000000L) == null)
    check(ZeroLive.layer(bytes.copyOf(383), 1000) == null)
    for ((i, v) in listOf(0 to 3, 8 to 2, 20 to 2, 32 to 0, 40 to 0, 72 to 4, 76 to 8,
            92 to 0, 376 to 4)) {
        val original = ledger.getInt(i)
        ledger.putInt(i, v)
        check(ZeroLive.layer(bytes, 1001) == null)
        ledger.putInt(i, original)
    }
    ledger.putInt(12, 0).putInt(92, 0)
    check(ZeroLive.layer(bytes, 1001)?.active == false)
    println("PASS bounded live records and phase ledger")
}

private fun meterTest() {
    val pair = ZeroPreset.PAIRED_60.settings()
    val meter = ZeroMeter(1000, 2_000_000_000L)
    fun read(end: Long, s: String, n: String, p: String, frame: Long, atNs: Long): ZeroLive {
        return ZeroLive(
            ZeroLive.Layer(1280, 722, true, 1, 1, frame, atNs, 912345),
            ZeroLive.upscale("S2 $end 1280 720 1920 1080 3 7 $s", end),
            ZeroLive.neuron("N2 $end 1080 70 $n", end),
            ZeroLive.output("P2 $end 2 $p", end),
        )
    }
    val before = read(999, "90 90 90 0", "30 30 30 30 6000", "500 30 30", 2, 1_000_000_000L)
    val partial = read(1125, "10 10 10 0", "30 30 30 30 6000", "500 30 30", 300, 2_010_000_000L)
    val a = read(1625, "25 24 25 0", "25 25 25 25 5000", "500 20 5", 330, 2_510_000_000L)
    val b = read(2625, "45 45 43 0", "7 5 7 5 9000", "1000 39 35", 390, 3_510_000_000L)
    val late = read(16001, "90 90 90 0", "30 30 30 30 6000", "500 30 30", 1_300, 17_000_000_001L)
    listOf(before, partial, a, a, b, b, late).forEach(meter::add)
    val result = checkNotNull(meter.finish(pair))
    val text = result.lines.joinToString("\n")
    check("60.00 Vulkan presents/s over 1.50 s" in text)
    check("Partial DroidDeck · 39.33 source → 66.00 output fps over 1.50 s" in text)
    check("40 generated for 59 sources" in text)
    check("69/70" in text && "68/70" in text)
    val timed = ZeroMeter(1000, 2_000_000_000L)
    val scheduledA = a.copy(sr = a.sr!!.copy(split = 22, current = 25, timeline = 21))
    val scheduledB = b.copy(sr = b.sr!!.copy(split = 44, current = 45, timeline = 42))
    listOf(partial, scheduledA, scheduledA, scheduledB).forEach(timed::add)
    check("Current source 70/70 · early start 66/70 · parallel 63/70" in
        checkNotNull(timed.finish(pair)).lines)
    check("30/32 pairs · 30/32 frames · 5.67 ms" in text)
    val report = ZeroSummary.report("Test", 33, "SM8550", "v73", true, pair, ZeroLive(),
        emptyMap(), samples = listOf(result, result, result))
    check("912345" !in report && "912345" !in a.toString())
    check(report.split("40 generated").size == 3)
    val empty = ZeroMeter(1000, 2_000_000_000L)
    listOf(before, partial, late).forEach(empty::add)
    check(checkNotNull(empty.finish(pair)).lines.isEmpty())
    for (changed in listOf(
        b.copy(layer = b.layer!!.copy(frame = 29)),
        b.copy(layer = b.layer!!.copy(w = 1279)),
        b.copy(layer = ZeroLive.Layer(1280, 722, true, 30, 1, 390, 3_510_000_000L, 721)),
        b.copy(output = b.output!!.copy(periodMs = 1250)),
        b.copy(output = b.output!!.copy(engine = ZeroLive.Engine.GPU)),
        b.copy(sr = b.sr!!.copy(route = 1)),
        b.copy(npu = b.npu!!.copy(mode = 64)),
    )) {
        val mixed = ZeroMeter(1000, 2_000_000_000L)
        mixed.add(a)
        mixed.add(changed)
        check(mixed.finish(pair) == null)
    }
    println("PASS timed windows, coverage gaps, weighted rates, source changes and redaction")
}

private fun launchTest() {
    val gate = ZeroLaunchGate()
    val first = ZeroSession(true, "session", ZeroScope.from("game:10"))
    val next = first.copy(scope = ZeroScope.from("game:11"))
    val stale = gate.begin(first, 0)
    val active = gate.begin(first, 0)
    val none = ZeroLaunchGate.Status.NONE
    val ok = ZeroLaunchGate.Status.PUBLISHED
    val failed = ZeroLaunchGate.Status.FAILED
    gate.complete(stale, 700, failed)
    check(gate.active(active, first, 701) && !gate.active(active, next, 709))
    check(gate.waiting(2499) && !gate.waiting(2500))
    check(!gate.active(active, first, 2501) && gate.status(first, 2501) == failed)
    gate.complete(active, 2502, ok)
    check(gate.status(first, 2503) == failed && gate.status(next, 2503) == none)

    var writes = 0
    val a = gate.begin(first, 3000)
    val b = gate.begin(next, 3200)
    gate.commit(a, ok, { first }, { 3210 }) { writes++ }
    gate.commit(b, ok, { next.copy(sessionId = "other") }, { 3230 }) { writes++ }
    check(writes == 0 && gate.waiting(3240) && gate.ordinary(first) == null)
    check(gate.ordinary(next) === b)
    gate.commit(b, ok, { next }, { 3300 }) {
        check(gate.status(next, 3300) == none)
        writes++
    }
    gate.complete(b, 3310, failed)
    check(writes == 1 && gate.status(next, 3310) == ok && !gate.waiting(3311))

    // A late worker must refuse publication even if the UI never polled the gate.
    val slow = gate.begin(next, 4000)
    gate.commit(slow, ok, { next }, { 6500 }) { error("late write") }
    check(gate.status(next, 6501) == failed)
    val broken = gate.begin(next, 7000)
    check(runCatching { gate.commit(broken, ok, { next }, { 7020 }) { error("disk full") } }.isFailure)
    check(gate.status(next, 7030) == failed)
    var clock = 8000L
    val writing = gate.begin(first, clock)
    gate.commit(writing, ok, { first }, { clock }) { clock += 2600 }
    check(gate.status(first, clock) == failed)
    val blocked = gate.begin(first, 11000)
    gate.commit(blocked, ok, { first }, { 11500 }) { gate.begin(next, 11600) }
    check(gate.waiting(11700) && gate.status(next, 11700) == none)
    gate.reset()
    val ordinary = checkNotNull(gate.ordinary(first))
    check(gate.active(ordinary, first, 99000) && !gate.waiting(99000))
    gate.commit(ordinary, ok, { first }, { 99500 }) { writes++ }
    check(writes == 2 && gate.status(first, 99500) == ok)

    val all = listOf("VkLayer_thor_jitter_trial.json", "libVkLayer_thor_jitter_trial.so") +
        listOf("", "v81/").flatMap { arch ->
            listOf("sr/ctx/zerosr15_opt3.ctx", "sr/ctx/zerosr20_opt3.ctx",
                "sr/libQnnHtpV" + (if (arch == "") "73" else "81") + "Skel.so",
                "1080/libresident_skel.so", "720/libresident_skel.so").map { arch+"workers/"+it }
        }
    for (preset in ZeroPreset.entries) {
        val settings = preset.settings()
        for (arch in listOf("v73", "v81")) {
            val names = ZeroPayload.select(settings, arch, all)
            check(names.none { it.startsWith(if (arch == "v73") "v81/" else "workers/") })
            check(names.count { "/sr/" in it } == if (settings.sr == "npu") 3 else 0)
            check(names.count { "resident_skel" in it } == if (settings.fg == "neuron") 2 else 0)
            check(names.count { "jitter_trial" in it } == if (settings.wantsLayer) 2 else 0)
            if (names.isNotEmpty()) check(runCatching { ZeroPayload.select(settings, arch, all - names.first()) }.isFailure)
        }
        check(runCatching { ZeroPayload.select(settings, null, all) }.isFailure == settings.usesNpu)
    }
    check(ZeroPayload.select(ZeroSettings.defaults, "v73", emptySet()).isEmpty())
    check(ZeroPayload.select(ZeroPreset.GPU_UPSCALE.settings(), null, emptySet()).isEmpty())
    println("PASS launch gate and scoped payloads")
}

private fun probeTest() {
    var attempts = 0
    check(ZeroInstallIssue.detect(false, true) { attempts++ } == ZeroInstallIssue.PROFILE && attempts == 0)
    check(ZeroInstallIssue.detect(true, false) {} == null)
    check(ZeroInstallIssue.detect(true, true) { error("signature") } == ZeroInstallIssue.LAB)
    check(ZeroInstallIssue.detect(true, false) { throw UnsatisfiedLinkError() } == ZeroInstallIssue.APP)
    val proof = "pair_check=1 samples=13299 verified=6 slot3=3 slot6=3"
    val ok = listOf("residual_layout_verified=2073600", "HTP ready 123 us + 0 us", proof, "PASS pairs=6")
    val privateLog = "/data/user/0/anything/0894342"
    check(ZeroVerdict.npu(0, ok).passed)
    for (line in ok) check(!ZeroVerdict.npu(0, ok - line).passed)
    for (line in ok) check(!ZeroVerdict.npu(0, ok + line).passed)
    for (bad in listOf(proof.dropLast(1), proof.replace("slot3=3 slot6=3", "slot3=0 slot6=6"),
            proof.replace("13299", "0"), proof.replace("verified=6", "verified=5"), proof.replace("check=1", "check=2"))) {
        check(!ZeroVerdict.npu(0, ok.map { if (it == proof) bad else it }).passed)
    }
    check(!ZeroVerdict.npu(0, ok.reversed()).passed)
    check(!ZeroVerdict.npu(0, ok + "FAIL: stale or empty SR output").passed)
    check(!ZeroVerdict.npu(0, ok + "FAIL: unexpected midpoint pixels").passed)
    check(!ZeroVerdict.npu(0, ok + "PASS pairs=1").passed)
    check(!ZeroVerdict.npu(1, ok).passed)
    for (stage in listOf("HTP ready", "HTP submit", "HTP completion", "residual layout mismatch")) {
        val rejected = ZeroVerdict.npu(1, listOf(privateLog, "FAIL: $stage"))
        check(!rejected.passed && privateLog !in rejected.message && "or residual" !in rejected.message)
    }
    val report = ZeroVerdict.npu(0, ok + privateLog + "local calls=7 reloads=0 losses=0")
    check(privateLog !in report.message && "calls=7" in report.message)
    val fields = "v code turnip api driver grid fg backend samples changed mid left right ms"
        .split(' ').zip(listOf(1, 0, 1, 13, 18, 3, 2, 1, 32400, 13564, 461, 1866, 1844, 352)).toMap()
    fun verdict(data: Map<String, Int>, exit: Int = 0) = ZeroVerdict.gpu(ZeroProbe.TURNIP, exit, data)
    check(verdict(fields).passed)
    val first = ZeroDriver("turnip-sdk36", true)
    val second = ZeroDriver("DD-Turnip_v1.7.0", false)
    val result = verdict(fields).copy(driver = first)
    val all = ZeroHistory(first).record(result).record(report)
    check(all.results.size == 2 && all.select(first) == all)
    val other = all.select(second)
    check(other.results == mapOf(ZeroProbe.NPU to report))
    check(other.record(result) == other)
    check(other.select(null).record(result).results == other.results)
    check(ZeroHistory(first).results.isEmpty())
    for (id in listOf("DD-Turnip_v1.2.0-thor", "turnip-sdk36", "turnip25.1.0", "turnip26.3.0-a6xx")) {
        check(ZeroDriver(id, false).label == id)
    }
    for (id in listOf(privateLog, "other import", "turnip25.1.0\nother", "DD-Turnip_v123456789")) {
        check(ZeroDriver(id, false).label == "Selected Turnip")
    }
    check(!ZeroVerdict.gpu(ZeroProbe.SYSTEM, 0, fields).passed)
    check(ZeroVerdict.gpu(ZeroProbe.SYSTEM, 0, fields + mapOf("driver" to 8, "turnip" to 0)).passed)
    for (key in fields.keys) check(!verdict(fields - key).passed)
    for (key in listOf("driver","turnip","samples","changed","fg","grid","backend"))
        check(!verdict(fields + (key to 0)).passed)
    for (code in 1..14) check(!verdict(fields + ("code" to code), code).passed)
    check(!verdict(fields + ("mid" to 1844)).passed)
    check(!verdict(fields + ("extra" to 1)).passed)
    val share = ZeroSummary.report("Zero", 33, "SM8550", "v73", false, ZeroPreset.AUTO.settings(),
        ZeroLive(), mapOf(ZeroProbe.NPU to report))
    check(privateLog !in share && "Status · NPU unavailable" in share && "No recent samples" in share)
    fun status(tag: ZeroNotice) = ZeroSummary.report("Test", 33, "SM8550", "v73", true,
        ZeroPreset.AUTO.settings(), ZeroLive(), emptyMap(), status = tag)
    check("Status · No game session" in status(ZeroNotice.READY))
    check("Status · Setup failed" in status(ZeroNotice.ASSET_ERROR))
    check("Status · Game environment unconfirmed" in status(ZeroNotice.REFRESH_ERROR))
    check("Saved profile unreadable" in status(ZeroNotice.PROFILE_ERROR))
    check("sr=" !in status(ZeroNotice.PROFILE_ERROR))
    println("PASS native check validation, malformed reports and redaction")
}

fun main() {
    launchTest()
    probeTest()
    liveTest()
    meterTest()
    settingsTest()
    profileTest()
    focusTest()
    environmentTest()
}
