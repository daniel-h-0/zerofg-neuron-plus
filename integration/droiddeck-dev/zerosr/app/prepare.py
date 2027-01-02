"""Prepare a disposable DroidDeck release build from a pinned source export."""
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import zipfile

from native import HERE, LAB_ROOT, ROOT, app_config, between, once
from lab.install import BASES, BASE_SHA as APK, COMMIT, CURRENT, LSFG4, PREVIOUS

PACKAGE = "com.droiddeck.launcher.zero"
# The side-by-side app, Lab input guard and exported frontend must agree.
PHONE_RELEASE = 13
PHONE_CODE = 34
PHONE_LABEL = f"Zero {PHONE_RELEASE:02}"
PHONE_VERSION = f"0.9.0-zero.{PHONE_RELEASE}"
PHONE_BADGE = f"package: name='{PACKAGE}' versionCode='{PHONE_CODE}' versionName='{PHONE_VERSION}'"
PHONE_APK = f"DroidDeck-Zero-{PHONE_RELEASE:02}-arm64.apk"
JAVA = "app/src/main/java/com/droiddeck/launcher/"
SO = "lib/arm64-v8a/"
WAYLAND = SO + "libdroiddeckwayland.so"
FG_PATCH = HERE / "gpu/zerofg-1e4b887c-clean-sync.patch"
FG_PIN = json.loads((HERE / "gpu/zerofg.json").read_text(encoding="utf-8"))
FLOW_SHA = FG_PIN["denseFlow"]
PLANE_IMPORT = "probed"  # DMA-BUF or Android buffers, chosen on the device


def build_revision(apk):
    """Only bases with current controls and packaging are build inputs."""
    revision = BASES.get(digest(apk))
    if revision not in (CURRENT, LSFG4):
        raise ValueError("publisher APK digest")
    return revision


def compositor_patch(revision):
    """DroidDeck's frame generation keeps changing: each base has its own hooks, except 8283f43 with c83d4bc's."""
    return f"droiddeck-{(COMMIT if revision == PREVIOUS else revision)[:7]}-jitter-sr.patch"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def verify_overlay(metadata, root=ROOT):
    """Bind the compositor to the current layer protocol, worker ABI, GPU shaders and app paths."""
    trial = HERE.parent
    compositor = trial / "compositor"
    sources = [*compositor.glob("*.h"), compositor / "framegen_neuron.cpp",
               compositor / compositor_patch(metadata["droiddeck"]), trial / "layer/jitter_shm.h",
               trial / "npu_sr/zsr_npu_proto.h", HERE / "zero_metrics.h", HERE / "zero_child.h"]
    expected = {p.name: digest(p) for p in sources}
    cfg = app_config(root, metadata)
    expected["zero_app_config.h"] = hashlib.sha256(cfg.encode()).hexdigest()
    actual = metadata["overlay"]
    for name, sha in expected.items():
        if actual.get(name) != sha:
            raise ValueError("compositor source changed after build: " + name)
    # These sources always carry both imports, so the receipt must claim them
    # and verify_pair can hold the linked library to it.
    if metadata.get("neuronPlaneImport") != PLANE_IMPORT:
        raise ValueError("build does not record its Neuron+ plane import")


def verify_pair(native, metadata):
    if "gpuFastDrop" in metadata or "gpuPacedGroups" in metadata:
        import runpy
        runpy.run_path(str(HERE / "gpu/fast_drop.py"))["verify"](native, metadata)
    if metadata.get("pairCheck") != digest(native / "libzerocheck.so"):
        raise ValueError("paired test program does not match the compositor build")
    for name in ("pair_probe.cpp", "pair_check.hpp", "private_child.hpp"):
        if metadata["overlay"].get(name) != digest(HERE.parent / "suite" / name):
            raise ValueError("paired test sources changed after the native build")
    # A fresh source receipt can still accompany a stale linked library.
    # Neuron+ workers search only their own folder; QNN SR uses system-first
    # (/system/lib64:/vendor/lib64) so Qualcomm's stub finds libcdsprpc.so
    # without ever shadowing system libraries.
    fg_ld = b"LD_LIBRARY_PATH=%s\0"
    sr_ld = b"LD_LIBRARY_PATH=%s:/system/lib64:/vendor/lib64\0"
    for name in ("libzerocheck.so", "libdroiddeckwayland.so"):
        image = (native / name).read_bytes()
        if (fg_ld not in image or sr_ld not in image or
                image.count(b"LD_LIBRARY_PATH=") != image.count(fg_ld) + image.count(sr_ld)):
            raise ValueError("wrong worker library search order in " + name)
    # Only the compositor imports the worker's planes. A fresh manifest
    # cannot enable an older linked compositor or disable a newer one.
    if "neuronPlaneImport" in metadata and metadata["neuronPlaneImport"] != PLANE_IMPORT:
        raise ValueError("unknown Neuron+ plane import")
    enabled = "neuronPlaneImport" in metadata
    image = (native / "libdroiddeckwayland.so").read_bytes()
    for text in (b"available: native Android hardware buffers", b"9 Android hardware buffer slots"):
        if (text in image) != enabled:
            raise ValueError("wrong Neuron+ Android buffer import in compositor")


