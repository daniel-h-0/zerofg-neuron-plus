"""Add the spatial GPU filter to the display controls of the cc7a51d hosts."""
from native import once


def preferences(s):
    s = once(s, '    val upscalerChoices = listOf(', '''    private const val ZERO_SR = 9
    private val filters = listOf(''')
    s = once(s, '4 to "AMD FSR 1", 3 to', '4 to "AMD FSR 1", ZERO_SR to "ZeroSR GPU", 3 to')
    s = once(s, '    private val upscalerLabels', '''    val upscalerChoices: List<Pair<Int, String>>
        get() = if (com.droiddeck.launcher.session.zero.ZeroPlatform.displayFilter) filters
            else filters.filterNot { it.first == ZERO_SR }

    private val upscalerLabels''')
    s = once(s, 'canonicalUpscaler(mode) in 3..8', 'canonicalUpscaler(mode) in 3..ZERO_SR')
    s = once(s, 'return m in 3..8 && m != 6', 'return m in 3..ZERO_SR && m != 6')
    return once(s, '''    fun upscaleSharpness(context: Context): Int = prefs(context).getInt("upscaleSharpness", 75).coerceIn(0, 100)

    fun setUpscaleSharpness(context: Context, pct: Int) {
        prefs(context).edit().putInt("upscaleSharpness", pct.coerceIn(0, 100)).apply()
    }''', '''    private fun sharpnessKey(mode: Int) = if (mode == ZERO_SR) "zeroSrSharpness" else "upscaleSharpness"

    fun upscaleSharpness(context: Context, mode: Int = upscaler(context)): Int =
        prefs(context).getInt(sharpnessKey(mode), if (mode == ZERO_SR) 0 else 75).coerceIn(0, 100)

    fun setUpscaleSharpness(context: Context, pct: Int, mode: Int = upscaler(context)) {
        prefs(context).edit().putInt(sharpnessKey(mode), pct.coerceIn(0, 100)).apply()
    }''')


def session(s):
    # The editor can show a different game's override. Keep its slider separate
    # from the mode and level sent to the live compositor.
    s = once(s, '    private var upscaler by mutableStateOf(0)', '''    private var editorFilter by mutableStateOf(0)
    private var upscaler: Int
        get() = editorFilter
        set(value) {
            editorFilter = value
            upscaleSharpness = SessionPrefs.upscaleSharpness(this, value)
        }''')
    s = once(s, '        upscaleSharpness = SessionPrefs.upscaleSharpness(this)\n', '')
    s = once(s, '        WaylandCompositor.nativeSetUpscaleSharpness(SessionPrefs.upscaleSharpness(this))\n', '')
    for var, count in (("activeUpscaler", 2), ("liveUpscaler", 3)):
        call = f"WaylandCompositor.nativeSetUpscaler({var})"
        if s.count(call) != count:
            raise ValueError("Unexpected display filter calls in SessionActivity")
        s = s.replace(call, f"applyDisplayFilter({var})")
    s = once(s, '''    private val menuOnUpscaleSharpness: (Int) -> Unit = { pct ->
        SessionPrefs.setUpscaleSharpness(this@SessionActivity, pct); upscaleSharpness = pct
        WaylandCompositor.nativeSetUpscaleSharpness(pct)
    }''', '''    private fun applyDisplayFilter(filter: Int) {
        WaylandCompositor.nativeSetUpscaler(filter)
        WaylandCompositor.nativeSetUpscaleSharpness(SessionPrefs.upscaleSharpness(this, filter))
    }

    private val menuOnUpscaleSharpness: (Int) -> Unit = { pct ->
        SessionPrefs.setUpscaleSharpness(this, pct, upscaler)
        upscaleSharpness = pct
        val live = SessionPrefs.screenEffectsUpscaler(this, currentScreenEffectsProfileId())
        WaylandCompositor.nativeSetUpscaleSharpness(SessionPrefs.upscaleSharpness(this, live))
    }''')
    return once(s, '            upscaler = activeUpscaler\n            activeEffects.push(activeUpscaler)',
                '            upscaler = activeUpscaler\n            applyDisplayFilter(activeUpscaler)\n            activeEffects.push(activeUpscaler)')


def with_menu(edit, java):
    edit(java+"session/SettingsReset.kt", lambda s: once(s, '"upscaler", "upscaleSharpness",',
                                                        '"upscaler", "upscaleSharpness", "zeroSrSharpness",'))
    edit(java+"FrontEndActivity.kt", lambda s: once(s,
         'onUpscaler = { m -> SessionPrefs.setUpscaler(this, m); upscaler = m },',
         '''onUpscaler = { m ->
                    SessionPrefs.setUpscaler(this, m)
                    upscaler = m
                    upscaleSharpness = SessionPrefs.upscaleSharpness(this, m)
                },'''))
    transforms = {java+"SessionActivity.kt": session, java+"session/SessionPrefs.kt": preferences}

    def apply(name, transform):
        extra = transforms.get(name)
        edit(name, (lambda s: extra(transform(s))) if extra else transform)

    return apply
