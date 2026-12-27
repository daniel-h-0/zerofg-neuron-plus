package com.droiddeck.launcher.session.zero

import java.io.File

/**
 * Keep the game process checks and the Vulkan layer matched to the Wine runtime.
 *
 * Every five minutes, in a session's first hour, `droiddeck-session` marks bundled Windows components as installed in
 * every game's registry and sets up the compatibility tools again: 4.4 seconds of work within three, on the game's
 * cores. It must not while a game runs, and looks for a process named `wineserver`. Android's own loader starts
 * DroidDeck-Bionic's Wine, and such a process is named `linker64`; the program is the second entry of its command line.
 *
 * Only scripts with exactly the known text are changed, while DroidDeck copies them into its Linux folder.
 */
internal object ZeroWineGuard {
    /** Part of DroidDeck's record of the scripts it copied: with another value, or without the Lab, it copies them again. */
    const val MARK = "zero-wine-guard-2"

    /** Changes [staged], the copy of the script [asset], before it takes its place. */
    fun repair(asset: String, staged: File, root: String? = null) {
        if (asset !in SCRIPTS) return
        // One byte is one character here, so everything else stays as it is.
        runCatching { fixed(asset, staged.readText(Charsets.ISO_8859_1), root)?.let { staged.writeText(it, Charsets.ISO_8859_1) } }
    }

    /** The script that sees DroidDeck-Bionic's Wine, or null if it is not one we know. */
    fun fixed(asset: String, script: String, root: String? = null): String? {
        val (known, new) = SCRIPTS[asset] ?: return null
        val (before, after) = script.split(known).takeIf { it.size == 2 } ?: return null
        if (asset == GAME_ENV) {
            if (root == null || !root.matches(Regex("/data/user/0/[a-zA-Z0-9._]+/files/[a-zA-Z0-9_-]+")) ||
                "def zero_game_layer(" in script) return null
            return before + new.replace("__ZERO_DIR__", root) + after
        }
        return before + new + after
    }

    // droiddeck-game-env is the last common launch point. Steam can choose
    // a different tool on every launch. Never write that choice to its config.
    private const val GAME_ENV = "usr/local/bin/droiddeck-game-env"
    // Shell text, with @ for the dollar sign.
    private val SCRIPTS = mapOf(
        GAME_ENV to Pair("""    launch, launch_env = system_graphics_launch(launch, launch_env)
""", """    def zero_game_layer(argv, env):
        root = "__ZERO_DIR__"
        if (len(argv) < 2 or argv[1] not in ("waitforexitandrun", "run") or
                env.get("JITTER_TRIAL_CONFIG") != root + "/jitter-trial.conf" or
                env.get("JITTER_TRIAL_SHM") != root + "/jitter-state.bin" or
                "VK_LAYER_THOR_jitter_trial" not in env.get("VK_LOADER_LAYERS_ENABLE", "").split(",")):
            return env
        # The Bionic tool hands over to Android's shell. Its original
        # layer stays at root. Other Proton launches use glibc.
        tool = Path(argv[0]).parent
        if (tool / "bionic" / "launch.sh").is_file() or tool.name.startswith("DroidDeck-Bionic"):
            return env
        guest = root + "/glibc"
        if not all((Path(guest) / name).is_file() for name in
                   ("libVkLayer_thor_jitter_trial.so", "VkLayer_thor_jitter_trial.json")):
            return env
        out = env.copy()
        for key in ("VK_ADD_LAYER_PATH", "VK_LAYER_PATH"):
            if key in env:
                out[key] = ":".join(guest if entry == root else entry for entry in env[key].split(":"))
        return out

    launch_env = zero_game_layer(launch, launch_env)
    launch, launch_env = system_graphics_launch(launch, launch_env)
"""),
        "usr/local/bin/droiddeck-session" to Pair("""    comm_running() {
      local p comm
      for p in "@{2:-/proc}"/[0-9]*; do
        read -r comm 2>/dev/null < "@p/comm" && [ "@comm" = "@1" ] && return 0
      done
      return 1
    }
""", """    # Android's own loader starts DroidDeck-Bionic's Wine: such a process is named linker64, and its program is the
    # second entry of its command line.
    comm_running() {
      local p comm
      local -a argv
      for p in "@{2:-/proc}"/[0-9]*; do
        read -r comm 2>/dev/null < "@p/comm" || continue
        [ "@comm" != "@1" ] || return 0
        [ "@comm" = linker64 ] || continue
        mapfile -d '' -n 2 -t argv 2>/dev/null < "@p/cmdline" || continue
        comm=@{argv[1]:-}
        [ "@{comm##*/}" != "@1" ] || return 0
      done
      return 1
    }
"""),
        "usr/local/bin/droiddeck-seed-redists" to Pair(
            """[ -z "@{DROIDDECK_SEED_DEFERRED:-}" ] || ! pgrep -x wineserver >/dev/null 2>&1 || exit 0
""", """# Android's own loader starts DroidDeck-Bionic's Wine: such a process is named linker64, not wineserver.
wine_running() { pgrep -x wineserver || pgrep -f '^([^ ]*/)?linker64 [^ ]*/wineserver( |@)'; }
[ -z "@{DROIDDECK_SEED_DEFERRED:-}" ] || ! wine_running >/dev/null 2>&1 || exit 0
"""),
    ).mapValues { (_, pair) -> Pair(pair.first.replace('@', '$'), pair.second.replace('@', '$')) }
}