def verify_probe(release, metadata):
    """Require the same pinned engine and local compatibility patch in both binaries."""
    gpu = release / "gpu"
    probe = json.loads((gpu/"probe.json").read_text(encoding="utf-8-sig"))
    if any((key in probe) != (key in metadata) or probe.get(key) != metadata.get(key)
           for key in ("gpuFastDrop", "gpuPacedGroups")):
        raise ValueError("probe and compositor GPU planners disagree")
    if "gpuDispatch" in probe or "gpuDispatch" in metadata:
        import runpy
        if probe.get("gpuDispatch") != metadata.get("gpuDispatch"):
            raise ValueError("probe and compositor dispatch choices disagree")
        verify = runpy.run_path(str(HERE / "gpu/export_zerofg.py"))["verify_dispatch"]
        verify(release / "native/zfg", metadata,
               (release / "native/libdroiddeckwayland.so", gpu / "libzerogpucheck.so"))
    engine = dict(zerofg=FG_PIN["revision"], directRgba8=FG_PIN["directRgba8"],
                  denseFlow=FLOW_SHA, zeroFgPatch=FG_PIN["zeroFgPatch"])
    if (probe["schema"] != 1 or probe["compositorHasSyncFix"] is not True or
            probe["abi"] != "arm64-v8a" or probe["probe"] != digest(gpu/"libzerogpucheck.so") or
            digest(FG_PATCH) != engine["zeroFgPatch"] or
            any(probe.get(k) != v or metadata.get(k) != v for k, v in engine.items()) or
            any(probe[k] != metadata[k] for k in ("droiddeck","ndk","runtime","compositor"))):
        raise ValueError("probe and production inputs disagree")


def runtime(z):
    return {n: hashlib.sha256(z.read(n)).hexdigest() for n in z.namelist()
            if n.startswith(("assets/", "lib/")) and not n.endswith("/")
            and n not in ("assets/dexopt/baseline.prof", "assets/dexopt/baseline.profm")}


def packs(data, revision=COMMIT):
    if revision not in BASES.values() or revision not in data:
        raise ValueError("wrong source revision")
    pins = dict(re.findall(r'PACK_(\w+)_SHA256:\S+ = "([a-f0-9]{64})"', data))
    sizes = dict(re.findall(r'PACK_(\w+)_SIZE:J = (0x[0-9a-f]+)L?', data))
    if len(pins) != 13 or pins.keys() != sizes.keys():
        raise ValueError("component manifest incomplete")
    return {k.lower(): dict(sha256=v, size=int(sizes[k], 16)) for k, v in pins.items()}


def gradle(s, pins):
    s = once(s, 'applicationId "com.droiddeck.launcher"', f'applicationId "{PACKAGE}"')
    s = once(s, 'versionName "0.9.0"', f'versionName "{PHONE_VERSION}"')
    s = once(s, 'versionCode 23', f'versionCode {PHONE_CODE}')
    s = between(s, "def addonPacks =", "def desktopRemovalSources",
                "def addonPacks = new groovy.json.JsonSlurper().parseText('" + json.dumps(pins) + "')\n")
    s = between(s, "        externalNativeBuild {", "    signingConfigs {", "    }\n\n")
    s = once(s, "ignoreAssetsPattern '", "ignoreAssetsPattern '<dir>dexopt:")
    s = once(s, "useLegacyPackaging = true",
             "useLegacyPackaging = true\n            keepDebugSymbols += ['**/*.so']\n"
             "            pickFirsts += rootProject.file('../binary/lib/arm64-v8a').listFiles().collect { '**/' + it.name }")
    return s + """
// All publisher runtime bytes are checked again in the finished APK.
android.sourceSets.main.assets.setSrcDirs([rootProject.file('../binary/assets')])
android.sourceSets.main.jniLibs.setSrcDirs([rootProject.file('../binary/lib')])
"""


