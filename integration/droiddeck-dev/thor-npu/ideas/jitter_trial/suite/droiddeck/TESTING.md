# DroidDeck Zero 01

Private arm64 test build based on DroidDeck 0.8.0085, revision `c83d4bc`.
Install **DroidDeck-Zero-01-arm64.apk** beside regular DroidDeck. Use the
primary Android user. Allow several GiB for a fresh Linux environment.
It has its own game settings and sign-in. Do not run the same game from
both installations at once. Use matching Zero builds for updates.

## First run

1. Choose **Zero Lab** on the Steam page, or open its launcher icon.
2. On a Hexagon v73 handheld with the DSP already running, open **Status**
   and tap **Test both NPU workers** before starting a session. It checks
   SR, generation and output buffers without a game. The app does not
   request root, start the DSP or install a persistent worker.
3. Start with **Lite + GPU** on other devices. The GPU route requires a
   compatible Vulkan driver. If available, use Turnip for both the game
   and the compositor. Record the two driver versions.
4. Set the game to **1280 × 720**, the output to **1920 × 1080** and the
   display to **120 Hz**. Keep any extra in-game upscaler off. Turn off
   other limiters for the layer pacing tests, including Gamescope.
5. During play open **Frame Generation → Zero Lab**. Taps apply globally
   within this test app. Give the engine a few seconds after switching.
   Restart after changing pipeline filters. The **Load / Omit** switch
   takes effect on the next session.

## Comparisons

| Question | Save A | Save B |
|---|---|---|
| What does the NPU do for generation? | Lite + GPU | Lite + N+ |
| What happens when both networks use Hexagon? | Lite + N+ with a 60 FPS cap | Paired 60 |
| Is the queue wait helping? | Paired 60 | Paired 60 with the maximum wait set to Off |
| Is jitter helping? | Paired 60 with the wait off | Same settings with the pattern off |

Tap **Save A** and **Save B** after configuring each side. Use **Load A**
and **Load B** on the same repeatable camera turn. Include a stationary
HUD, small text, thin geometry and a bright moving edge. The 25 ms wait
is a ceiling. Paired SR uses one extra source frame. For heavier games try
**Paired 40** or **Adaptive**. Start at ×2. Treat higher factors, other
Neuron modes and Grid Full as experiments.

**Development source only (after Zero 02).** One cap changes more than the rate. With Grid Lite, Neuron+ or ZeroFG GPU
generation, jitter on and the source cap at exactly 60, the app also writes
`queue_us=25000` and `queue_next=2` for the game layer. **Lite + N+ with
a 60 FPS cap** is such a run. What the two lines do depends on the rest of
the build. They ask the layer to wait up to 25 ms for the compositor's
receipt of the previous frame. A layer that knows `queue_next` applies
that wait and the cap on entry to the next frame. A layer that predates it
ignores the line and keeps both after the present. Either wait needs a
compositor that writes a receipt on the Grid Lite route. The panel has no
switch for this and the copied report lists saved settings only, so name
the cap and the build with the result. Other caps, other routes and every
paired preset are written as before.

**Status** separates the game's Vulkan activity, the compositor's last
30 new inputs, and a completed Neuron+ pair. A lock means the phase was
matched. Check HTP coverage, too. A missed NPU frame never selects GPU
generation. A missing correction leaves the base reconstruction in place.
A high reported game rate alone cannot verify scanout or latency.

**Reset** hands FG back to DroidDeck and turns off ZeroSR, injection and
the layer cap. **All off** also disables the usual DD frame generator.
For comparison without any game layer, use All off, choose **Omit** under
Profiles and restart the session. Restore **Load** before the next jitter
or pacing test.

Please include the build, device, game, resolution, refresh rate, both
drivers, cap, preset, any edits and the Status readout with each result.
If a game exits, include the last setting changed. Avoid sharing account
details, full logs or saves.

## Build identity

- Package `com.droiddeck.launcher.zero`
- SHA-256 of APK `eb9d223a6fb5b759e4bd7a32521993871cc255e5108311361475784bf2c9ce05`
- Signing certificate SHA-256 `0fc8c0e681fdd383a17e763f32940898e48099670876f6f90234068eb84ac8f2`

The v73 workers target Android 13 or newer. The test build includes
DroidDeck and the required runtime components. See the bundled
`assets/zero/COPYING` and `NOTICE.txt` for notices.
Keep this build within the private test group.
