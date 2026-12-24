package com.droiddeck.launcher.session.zero

import java.io.File
import java.nio.file.Files
import java.nio.file.StandardCopyOption

/**
 * Makes DroidDeck-Bionic's launch script stop searching every process while a game runs.
 *
 * A game that was left running by its launcher (Skyrim by SKSE, for example) is found through `programs_left`.
 * That starts `tr` and `grep` for each process of the app, every two seconds, on the game's cores. The function
 * written here remembers the program it found and looks only at that one until it ends.
 *
 * Only a script with exactly the known function is changed. A running game keeps the script it started with.
 */
internal object ZeroLaunchScript {
    /** [tools] is Steam's compatibilitytools.d. Returns the number of scripts changed. */
    fun repair(tools: File): Int = tools.listFiles().orEmpty().filter { it.name.startsWith("DroidDeck-Bionic") }
        .count { tool -> runCatching { repairOne(File(tool, "bionic/launch.sh")) }.getOrDefault(false) }

    private fun repairOne(script: File): Boolean {
        if (!script.isFile) return false
        // One byte is one character here, so everything outside the function stays as it is.
        val fixed = fixed(script.readText(Charsets.ISO_8859_1)) ?: return false
        val part = File(script.path + ".zero")
        try {
            part.writeText(fixed, Charsets.ISO_8859_1)
            Files.setPosixFilePermissions(part.toPath(), Files.getPosixFilePermissions(script.toPath()))
            Files.move(part.toPath(), script.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING)
        } finally {
            part.delete()
        }
        return true
    }

    /** The script with the new function, or null if it is not one we know. */
    fun fixed(script: String): String? {
        val at = script.indexOf(SEARCHING)
        if (at < 0 || script.indexOf(SEARCHING, at + 1) >= 0 || TAKEN.containsMatchIn(script)) return null
        return script.substring(0, at) + REMEMBERING + script.substring(at + SEARCHING.length)
    }

    /** Names the new function uses. */
    private val TAKEN = Regex("""\b(LEFT|BORN)\b|\b(started|wine_service)\(\)""")

    // Shell text, with @ for the dollar sign.
    private val SEARCHING = """programs_left() { # a program of this prefix is still running, apart from Wine's own services and this script's helpers
  for p in /proc/[0-9]*; do
    q=@{p#/proc/}
    [ -O "@p" ] || continue
    [ "@q" = "@@" ] || [ "@q" = "@{GT:-x}" ] && continue
    c=; read -r c < "@p/comm" 2>/dev/null
    case "@c" in
      ""|wineserver|services.exe|winedevice.exe|plugplay.exe|explorer.exe|svchost.exe|rpcss.exe|conhost.exe|start.exe|\
      winemenubuilder|wineboot.exe|tabtip.exe) continue ;;
    esac
    tr '\0' '\n' 2>/dev/null < "@p/environ" | grep -qx "WINEPREFIX=@COMPAT/pfx" && return 0
  done
  return 1
}
""".replace('@', '$')

    private val REMEMBERING = """# The program found last time, as "pid start-time": while it runs, one look at it answers, without starting tr and grep
# for every process again every two seconds, on the game's cores.
LEFT=
started() { # BORN = start time of process @1, which tells it from a later one with the same number; starts no program
  BORN=; read -r BORN 2>/dev/null < "/proc/@1/stat" || return 1
  set -f; set -- @{BORN##*) }; set +f; BORN=@{20}; [ -n "@BORN" ]
}
wine_service() { # process @1 has no name (ended), or is one of Wine's own services
  c=; read -r c 2>/dev/null < "/proc/@1/comm"
  case "@c" in
    ""|wineserver|services.exe|winedevice.exe|plugplay.exe|explorer.exe|svchost.exe|rpcss.exe|conhost.exe|start.exe|\
    winemenubuilder|wineboot.exe|tabtip.exe) return 0 ;;
  esac
  return 1
}
programs_left() { # a program of this prefix is still running, apart from Wine's own services and this script's helpers
  if [ -n "@LEFT" ] && started "@{LEFT% *}" && [ "@BORN" = "@{LEFT#* }" ] && ! wine_service "@{LEFT% *}"; then return 0; fi
  LEFT=
  for p in /proc/[0-9]*; do
    q=@{p#/proc/}
    [ -O "@p" ] || continue
    [ "@q" = "@@" ] || [ "@q" = "@{GT:-x}" ] && continue
    wine_service "@q" && continue
    if tr '\0' '\n' 2>/dev/null < "@p/environ" | grep -qx "WINEPREFIX=@COMPAT/pfx"; then
      started "@q" && LEFT="@q @BORN"
      return 0
    fi
  done
  return 1
}
""".replace('@', '$')
}
