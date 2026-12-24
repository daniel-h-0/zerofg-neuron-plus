package com.droiddeck.launcher.session.zero

import java.io.File

/**
 * Lets DroidDeck's guest scripts see that a game of DroidDeck-Bionic runs.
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
    const val MARK = "zero-wine-guard-1"

    /** Changes [staged], the copy of the script [asset], before it takes its place. */
    fun repair(asset: String, staged: File) {
        if (asset !in SCRIPTS) return
        // One byte is one character here, so everything else stays as it is.
        runCatching { fixed(asset, staged.readText(Charsets.ISO_8859_1))?.let { staged.writeText(it, Charsets.ISO_8859_1) } }
    }

    /** The script that sees DroidDeck-Bionic's Wine, or null if it is not one we know. */
    fun fixed(asset: String, script: String): String? {
        val (known, new) = SCRIPTS[asset] ?: return null
        val (before, after) = script.split(known).takeIf { it.size == 2 } ?: return null
        return before + new + after
    }

    // Shell text, with @ for the dollar sign.
    private val SCRIPTS = mapOf(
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
