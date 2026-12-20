# Shared by the native compositor and the offscreen probe.
function Get-ZeroNdkHost([string]$NdkRoot) {
    if ($IsLinux) {
        $tag = 'linux-x86_64'
        $exe = ''
        $generator = 'Unix Makefiles'
    } elseif ($IsWindows) {
        $tag = 'windows-x86_64'
        $exe = '.exe'
        $generator = 'MinGW Makefiles'
    } else {
        throw 'Zero native builds support Linux and Windows x86-64 hosts'
    }
    [pscustomobject]@{
        Generator = $generator
        Make = "$NdkRoot/prebuilt/$tag/bin/make$exe"
        Bin = "$NdkRoot/toolchains/llvm/prebuilt/$tag/bin"
        Exe = $exe
    }
}