def patch_focus(source):
    """Reuse the host's accepted focus decision, including PiP and stale-request guards."""
    # Start with a neutral compositor, even after a crash with an active profile.
    # The first guest environment is published later by SessionService.
    start = """        if (!SessionState.running) {
            val waylandLog = File(SessionPaths.beginOrCurrent(this), "wayland.log")"""
    source = once(source, start, start +
                  "\n            com.droiddeck.launcher.session.zero.ZeroController.beforeStart(this)")
    source = once(source, """        val pip = pipUi && mirrorRefreshLimit() <= 0
        Thread({
            val target = if (pip) null else activeFrameGenTarget(request)""",
                  """        val pip = pipUi && mirrorRefreshLimit() <= 0
        val zeroSession = SessionState.sessionId
        Thread({
            val target = if (pip) null else activeFrameGenTarget(request)""")
    anchor = """                val lastAppliedHz = appliedFrameGenHz
                frameGenForcePending.get() || !profile.canReuse(appliedFrameGen) ||"""
    return once(source, anchor, """                com.droiddeck.launcher.session.zero.ZeroController.foreground(
                    this, zeroSession, target?.game?.toLongOrNull(), pip,
                )
""" + anchor)


def patch_scale(edit):
    """Follow scales the window. A game's own percentage scales the screen its menu shows (SessionDisplay.Output)."""
    def display(s):
        s = once(s, '    fun isFollow(choice:', '''    // Persist the percentage, not a rounded reciprocal such as 1.3.
    fun percentScale(text: String): Float? = text.trim().replace(',', '.').toFloatOrNull()
        ?.takeIf { it >= 100f / FOLLOW_SCALE_MAX && it < 100f }?.let { 100f / it }

    fun percentText(scale: Float): String =
        (Math.round(10000f / scale) / 100f).toString().removeSuffix(".0")

    fun isFollow(choice:''')
        return once(s, '        choice == FOLLOW_SCREEN -> 1f', '''        choice == FOLLOW_SCREEN -> 1f
        choice.startsWith(FOLLOW_SCALED_PREFIX) && choice.endsWith("%") ->
            percentScale(choice.removePrefix(FOLLOW_SCALED_PREFIX).dropLast(1))''')

    def row(s):
        s = once(s, 'val presets = SessionDisplay.resolutionOptions(panel)',
                 '''val percent = choice.startsWith("follow/") && choice.endsWith("%") && SessionDisplay.isFollow(choice)
    val presets = SessionDisplay.resolutionOptions(panel) + "follow/75%" +
        if (percent && choice != "follow/75%") listOf(choice) else emptyList()''')
        s = once(s, '    var editFollow by', '    var editPercent by remember { mutableStateOf(false) }\n    var editFollow by')
        s = once(s, '        else if (SessionDisplay.isFollow(value))', '''        else if (value.endsWith("%")) value.removePrefix("follow/") + " (${dimensions.first}×${dimensions.second})"
        else if (SessionDisplay.isFollow(value))''')
        s = once(s, '} + listOf(SessionDisplay.FOLLOW_CUSTOM to',
                 '} + listOf("percent" to "Custom %", SessionDisplay.FOLLOW_CUSTOM to')
        s = once(s, '            if (value == custom)', '''            if (value == "percent") editPercent = true
            else if (value == custom)''')
        return once(s, '    if (editFollow) CustomFollowScaleDialog', '''    if (editPercent) CustomFollowScaleDialog(if (percent) SessionDisplay.followScale(choice) else null,
        onSave = { editPercent = false; onPick("follow/" + SessionDisplay.percentText(it) + "%") },
        onDismiss = { editPercent = false }, percent = true)
    if (editFollow) CustomFollowScaleDialog''')

    def dialog(s):
        return once(s, '''internal fun CustomFollowScaleDialog(initial: Float?, onSave: (Float) -> Unit, onDismiss: () -> Unit) {
    var text by remember { mutableStateOf(initial?.let(com.droiddeck.launcher.session.SessionDisplay::formatScale) ?: "") }
    val parsed = com.droiddeck.launcher.session.SessionDisplay.parseFollowScale(text)
    com.droiddeck.launcher.ui.GlideAlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.display_follow_screen_scaled, "…")) },
        text = {
            androidx.compose.material3.OutlinedTextField(
                text, { v -> text = v.filter { it.isDigit() || it == '.' || it == ',' }.take(4) },
                label = { Text("÷") },''', '''internal fun CustomFollowScaleDialog(initial: Float?, onSave: (Float) -> Unit, onDismiss: () -> Unit, percent: Boolean = false) {
    val display = com.droiddeck.launcher.session.SessionDisplay
    var text by remember { mutableStateOf(initial?.let { if (percent) display.percentText(it) else display.formatScale(it) } ?: "") }
    val parsed = if (percent) display.percentScale(text) else display.parseFollowScale(text)
    com.droiddeck.launcher.ui.GlideAlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(if (percent) "Render resolution" else stringResource(R.string.display_follow_screen_scaled, "…")) },
        text = {
            androidx.compose.material3.OutlinedTextField(
                text, { v ->
                    val number = v.replace(',', '.')
                    if (!percent) text = v.filter { it.isDigit() || it == '.' || it == ',' }.take(4)
                    else if (number.matches(Regex("[0-9]{0,2}([.][0-9]{0,2})?"))) text = number
                },
                label = { Text(if (percent) "12.5–99.99%" else "÷") },''')

    def game(s):
        s = once(s, 'val scales = listOf(1.5f, 2f, 3f)', 'val scales = listOf(100f / 75f, 1.5f, 2f, 3f)')
        return once(s, 'is Scaled -> SCALED_PREFIX + formatScale(choice.scale)',
                    'is Scaled -> SCALED_PREFIX + choice.scale.toString().removeSuffix(".0")')

    def preview(s):
        return once(s, '''    /** The output a new session gets from the display settings (SessionActivity.outputSize, landscape). */
    private fun launchOutput(context: Context, noSteam: Boolean): SessionDisplay.Output = runCatching {
        val panel = SessionDisplay.panelSize(context)
        val mode = SessionPrefs.displayMode(context, if (noSteam) SessionService.MODE_RUN else SessionService.MODE_STEAM,
            if (noSteam) NoSteamLaunch.PROTON_RUN else null)
        SessionDisplay.resolveOutput(panel, SessionPrefs.resolutionChoice(context, mode, panel, nativeSteamDefault = !noSteam))
    }.getOrElse { SessionDisplay.Output(SessionDisplay.screenSize(SessionDisplay.panelSize(context))) }''',
                    '''    /** Estimate the next session. A live Follow window may resize after launch. */
    internal fun launchOutput(context: Context, noSteam: Boolean,
                             panel: Pair<Int, Int> = SessionDisplay.panelSize(context)): SessionDisplay.Output = runCatching {
        val session = if (noSteam) SessionService.MODE_RUN else SessionService.MODE_STEAM
        val mode = SessionPrefs.displayMode(context, session, if (noSteam) NoSteamLaunch.PROTON_RUN else null)
        val portrait = SessionPrefs.portrait(context, session)
        val choice = SessionPrefs.resolutionChoice(context, mode, panel, portrait, nativeSteamDefault = !noSteam)
        SessionDisplay.resolveOutput(panel, choice, portrait)
    }.getOrElse { SessionDisplay.Output(SessionDisplay.screenSize(panel)) }''')

    def setup(s):
        s = once(s, '''    val screen = remember { com.droiddeck.launcher.session.SessionDisplay.screenSize(com.droiddeck.launcher.session.SessionDisplay.panelSize(appContext)) }
    val matchScreen = stringResource(R.string.display_match_screen, screen.first, screen.second)''',
                 '''    val context = androidx.compose.ui.platform.LocalContext.current
    val screen = remember(context, androidx.compose.ui.platform.LocalConfiguration.current) {
        com.droiddeck.launcher.session.SessionDisplay.panelSize(context)
    }
    // Fixed options are limited by the panel. Percentages scale the unscaled output, as in SessionService.
    val output = if (noSteam) com.droiddeck.launcher.session.UpscaleComponent.launchOutput(context, true, screen)
        else com.droiddeck.launcher.session.SessionDisplay.Output(screen)
    val matchScreen = "Session output (≈${output.size.first}×${output.size.second})"''')
        # Reuse the same estimate for the selected value and every scaled menu option.
        s = once(s, '    fun resolutionLabel(choice:', '''    fun scaledSize(choice: com.droiddeck.launcher.core.GameResolution.Scaled) =
        "≈" + sizeLabel(com.droiddeck.launcher.core.GameResolution.resolve(choice, output.unscaled))
    fun resolutionLabel(choice:''')
        size = 'sizeLabel(com.droiddeck.launcher.core.GameResolution.resolve(choice, screen))'
        s = once(s, '" · " + ' + size, '" · " + scaledSize(choice)')
        s = once(s, 'detail = ' + size, 'detail = scaledSize(choice)')
        s = once(s, '        stringResource(R.string.display_follow_screen_scaled, com.droiddeck.launcher.core.GameResolution.formatScale(it))',
                 '''        if (it == 100f / 75f) "75%" else stringResource(R.string.display_follow_screen_scaled, com.droiddeck.launcher.core.GameResolution.formatScale(it))''')
        s = once(s, '?: "÷" + com.droiddeck.launcher.core.GameResolution.formatScale(choice.scale)',
                 '?: com.droiddeck.launcher.session.SessionDisplay.percentText(choice.scale) + "%"')
        s = once(s, '    var editResolution by', '''    var editPercent by remember(scope) { mutableStateOf(false) }
    var editResolution by''')
        s = once(s, '        com.droiddeck.launcher.core.GameResolution.aspects.forEach { aspect ->\n            val sizes =',
                 '''        MenuItem("Custom %", checked = resolution is com.droiddeck.launcher.core.GameResolution.Scaled &&
            resolution.scale !in scaledLabels, enabled = ready) { editPercent = true }
        com.droiddeck.launcher.core.GameResolution.aspects.forEach { aspect ->
            val sizes =''')
        return once(s, '    if (editResolution) CustomResolutionDialog(', '''    if (editPercent) CustomFollowScaleDialog(
        (resolution as? com.droiddeck.launcher.core.GameResolution.Scaled)?.scale,
        onSave = { editPercent = false; pickResolution(com.droiddeck.launcher.core.GameResolution.Scaled(it)) },
        onDismiss = { editPercent = false }, percent = true)
    if (editResolution) CustomResolutionDialog(''')

    edit(JAVA+"session/SessionDisplay.kt", display)
    edit(JAVA+"ui/ResolutionRow.kt", row)
    edit(JAVA+"ui/ModeSettingsDialog.kt", dialog)
    edit(JAVA+"core/GameResolution.kt", game)
    edit(JAVA+"session/UpscaleComponent.kt", preview)
    edit(JAVA+"ui/FrontEndSetup.kt", setup)


