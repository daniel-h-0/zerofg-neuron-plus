#!/usr/bin/env bash
# Run the actual routing, outcome and report code with simulated device properties.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
temp=$(mktemp -d)
cd "$temp"
cat > Build.kt <<'END'
package android.os
object Build { object VERSION { val SDK_INT = System.getenv("API").toInt() } }
END
cat > SocNames.kt <<'END'
package com.droiddeck.launcher.gpu
object SocNames {
    fun model() = System.getenv("CHIP")
    fun normalizedModel(m:String) = m.trim().uppercase().removePrefix("QTI ").trim()
}
END
cat > UpscaleComponent.kt <<'END'
package com.droiddeck.launcher.session
object UpscaleComponent {
    fun packArch(s:String, platform:String) = if(s.startsWith("SM8550")) "v73" else null
    fun npuArch() = System.getenv("ARCH")
}
END
cat > Test.kt <<'END'
package com.droiddeck.launcher.ui
internal typealias SettingsMap = Map<String,String>
fun main(args:Array<String>) {
    val dst = "workers/1080/libresident_skel.so"
    check(Phone.available() == (args[0]=="yes"))
    check(Phone.destination(dst) == if(args[1]=="v73") dst else null)
    check(Phone.destination("v81/"+dst) == if(args[1]=="v81") dst else null)
    check(Phone.destination("layer") == "layer")
    val ok = listOf("HTP ready 5100 us + 140 us", "residual_layout_verified=2073600",
        "private log line", "local calls=14 reloads=0 losses=0", "PASS pairs=6")
    check(Phone.verdict(0,ok).startsWith("Passed"))
    check(!Phone.verdict(1,ok).startsWith("Passed"))
    check(!Phone.verdict(0,ok.dropLast(1)).startsWith("Passed"))
    check(Phone.verdict(1,ok.take(2)+"FAIL: HVX generation").contains("Neuron+ generation"))
    check(!Phone.report(true,"Failed at /private/path","idle",mapOf("secret" to "data"),false).contains("private"))
    val report = Phone.report(false,Phone.verdict(0,ok),"idle",emptyMap(),true)
    check(!report.contains("private") && report.contains("calls=14"))
    println(Phone.summary(Phone.available()))
}
END

cache="${GRADLE_USER_HOME:-$HOME/.gradle}/caches/modules-2/files-2.1"
libs=$(find "$cache" -type f \( -name 'kotlin-*-2.1.0.jar' -o -name 'kotlinx-coroutines-core-jvm-*.jar' -o -name 'annotations-*.jar' -o -name 'trove4j-*.jar' \) | paste -sd:)
java -cp "$libs" org.jetbrains.kotlin.cli.jvm.K2JVMCompiler -no-reflect -no-stdlib -classpath "$libs" -d classes "$here/../ui/Phone.kt" ./*.kt
test_route() {
    API="$1" CHIP="$2" ARCH="$3" java -cp "classes:$libs" com.droiddeck.launcher.ui.TestKt "$4" "$5"
}
test_route 36 SM8850-AC v81 yes v81
test_route 35 'QTI SM8850' none no v81
test_route 35 SM8850 v73 no v81
test_route 33 SM8550 v73 yes v73
test_route 32 SM8550 v73 no gpu
test_route 34 SM8750 v79 no gpu
test_route 36 SM8845 v81 no gpu
test_route 36 unknown v81 no gpu
