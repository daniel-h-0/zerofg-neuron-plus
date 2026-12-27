# The Lab base omits the optional priority hook. Use the configured targets,
# never the presence of a .so left over from a previous build.
function Get-ZeroTurnipHooks([string]$Build) {
    $targets = Get-Content -LiteralPath "$Build/CMakeFiles/TargetDirectories.txt" -ErrorAction Stop
    foreach ($name in 'main_hook', 'hook_impl', 'kgsl_priority_hook') {
        if ($targets -match "[/\\]adrenotools[/\\]src[/\\]hook[/\\]CMakeFiles[/\\]$name\.dir$") {
            $name
        } elseif ($name -ne 'kgsl_priority_hook') {
            throw "Missing adrenotools target $name in $Build"
        }
    }
}