def patch_controls(edit):
    from display_filter import with_menu
    edit = with_menu(edit, JAVA)
    patch_scale(edit)
    edit(JAVA+"SessionActivity.kt", patch_focus)
    edit(JAVA+"ui/FrameGenMenu.kt", lambda s: once(s, "    val sessionEngineAnchor =",
         "    ZeroLabEntry(engine = if (sessionHost != null) ZeroSessionEngine() else null)\n    val sessionEngineAnchor ="))
    edit(JAVA+"ui/SessionOverlay.kt", lambda s: once(s, 'key = "frame-generation", detail = summary(fgLabel, scope)',
         'key = "frame-generation", detail = ZeroSessionEngine()?.let { summary(it, "Zero Lab") } ?: summary(fgLabel, scope)'))
    edit(JAVA+"ui/FrontEndContent.kt", lambda s: once(s,
         """            SteamHome(s, a, Modifier.fillMaxSize())
            SteamHomePreviewPill(Modifier.align(androidx.compose.ui.Alignment.BottomCenter).padding(bottom = 20.dp))""",
         """            ZeroSteamPane { openZero ->
                SteamHome(s, a, Modifier.fillMaxSize(), openZero)
                SteamHomePreviewPill(Modifier.align(androidx.compose.ui.Alignment.BottomCenter).padding(bottom = 20.dp))
            }"""))
    def steam(s):
        signature = "internal fun SteamHome(s: FrontEndState, a: FrontEndActions, modifier: Modifier"
        s = once(s, signature + ") {", signature + ", openZero: (() -> Unit)? = null) {")
        return once(s, "                Wordmark(if (narrow) 30.dp else 40.dp)",
         """                Row(verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    Wordmark(if (narrow) 24.dp else 36.dp)
                    if (openZero != null) SecondaryButton("Zero Lab", compact = true, onClick = openZero)
                }""")
    edit(JAVA+"ui/SteamHome.kt", steam)

    def environment(s):
        # Keep DD's public publish entrypoint and persisted settings path unchanged.
        s = once(s, "import com.droiddeck.launcher.core.GameEnvironment\n",
                 "import com.droiddeck.launcher.core.GameEnvironment\n"
                 "import com.droiddeck.launcher.session.zero.ZeroController\n"
                 "import com.droiddeck.launcher.session.zero.ZeroLaunchGate\n")
        s = once(s, """        gameDebugLogsOverride: Boolean? = null,
    ) {
        publishGameCores(context)""", """        gameDebugLogsOverride: Boolean? = null,
    ) {
        publishCurrent(context, config, gameDebugLogsOverride, null)
    }

    @Synchronized
    internal fun refreshZero(context: Context, request: ZeroLaunchGate.Ticket) {
        publishCurrent(context, null, null, request)
    }

    private fun publishCurrent(
        context: Context, config: GameEnvironment.Config?, gameDebugLogsOverride: Boolean?,
        request: ZeroLaunchGate.Ticket?,
    ) {
        publishGameCores(context)""")
        s = once(s, "val json = encode(resolved)", """val zero = ZeroController.environment(context, resolved, request)
        if (zero == null && request != null) return
        val json = encode(zero?.config ?: resolved)""")
        return once(s, "write(File(LinuxRuntime.rootDir(context), GUEST_FILE), json.toString())",
                    """val text = json.toString()
        val commit = { write(File(LinuxRuntime.rootDir(context), GUEST_FILE), text) }
        if (zero == null) commit() else zero.commit(commit)""")

    edit(JAVA+"session/GameEnvironmentStore.kt", environment)

    profile = 'prefs(context).edit().putString(SCREEN_EFFECTS_ACTIVE_PROFILE_KEY, profileId.orEmpty()).apply()'
    edit(JAVA+"session/SessionPrefs.kt", lambda s: once(s, profile,
         profile + "\n        com.droiddeck.launcher.session.zero.ZeroController.profileChanged(context)"))
    ready = "if (SessionState.phase != SessionPhase.READY) {\n            mainHandler.postDelayed(flushSteamGame,"
    trim = "        PageCacheTrim.start(\n            localRoot = File(filesDir, \"linuxfs\"),\n"

    def service(s):
        s = once(s, ready,
            "if (SessionState.phase != SessionPhase.READY || com.droiddeck.launcher.session.zero.ZeroController.launchPending()) {"
            "\n            mainHandler.postDelayed(flushSteamGame,")
        return once(s, trim, "        val bionicTools = File(filesDir, \"linuxfs/root/.local/share/Steam/compatibilitytools.d\")\n"
            "        Thread({ com.droiddeck.launcher.session.zero.ZeroLaunchScript.repair(bionicTools) }, \"zero-launch-script\").start()\n" + trim)

    edit(JAVA+"session/SessionService.kt", service)
    edit(JAVA+"session/SessionFiles.kt", patch_scripts)
    edit(JAVA+"session/WineProcesses.kt", patch_wine)


