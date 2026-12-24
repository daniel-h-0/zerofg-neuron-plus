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
 * Only a script with exactly the known function, or with the Lab's own earlier one, is changed. A running game keeps the script it started with.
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
        val known = listOf(SEARCHING, EARLIER).singleOrNull { it in script } ?: return null
        val (before, after) = script.split(known).takeIf { it.size == 2 } ?: return null
        if (TAKEN.containsMatchIn(before) || TAKEN.containsMatchIn(after)) return null
        return before + REMEMBERING + after
    }

    /** Names the new function uses. */
    private val TAKEN = Regex("""\b(LEFT|ID)=|\$\{?(LEFT|ID)\b|\bprocess_id\b""")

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

    /** What the Lab wrote before: it took a program that ended, but whose parent never asked for its result, for running. */
    val EARLIER = """# The program found last time, as "pid start-time": while it runs, one look at it answers, without starting tr and grep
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

    /** The same text as in DroidDeck's pull request 4845, so a DroidDeck that has it is left alone. */
    private val REMEMBERING = """process_id() { # ID = number, name, start time and environment address (an exec moves it) of process @1, empty once it
  # ended (a zombie too); starts no program
  local s
  ID=
  read -r s 2>/dev/null < "/proc/@1/stat" || return
  set -- "@{s%) *})" @{s##*) }
  case "@2" in [ZXx]) return ;; esac
  [ -n "@{21}" ] && ID="@1 @{21} @{49}"
}

# The program programs_left found last. A search starts tr and grep per process, on the game's cores, and runs again only
# once this program ended, started another in its place or changed its name (Wine's services start under their loader's).
LEFT=
programs_left() { # a program of this prefix is still running, apart from Wine's own services and this script's helpers
  if [ -n "@LEFT" ]; then
    process_id "@{LEFT%% *}"
    [ "@ID" = "@LEFT" ] && return 0
    LEFT=
  fi
  for p in /proc/[0-9]*; do
    q=@{p#/proc/}
    [ -O "@p" ] || continue
    [ "@q" = "@@" ] || [ "@q" = "@{GT:-x}" ] && continue
    process_id "@q" # before the name is checked: a service that takes its name in between must not be kept
    c=; read -r c < "@p/comm" 2>/dev/null
    case "@c" in
      ""|wineserver|services.exe|winedevice.exe|plugplay.exe|explorer.exe|svchost.exe|rpcss.exe|conhost.exe|start.exe|\
      winemenubuilder|wineboot.exe|tabtip.exe) continue ;;
    esac
    tr '\0' '\n' 2>/dev/null < "@p/environ" | grep -qx "WINEPREFIX=@COMPAT/pfx" && LEFT=@ID && return 0
  done
  return 1
}
""".replace('@', '$')
}
