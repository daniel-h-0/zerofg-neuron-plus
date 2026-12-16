// One upper bound for the host, client wire checks and DSP dispatch.
#pragma once
namespace zr {
inline constexpr int outputs=3;
inline constexpr int latest_mode=68;
inline constexpr bool retained_mode(int mode){return mode>=37 && mode<=latest_mode;}
}