def patch_scripts(s):
    """DroidDeck's guest scripts see a game of DroidDeck-Bionic. The record of copied scripts names this change."""
    package = "com.droiddeck.launcher.session.zero"
    guard = package + ".ZeroWineGuard"
    copy = """                context.assets.open("linuxfs/$asset").use { input ->
                    staged.outputStream().use { output -> FileUtils.copy(input, output) }
                }
"""
    s = once(s, copy, copy + f"                {guard}.repair(asset, staged, {package}.ZeroAssets.root)\n")
    return once(s, 'return "${apk.path} ${apk.length()} ${apk.lastModified()}"',
                'return "${apk.path} ${apk.length()} ${apk.lastModified()} ${' + guard + '.MARK}"')


def patch_wine(s):
    """The Wine server Android's loader started saves its registry when a session stops, like any other."""
    return once(s, """            val end = bytes.indexOf(0.toByte()).let { if (it < 0) bytes.size else it }
            String(bytes, 0, end, Charsets.UTF_8).substringAfterLast('/')
""", """            val arguments = String(bytes, Charsets.UTF_8).split('\\u0000').map { it.substringAfterLast('/') }
            if (arguments[0] == "linker64") arguments.getOrNull(1) else arguments[0]
""")


def install_controls(dd, workers, *, lab=False, fingerprint=None, runtime_id=None,
                     revision=COMMIT, programs=None):
    """Both hosts use one set of controller, model and UI sources."""
    if (dd / ".git").exists() or not (dd / JAVA / "ui").is_dir():
        raise ValueError("use a disposable Android source export")
    if lab and not re.fullmatch(r"[0-9a-f]{64}", fingerprint or ""):
        raise ValueError("missing Lab signer")
    if lab and not re.fullmatch(r"2\.0-[0-9a-f]{7}-[0-9a-f]{64}", runtime_id or ""):
        raise ValueError("missing Lab runtime identity")
    root = (LAB_ROOT if lab else ROOT).rstrip("/")
    if revision not in BASES.values():
        raise ValueError("unknown DroidDeck revision")
    # No paths or arbitrary text from a manifest may become Kotlin expressions.
    allowed = {"VkLayer_thor_jitter_trial.json", "libVkLayer_thor_jitter_trial.so"}
    allowed |= {"glibc/" + name for name in allowed}
    for arch, prefix in (("73", ""), ("81", "v81/")):
        if arch == "81" and not any(k.startswith(prefix) for k in workers):
            continue
        allowed.update(prefix + "workers/" + key for key in (
            "720/libresident_skel.so", "1080/libresident_skel.so",
            "sr/ctx/zerosr15_opt3.ctx", "sr/ctx/zerosr20_opt3.ctx", f"sr/libQnnHtpV{arch}Skel.so",
        ))
    if workers.keys() != allowed or any(not re.fullmatch(r"[0-9a-f]{64}", sha) for sha in workers.values()):
        raise ValueError("unexpected Zero worker set")
    host = HERE / ("lab" if lab else "phone")
    ui = dd / JAVA / "ui"
    session = dd / JAVA / "session/zero"
    session.mkdir(parents=True, exist_ok=True)
    def write(path, text):
        if not path.exists() or path.read_text(encoding="utf8") != text:
            path.write_text(text, encoding="utf8", newline="\n")
    for source in (*sorted((HERE/"core").glob("*.kt")), *sorted((HERE/"android").glob("*.kt")),
                   host/"ZeroPlatform.kt"):
        write(session/source.name, source.read_text(encoding="utf8"))
    for name in ("ZeroPanel.kt", "ZeroControls.kt", "ZeroProfilesPage.kt", "ZeroTuningPages.kt", "ZeroChecksPage.kt"):
        write(ui/name, (HERE/name).read_text(encoding="utf8"))
    tests = dd / JAVA.replace("/main/", "/test/") / "ui"
    tests.mkdir(parents=True, exist_ok=True)
    write(tests/"ZeroControlsTest.kt", (HERE/"test/ZeroControlsTest.kt").read_text(encoding="utf8"))
    if lab:
        runtime = once((host/"ZeroRuntime.kt").read_text(encoding="utf8"), "@SIGNER@", fingerprint)
        write(ui/"ZeroRuntime.kt", once(runtime, "@RUNTIME_ID@", runtime_id))
    else:
        write(ui/"ZeroActivity.kt", (host/"ZeroActivity.kt").read_text(encoding="utf8"))
    hashes = ",\n".join(f'        "{key}" to "{sha}"' for key, sha in sorted(workers.items()))
    # Use a short source/payload ID inside reports. The signed APK checksum
    # is a separate external check, since an APK cannot embed its own digest.
    controls = {str(p.relative_to(HERE).as_posix()):digest(p)
                for group in (HERE, HERE/"android", HERE/"core", host)
                for p in group.glob("Zero*.kt")}
    native = {k:v for k,v in (programs or {}).items()
              if k.startswith((SO+"libzero", SO+"libQnn")) or k == WAYLAND}
    stamp = json.dumps([revision, runtime_id, None if lab else PHONE_VERSION, controls, native, workers],
                       separators=(",", ":"), sort_keys=True).encode()
    tag = revision[:7] + " / " + hashlib.sha256(stamp).hexdigest()[:10]
    write(session/"ZeroAssets.kt",
          'package com.droiddeck.launcher.session.zero\n\ninternal object ZeroAssets {\n'
          f'    const val build = "{tag}"\n'
          f'    const val phoneLabel = "{PHONE_LABEL}"\n'
          f'    const val root = "{root}"\n    val hashes = mapOf(\n{hashes}\n    )\n}}\n')


