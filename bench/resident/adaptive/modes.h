// One upper bound for the host, client wire checks and DSP dispatch.
#pragma once
namespace zr {
inline constexpr int outputs=3;
inline constexpr int latest_mode=70;
// Modes 10-18 and 20-22 were early experiments. Commit 01ae0c8d is the last that runs them.
inline constexpr bool served_mode(int mode){return mode==19 || (mode>=23 && mode<=latest_mode);}
inline constexpr bool retained_mode(int mode){return mode>=37 && mode<=latest_mode;}
}
