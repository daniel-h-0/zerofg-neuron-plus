#!/usr/bin/env bash
# JVM tests. Use the pinned project's populated Gradle cache. No Android device required.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
temp=$(mktemp -d)
cd "$temp"
trap 'rm -f Build.kt SystemClock.kt SocNames.kt UpscaleComponent.kt Test.kt tests.jar; rmdir "$temp"' EXIT
cat > Build.kt <<'END'
package android.os
object Build { object VERSION { val SDK_INT = System.getenv("API").toInt() } }
END
cat > SystemClock.kt <<'END'
package android.os
object SystemClock {
    var now = 0L
    fun elapsedRealtime() = now
}
END
cat > SocNames.kt <<'END'
package com.droiddeck.launcher.gpu
object SocNames {
    fun model() = System.getenv("CHIP")
    fun normalizedModel(m: String) = m.trim().uppercase().removePrefix("QTI ").trim()
}
END
cat > UpscaleComponent.kt <<'END'
package com.droiddeck.launcher.session
object UpscaleComponent {
    @Suppress("UNUSED_PARAMETER")
    fun packArch(s: String, platform: String) = if (s.startsWith("SM8550")) "v73" else null
    fun npuArch() = System.getenv("ARCH")
}
END
cat > Test.kt <<'END'
package com.droiddeck.launcher.session.zero
internal object ZeroAssets {
    val hashes = if (System.getenv("V81") == "yes") mapOf("v81/workers/" to "present") else emptyMap()
}
fun main(args: Array<String>) {
    check(ZeroDevice.available() == (args[0] == "yes"))
    check((ZeroDevice.target ?: "gpu") == args[1])
    println(ZeroDevice.summary(ZeroDevice.available()))
}
END
cache="${GRADLE_USER_HOME:-$HOME/.gradle}/caches/modules-2/files-2.1"
libs=()
for name in kotlin-compiler-embeddable-2.1.0 kotlin-stdlib-2.1.0 kotlin-script-runtime-2.1.0 \
            kotlin-reflect-1.6.10 kotlin-daemon-embeddable-2.1.0 trove4j-1.0.20200330 \
            annotations-13.0 kotlinx-coroutines-core-jvm-1.6.4; do
    jar=$(find "$cache" -type f -name "$name.jar" -print -quit)
    [[ -f "$jar" ]] || { echo "Gradle cache is missing $name" >&2; exit 1; }
    libs+=("$jar")
done
java -Xmx1g -cp "$(IFS=:; echo "${libs[*]}")" org.jetbrains.kotlin.cli.jvm.K2JVMCompiler \
    -no-reflect -no-stdlib -jvm-target 17 -Werror -classpath "${libs[1]}:${libs[6]}" -d tests.jar \
    "$here"/../core/*.kt "$here/../android/ZeroDevice.kt" "$here/../android/ZeroReadings.kt" \
    "$here/../test/ZeroCoreTest.kt" ./*.kt
package=com.droiddeck.launcher.session.zero
java -cp "tests.jar:${libs[1]}" "$package.ZeroCoreTestKt"
test_route() {
    API="$1" CHIP="$2" ARCH="$3" V81="${6:-yes}" java -cp "tests.jar:${libs[1]}" "$package.TestKt" "$4" "$5"
}
test_route 36 SM8850-AC v81 yes v81
test_route 35 'QTI SM8850' none no v81
test_route 35 SM8850 v73 no v81
test_route 35 SM8850 v81 no gpu no
test_route 33 SM8550 v73 yes v73
test_route 32 SM8550 v73 no gpu
test_route 34 SM8750 v79 no gpu
test_route 36 SM8845 v81 no gpu
test_route 36 unknown v81 no gpu
