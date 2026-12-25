# Notes of 18 and 19 December 2026: jitter direction, and what the Pathogenic records show

> A dated record from between Zero 02 and Zero 03, kept for its measurements. For the current state see the [release guide](README.md). "Thor" means AYN Thor, Hexagon v73, Adreno 740. The full status page of that day is [in the history](https://github.com/daniel-h-0/zerofg-neuron-plus/blob/dd-zero-13/integration/droiddeck-zero-02/HISTORY.md).

1. **The game layer switched itself off in at least one DXVK game.**
   The [layer](zerosr/layer/jitter_trial_layer.c) of that day refused `mode=spirv` when the
   application passed the `bufferDeviceAddress` feature structure with the feature left off. It logged
   `<device>: OFF (bufferDeviceAddress disabled by application)`.
   - Seen on 18 December in Gloomwood on DD-Turnip 1.8.0 on the Thor. No sample positions were injected, and
     upscaling ran from single frames.
   - The game picture gives no sign of it. By the code, the Zero readings in the app then show
     `Four-step jitter history on 0/N frames` and no reason. That screen was not looked at during the run.
   - The [layer of Zero 02](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/dd-zero-02/integration/droiddeck/layer) predates this
     change. It switches the feature on in the application's structure instead of refusing, so Zero 02 does
     not fail this way.
   - **A fix ran on the Thor on 18 December, 23:28 to 23:42 UTC, and it works at the layer.** It creates the
     device from a private copy of the feature list with the feature switched on, and leaves the application's
     structure untouched. In Gloomwood, both Vulkan devices of the game then logged `ACTIVE mode=spirv`, where
     the unfixed layer had logged `OFF` twice. The layer jittered the 3D title scene, about 297 draws
     a frame.
   - **Behind it a second stop appeared.** About a minute and a half after the game started, the
     compositor's own check (the TAA probe in
     [jitter_sr_hook.h](zerosr/compositor/jitter_sr_hook.h)) measured a shift gain of
     0.333, logged `TAA probe AUTO-SKIP` and switched the layer off for that process.
     80 frames had a full jitter history by then, and none after. The same game had passed this check by
     17 December with older builds, at gains of 1.033 and 0.651.
   - **A second run found the reason, for this game: the layer picks the wrong vertical jitter direction.**
     It ran on the Thor on 19 December, 02:18 to 02:59 UTC, in a local diagnostic build that carries the layer
     fix and the two proposals below, with the automatic skip switched off (`auto_skip_taa=0`). One game
     process, the same title scene, no input. Between the readings below only the layer's `flip_y` setting
     changed, and the layer took each change up while the game ran.
     - With the layer's own choice (`flip_y=auto`), the layer reported the vertical direction as flipped. The
       check found that the picture does not follow its labels and held the resolve. That verdict comes from
       the position check below, which the source of that day did not have. The reason it logs, "no
       jitter in this game's picture", misnames what happened here.
     - With `flip_y=0` forced, the layer reported the direction as not flipped. The check passed 1.7 s after
       the change (`TAA probe PASS`, gain 1.021). The counter of frames with a full jitter history then rose
       by 2700 over the 2700 frames of the next 90 s.
     - With the launch settings back, the check refused again within 4 s and that counter stopped.
     - Frames dumped in both states agree with that, though the analyser of record formally refuses them
       because the title scene has moving parts (see the next point). With the layer's choice the picture
       moves as labelled sideways and opposite to its labels vertically. With `flip_y=0` it moves as
       labelled both ways, at 0.99 of the labelled size, with no lag, to under 0.01 px.
   - **How far that reading goes.**
     - The run's plan fixed a rule for the dumped frames in advance, and that rule needs a still scene. Parts
       of the title scene move, so by the plan's own rule the frames name no direction. The fit above comes
       from the same frames, outside that rule. The conclusion rests on three records that agree: the check,
       the flag the layer reported, and the fit.
     - One game was tested. No rule for the direction was tried against a second title.
     - The first run measured a gain of 0.333. A host simulation of one direction opposite at full response
       gives 0.40. The difference is not explained.
     - The picture was not judged. The gain and the frame counts are counters, and no output frame was kept.
     - Why the layer's rule is wrong for this game is not established. The layer takes the direction from the
       sign of the viewport height of a scene draw
       ([jitter_trial_layer.c](zerosr/layer/jitter_trial_layer.c)). How the game
       stores its scene has not been read, in the game or in its translation layer.
   - **The two proposals.** One checks that the picture really moves with the injected positions before the
     resolve trusts them. The other lets the app capture the layer's log. The log capture is how the refusal
     above was found.
   - **What came of it.** All of this is in the current source. The layer creates the device from a private
     copy of the feature list, the compositor checks the positions and corrects the vertical direction
     ([settings](zerosr/SETTINGS.md), `verify_jitter` and `auto_flip_y`), and the app captures the log.
   - **The direction fix (compositor only, 2026-12-19).** The compositor's own jitter check also tests
     whether the picture moves opposite to the vertical label. When four of its windows covering all four
     starting phases read that way, it inverts the vertical label for that game process (its check, its
     history and the reconstruction), logs `TAA probe FLIP-Y`, and then checks again against the corrected
     labels. The layer is unchanged. The setting `auto_flip_y=0` switches it off (default on).
     - On a desktop host it is built and tested with unit tests, a software-Vulkan run in which a
       synthetic picture with an inverted vertical flips once and then passes while a correct picture never
       flips, and a pixel test of the reconstruction with the mirrored jitter pattern.
     - **On the Thor, 19 December, 13:44 UTC: Gloomwood only, on a local diagnostic build.** At launch the
       check found the picture moving opposite to the vertical label (gain 0.117 against the labels as
       given, 0.873 against the labels with the vertical inverted), logged `TAA probe FLIP-Y`, and then
       passed at a gain of 0.993, with locked draws rising. A reading of dumped pixels found the corrected
       labels right in 22 of 22 readings. With the fix switched off (`auto_flip_y=0`) the check refused the
       game as before (DEAD). With the layer's `flip_y=0` set by hand, the check left the labels alone and
       the pixels read right in 20 of 20. No automatic skip was logged.
     - Not shown: any other game. Skyrim Special Edition was the control title. In 300 s at the main menu the
       compositor's check reached no verdict (one waiting line, 0 locked frames), although the layer was
       jittering, so whether the direction try leaves a right-way-up game alone was not read that day.
     - It does not handle exchanged axes or a label that lags its picture, and with the GRID2X2 pattern a
       label two frames early looks the same to it as an inverted vertical. At the check's default level the
       frames before the flip are resolved with the uncorrected labels.
2. **The Pathogenic records do not qualify the jitter resolve.** In a check on 18 December, Pathogenic's
   picture did not move with the injected sample positions (`mode=spirv`, `require_depth=1`, `w_guard=1`).
   [PATHOGENIC.md](zerosr/measurements/PATHOGENIC.md) stands for frame generation, pacing and
   the correction counters. It says nothing about reconstruction from jitter.
