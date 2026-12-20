# Neuron+ RC1 · Android integration kit

For private integration testing. Targets Android 13 arm64. Check `ARCH.txt` for the required Hexagon target. Use only the matching kit. Both sizes are cross-compiled. Hardware acceptance for this build is pending. This kit contains no driver, firmware, boot service or installer.

## Connect a host

1. Select **one** matching directory, `720` for 1280×720 or `1080` for 1920×1080. Keep its `owner` and `libresident_skel.so` together. Each worker has fixed geometry even though the soname is identical. Your host provides a working FastRPC environment and an authorized DSP library path.
2. From a C++ Android target, `include(path/to/NeuronPlus.cmake)` and `target_link_libraries(your_target PRIVATE NeuronPlus::inline)`. The public C header is `inline.h`. No FastRPC dependency belongs in the app.
3. The host starts the owner with its end of a private connected Unix `SOCK_SEQPACKET` pair as an inherited descriptor numbered at least 3. The single command argument is that descriptor number. Close unused ends. Pass the app end once to `zfn_open` or `zfn_open_clocked`. Open consumes the descriptor even on failure.
4. Start with **mode 69**. Use real sample timestamps when available. Try mode 71 for a single midpoint, especially scrolling 2D scenes. Supply one to four workers and a supported corner from 1 to 3. Keep one serialized session per stream.
5. Follow `INLINE.md` for image acquisition, queue transfers, progressive release and failure handling. On terminal failure present real frames only, drain consumers, close and reopen. Never present a failed output. Reset history on a seek, discontinuity or rewritten previous frame.

The owner requests a 128 KiB cDSP RPC thread stack before opening the worker. Camera recovery can exceed the 16 KiB default on v73. A rejected stack request ends setup with an `RPC stack` error. Keep presenting real frames if setup fails.

## Acceptance

In the selected directory, `./probe ./owner clip.rgba` exercises the client with at least 17 tightly packed opaque RGBA8 pictures at the matching size. Run only in a configured test environment. The probe uses CPU buffer access. Check phase order, output fences, cuts, source resets and a full compositor run separately. Validate both sizes, the intended Turnip build and contention with a game before making performance claims. The host owns pacing.

Use `sha256sum -c SHA256SUMS.txt` at the archive root. Keep the worker and client from this build together. The upstream attribution file describes source materials. Original Neuron+ code is dual licensed under Apache-2.0 or GPL-2.0-or-later. Separate terms apply to SDKs and binaries.