def patch_phone(edit, pins):
    edit("app/build.gradle", lambda s: gradle(s, pins))
    edit("app/src/main/AndroidManifest.xml", lambda s: once(once(s,
         'android:label="@string/app_name"', 'android:label="DroidDeck Zero"'),
         "</application>", """    <activity android:name=".ui.ZeroActivity"
            android:exported="true" android:label="Zero Lab"
            android:taskAffinity="\u0024{applicationId}.zerolab"
            android:theme="@style/AppTheme">
            <intent-filter>
                <action android:name="android.intent.action.MAIN" />
                <category android:name="android.intent.category.LAUNCHER" />
            </intent-filter>
        </activity>
    </application>"""))


def prepare(lab, build, kit, payload, sdk, analyzer, *, release=None):
    src = lab / "dd"
    if (src / ".git").exists():
        raise ValueError("use a disposable export")
    official = build / "official.apk"
    revision = build_revision(official)
    binary = lab / "binary"
    pins = packs(subprocess.check_output([analyzer, "dex", "code", "--class",
                 "com.droiddeck.launcher.BuildConfig", official], text=True), revision)
    with zipfile.ZipFile(official) as z:
        expected = runtime(z)
        for name, sha in expected.items():
            path = binary / name
            if name != WAYLAND and (not path.exists() or digest(path) != sha):
                z.extract(name, binary)
    native = (release or build) / "native"
    metadata = json.loads((native / "build.json").read_text(encoding="utf-8-sig"))
    if (metadata["droiddeck"] != revision or not metadata.get("zeroLab") or
            metadata["reference"] != expected[WAYLAND] or
            metadata["runtime"] != expected[SO+"libc++_shared.so"] or
            metadata["compositor"] != digest(native / "libdroiddeckwayland.so")):
        raise ValueError("rebuild with -ZeroLab")
    layer = (release or kit) / "layer/out/jitter-trial-android-bionic-aarch64"
    extra = {
        WAYLAND: native / "libdroiddeckwayland.so",
        SO+"libzerocheck.so": native / "libzerocheck.so",
        SO+"libzerosr.so": (release or kit) / "npu_sr/zsr_npud",
        "assets/zero/NOTICE.txt": sdk / "QNN_NOTICE.txt",
        "assets/zero/COPYING": src / "LICENSE",
    }
    if release:
        verify_overlay(metadata)
        verify_pair(native, metadata)
        verify_probe(release, metadata)
        extra[SO+"libzerogpucheck.so"] = release / "gpu/libzerogpucheck.so"
    for h in ("720", "1080"):
        extra[SO+f"libzero{h}.so"] = kit / f"neuron_fg/owner{h}"
        extra[f"assets/zero/workers/{h}/libresident_skel.so"] = kit / f"neuron_fg/{h}/libresident_skel.so"
    for name in ("libQnnHtp.so", "libQnnHtpV73Stub.so", "libQnnSystem.so"):
        extra[SO+name] = payload / name
    backend = sdk / "lib/aarch64-android"
    if digest(payload / "libQnnHtp.so") != digest(backend / "libQnnHtp.so"):
        raise ValueError("QNN graph preparation requires the matching backend SDK")
    extra[SO+"libQnnHtpPrepare.so"] = backend / "libQnnHtpPrepare.so"
    for name in ("libQnnHtpV73Skel.so", "ctx/zerosr15_opt3.ctx", "ctx/zerosr20_opt3.ctx"):
        extra["assets/zero/workers/sr/"+name] = payload / name
    for name in ("libVkLayer_thor_jitter_trial.so", "VkLayer_thor_jitter_trial.json"):
        extra["assets/zero/"+name] = layer / name
        extra["assets/zero/glibc/"+name] = layer.parent / "jitter-trial-linux-aarch64" / name
    for name, file in extra.items():
        path = binary / name
        path.parent.mkdir(exist_ok=True, parents=True)
        expected[name] = digest(file)
        if not path.is_file() or digest(path) != expected[name]:
            shutil.copyfile(file, path)
    (lab / "expected.json").write_text(json.dumps(expected, indent=2))
    workers = {n.removeprefix("assets/zero/"): h for n, h in expected.items()
               if n.startswith("assets/zero/") and n.endswith((".so", ".ctx", ".json"))}
    with tarfile.open(build/"pinned.tar") as tar:
        if tar.pax_headers.get("comment") != revision:
            raise ValueError("source pin")

        def edit(name, fn):
            original = tar.extractfile(name).read().decode()
            result = fn(original)
            dest = src / name
            if result != dest.read_text():
                dest.write_text(result)

        patch_phone(edit, pins)
        patch_controls(edit)
    install_controls(src, workers, revision=revision, programs=expected)
    print("Prepared", PACKAGE, len(pins), "component pins,", len(expected), "runtime files")


def verify(lab, apk):
    expected = json.loads((lab / "expected.json").read_text())
    with zipfile.ZipFile(apk) as z:
        actual = runtime(z)
        if len(set(z.namelist())) != len(z.namelist()):
            raise ValueError("duplicate ZIP entry")
    bad = [n for n in actual.keys() | expected.keys() if actual.get(n) != expected.get(n)]
    if bad:
        raise ValueError(f"{len(bad)} runtime mismatches: {sorted(bad)[:15]}")
    print(f"Verified {len(expected)} assets and native libraries. SHA256 {digest(apk)}")


if __name__ == "__main__":
    (verify if sys.argv[1] == "verify" else prepare)(*map(Path, sys.argv[2:]))
