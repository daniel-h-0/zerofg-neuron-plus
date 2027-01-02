# Neuron+ frame generation

[Overview](../README.md) · [Mode guide](#mode-guide) · [Android integration](../bench/resident/present/link/APP.md) · [Tests and diagnostics](validation.md)

In the [desktop example](../examples/pair.cpp), the skyline moves 48 pixels left between input frames A and B. The ring stays fixed. At the midpoint, the correct displacement is 24 pixels left for the skyline and zero for the ring, even when both occupy the same tile.

Neuron+ tests several candidate motions per tile. At each output time it compares samples from both inputs along each trajectory. A wrong choice can produce a rectangular patch, a doubled edge or a missing stroke. [Midpoint error maps](../examples/README.md#midpoint-error-map)

## Source pair processing

The scalar renderer implements the sequence below in [`Work::run`](../bench/resident/adaptive/pipeline.h). The [Hexagon worker](../bench/resident/worker.cpp) distributes these stages across HVX vector threads and changes the memory schedule at 1080p. The backend uses explicit matching rules and requires no learned weights or inference runtime.

| Stage | Per-pair operation | Diagnostic |
| --- | --- | --- |
| Prepare | Reduce each incoming image to quarter- and eighth-resolution luma. Keep full-resolution color for later checks. | [`engine.h`](../bench/resident/engine.h), [`pyramid.h`](../bench/resident/adaptive/pyramid.h) |
| Classify | Test for a duplicate or a global exposure change. For a moving pair, classify a possible cut after matching. | [`transition.h`](../bench/resident/adaptive/transition.h) |
| Match | Estimate displacement on a 32×32 grid, then refine promising moves against full-resolution samples. | [`refine.h`](../bench/resident/adaptive/refine.h) |
| Choose | Collect neighboring votes and, in recent modes, compare the original field with one centered on the motion midpoint. | [`consensus.h`](../bench/resident/adaptive/consensus.h), [`midpoint.h`](../bench/resident/adaptive/midpoint.h), [`overlap.h`](../bench/resident/adaptive/overlap.h) |
| Render | Reuse these decisions across the batch. Compute sample positions, visibility and color separately at each requested time. | [`warp.h`](../bench/resident/adaptive/warp.h), [`stagger.h`](../bench/resident/adaptive/stagger.h) |

### 1. Displacement search

A 32×32 patch occupies just 4×4 samples on the eighth-resolution grid. The wide search tests 421 displacements. It searches densely near zero and skips alternating positions farther out. The maximum horizontal reach is 192 full-resolution pixels and the maximum vertical reach is 64. At the largest vertical displacements the horizontal range narrows.

![All 421 displacement candidates. The central 15 by 9 grid is dense. The outer positions alternate, and the search narrows at the upper and lower edges.](figures/search.svg)

The axes use full-resolution pixels, with positive y pointing down. The skyline displacement of −48 pixels is six grid steps left of the origin, inside the dense search region.

The cost checks the patch at its original location in A against a shifted patch in B, and also checks the original B location against a reverse shift in A. This helps avoid a cheap match between two unrelated flat areas. A small penalty favors shorter moves. The order of candidates resolves ties consistently.

Full-resolution refinement starts from the center tile and its left, right, upper and lower neighbors. It keeps zero motion as a competitor. When a match needs refinement, the search tries horizontal and vertical steps of 4, 2 and 1 pixels. A strong stationary match can bypass that work.

![The 920 refined tile choices in the skyline. 619 match the 48-pixel pan, 258 choose zero and 43 choose a different shift.](figures/field.svg)

This is the [desktop example](../examples/pair.cpp) at 720p ×4 in mode 38. Each square shows one entry in `State::fine` before votes or midpoint correction. The last row covers only 16 image lines. The smooth upper sky has no horizontal detail to track, so zero displacement can have the lowest cost there. Around the white ring, adjacent tiles can disagree even when they contain parts of the same stroke.

### 2. Two-layer motion detection

A vote counts repeated **displacements**, not similar colors. The initial vote uses a 5×5 neighborhood clipped at the frame edges. If it has no clear winner, the component-wise median of the center and four neighbors suppresses isolated bad vectors. A larger vote can supply a second layer when both motions recur. A stationary layer can still hide a moving one.

The distinction matters on the ring. The skyline may win most of the votes and still be the wrong source for a thin arc. Mode 37 retains the original two-layer decision when midpoint correction would erase it. Mode 38 can merge nearby motions when the raw matches are uniformly weak. A convincing local match prevents that merge.

A single 32×32 grid can leave a visible seam. The staggered path evaluates a second grid offset by 16 pixels on each axis. Near a seam, the other grid has a better-centered view. Both predictions read the real inputs, so the result does not depend on the order in which adjacent output tiles finish.

### 3. Sampling at the requested phase

For a point `p` in the output, displacement `v` from A to B and time `t` between 0 and 1, the basic trajectory reads A at `p − t·v` and B at `p + (1 − t)·v`. Edge clamping, visibility and the stationary checks can change what survives in the output. The skyline moves left, so its horizontal displacement is −48.

![Between the same real frames A and B, ×2 produces one midpoint, ×3 produces two images at thirds and ×4 produces three at quarters.](figures/phases.svg)

| Factor | Generated times | Skyline positions relative to A | Color source on a cut |
| --- | --- | --- | --- |
| ×2 | ½ | −24 px | A |
| ×3 | ⅓, ⅔ | −16, −32 px | A, B |
| ×4 | ¼, ½, ¾ | −12, −24, −36 px | A, A, B |

A ×4 call has **three** outputs. The two real frames stay with the presenter. Thirds have their own sampling and rounding rules. Substituting the nearest quarter changes both where the sample comes from and how much it contributes.

At a foreground edge, one endpoint can reveal a background pixel while the other hides it. The renderer compares endpoint agreement, the alternative motion and the unwarped samples. [Stationary-stroke checks](../bench/resident/adaptive/occlusion.h) can flag a sampling footprint that touches a fixed overlay even when its center misses the stroke.

With the main and offset grids, two samples can each match their own trajectory perfectly while predicting different colors. This happens on repeating patterns. Previously a perfect main-grid match always won. From mode 45, [the spatial weights](../bench/resident/adaptive/stagger.h) break that tie. A perfect main match still wins outright against an imperfect neighbor. Where one motion is correct and the other lands on a nearby copy, averaging them can create a ghost.

### 4. Stationary edge protection

In mode 46 the [overlay check](../bench/resident/adaptive/fixed.h) looks at four neighboring 4×4 luma cells. A high-contrast straight edge has to stay quiet in both real frames. A weaker edge needs contrast in both directions. One pass builds flags for the whole pair. The final decision is per pixel and per output time, including for thirds.

An eligible pixel keeps its screen position only when its real colors are close and the moving prediction is much farther from their temporal blend. This can restore text even with a little transparency or compression noise. A moving fence that lines up again can fool the test. Compare the [lab's overlay and thin-object scores](../bench/resident/adaptive/lab/README.md) together. This is an integer rule. It uses no learned weights.

## Special cases

* **No change.** A cheap luma test can propose a duplicate. The worker compares the full pixel data before copying A into every generated slot.
* **Exposure change.** If the sampled luminance changes consistently across a stationary image, the worker blends at fixed coordinates. This avoids inventing motion during a fade.
* **Scene cut.** Poor coarse and fine matches, too few coherent neighbors and no convincing exposure explanation can trigger a cut. An ordinary cut repeats the nearest endpoint, with ties going to A. From mode 42, a camera-motion check can veto a proposed cut.
* **Two translating surfaces.** Modes 43 and later can branch after coarse search. [`Sheets`](../bench/resident/adaptive/sheets.h) tests an opaque translating foreground and a second background motion on separate sample sets. Repeated patterns can admit several shifts, so the masks must agree across source coordinates. The background can still cut while the foreground survives. Weak fits return to local motion. A valid pair can have `separated=0`.
* **Two flat colors over a moving surface.** Mode 47 first checks for two frequent colors on high-change pairs. [`Coats`](../bench/resident/adaptive/coats.h) tries translations up to 24 pixels on each axis. It verifies the top mask on separate strips, then tests the lower mask only where both frames expose it. The background search ignores both colors. A weak fit gets a finer search before the edit test. Each output moves the two masks in order, filters only visible background taps and takes the background from one side of an edit. A rejected fit still gets the usual two-surface and local checks.
* **Repeated stripes with a moving outline.** Mode 48 also checks the palette on lower-change pairs. When the earlier surface fits fail, [`Envelope`](../bench/resident/adaptive/envelope.h) looks for the same dense pattern and a visible boundary in both inputs. A shift by one stripe or by five stripes can match the interior equally well. The boundary chooses the neighborhood to search. Agreeing rows support a horizontal search in 64-pixel steps, with a fractional estimate from three costs around each minimum. Both the alignment check and the per-pixel color check must pass before that motion contributes. A full-screen periodic signal with no outline remains ambiguous. A tile can skip the ordinary renderer only after every pixel passes at all requested times.
* **Filtered edges.** Mode 49 estimates how much of a pixel a moving bar covers. A pixel halfway between the two stripe colors may reach one of them after shifting by just half a pixel. This option keeps the transition sharper. It can also exaggerate individual errors.
* **Moving foreground across a cut.** From mode 44, low background agreement can trigger a second sample before the cut decision. With both `cut=1` and `separated=1`, the renderer keeps the foreground moving but takes every color from the single endpoint in the table. It holds visible background pixels in place. If the moving mask uncovers a pixel, the renderer borrows a nearby sample along that motion in the same endpoint. This cannot recover background detail hidden in that input. The [cut example](../examples/README.md#motion-across-a-scene-cut) includes both an accepted and a rejected match.

## Camera rotation estimation

Consider a horizontal turn in an ordinary 120° perspective view. For a small turn the scenery at the left and right edges sweeps across the screen about four times as fast as at the center. Scrolling a flat map moves every column by the same amount. Both can look like a pan over a single small patch.

[View](../bench/resident/adaptive/view.h) looks for evidence across the whole pair. It reuses the existing coarse vectors and two quarter-resolution luma grids. A turn about a fixed camera center can be explained [without knowing the scene depth](https://visionbook.mit.edu/homography.html). Once the camera translates, [nearby objects can move much faster](https://visionbook.mit.edu/2d_motion_from_3d.html). Sprites and menus can move independently in either view.

* Fit translation, zoom, roll and curvature using groups of mutually consistent matches. A separate initialization uses the radial pattern of very wide horizontal turns. Refine the parameters against luma samples. Especially clear horizontal patterns can use a constrained perspective, Panini or equidistant fit.
* Compare the result at a different set of locations with staying still, a constant translation and fits that ignore one spatial axis. When much of the screen is stationary, also check for a common velocity along either axis and test what happens if one velocity component is frozen. Separately scrolling layers can fool a flexible curve.
* A fit can overrule a possible edit only with additional evidence of continuity across the image. A weak fit can help with a match without getting to replace the whole motion field.
* For a strong fit, [Project](../bench/resident/adaptive/project.h) traces back from the output to the two original images at the requested time. It uses local changes in the velocity to bend the path. It shares that calculation across timestamps, samples in strips, checks for off-screen sources and restores stationary edges. At 1080p it can read the original pair when a strip needs pixels outside the current windows.

The coefficient ratio for an ideal horizontal perspective turn is approximately `qx / tx = tan²(horizontal FOV / 2)`. This interpretation breaks down during translation or with other projections. No game-specific FOV, camera metadata, scene depth or intermediate undistorted image is needed. The fit uses floating point. The renderer quantizes displacements to sixteenths of a pixel.

### Steep turns and narrow lenses

Mode 58 looks for a pattern that survives when corners move beyond the local search. During a horizontal turn the *vertical* motion changes sign across the horizontal and vertical midlines. A vertical turn has the corresponding pattern in horizontal motion. The solver tests the signs in all four quadrants and uses the better supported axis. It measures both axes in units of half the screen width, even for a vertical turn. If the image rejects this initial estimate, the ordinary fit still gets a chance.

There is a separate problem at the other end of the range. A narrow lens can move the center by hundreds of pixels with very little motion perpendicular to the turn. A horizontal search on three strips can reach half the image width. Extra samples test whether adding the predicted vertical displacement actually improves alignment. This helps distinguish the turn from fast horizontal scrolling.

Once a camera explains the whole pair, the renderer estimates how fast displacement changes along each axis. It can use strips as small as 8 by 4 pixels near a steep bend while leaving a flat region at 32 by 16. The HVX path combines four neighboring 8-pixel groups into one 128-byte row. The fine strips can cost more even on a frame where the camera fit is better. A strong camera can still carry an independently moving object the wrong way.

[Compare a controlled turn with a scroll](../examples/README.md#camera-rotation-and-flat-scrolling) or [inspect a recorded sequence](../examples/README.md#sequence-scoring).

### Diagonal turns and overlays

Consider a player looking up while turning right. A single yaw estimate can fit the middle and miss two corners. Mode 60 fits the **change in displacement across the screen**. Use [the two-input example](../examples/README.md#diagonal-turns-with-a-fixed-meter) to see when this helps.

* First try the established single-axis fit. On a miss or a weak fit, the [camera solver](../bench/resident/adaptive/view.h) can estimate the two curvature components together. Neighboring coarse matches with similar displacements get more weight. A rectilinear rotation should have nearly the same ratio of curvature to central velocity along both axes. The solver prefers that relationship early in the fit. It relaxes the preference as more image evidence comes in.
* For a large miss, test a range of bends against the two luma grids. A different sample lattice checks agreement against staying still and against flat motion. The ordinary fit gets another chance if the coupled fit leaves a large residual. Its independent cross terms can handle roll or an unusual lens. Whole-frame projection also requires broad support. A weaker prediction can still guide local motion.
* With widespread fast motion, the [wider search](../bench/resident/adaptive/turn.h) can find a distant patch that matches the center perfectly by accident. Save the best nearby patch during the same scan. If the distant match fails to explain the rest of the image, try the nearby one. Each worker tracks its own candidate. Ties follow scanline order, independent of completion order.
* At draw time the [projector](../bench/resident/adaptive/project.h) evaluates each output time separately. On a whole-frame projection, a patch can still follow its own translation if neighbors support the motion and it explains both inputs better on a second set of samples. This can help a moving object. Its boundary still has 32-pixel granularity.
* For pitch, the vertical shift and horizontal scale depend only on the row and output time. Each task caches the two endpoint transforms separately for each strip and phase. It rebuilds that table if the vertical sampling interval changes. The cache is private to the tile group. Visibility, overlay checks and the choice of input window still happen at each location. See the [cycle and rounding comparison](../RESULTS.md#projection-reuse-across-a-row).
* A high-contrast fixed graphic can hide the background in one of the two inputs. [Overlay detection](../bench/resident/adaptive/fixed.h) looks for clusters of persistent edges on the quarter-size grids. If a projected tap lands in the graphic, prefer the other input when it is available. Restore screen-aligned detail where the mask has support. The worker builds the mask once per pair and retains it for later phases, including a split first output.

A matching pixel at the same coordinate can be a coincidence on a repeating wall. With the new projection path, a second matching pixel four columns away supports the fixed interpretation. A large disagreement between two visible projected colors can also justify keeping that match. These checks and the overlay pass stay out of translation rendering.

The fitted coefficients describe an image motion field. They do not identify a unique physical field of view or recover a depth buffer. A moving foreground, a zoom or a highly textured transparent panel can lead to the wrong interpretation. The exact layer and scrolling exits still precede this fit. Check side-scrollers separately when changing the camera tests.

### Large diagonal turns

A crosshair can cover the most useful part of the frame when a player looks up quickly. In mode 61, when the first fit fails or gives weak support, the [turn search](../bench/resident/adaptive/turn.h) can try a larger vertical range and a second pair of patches to either side of the crosshair. Keep the ordinary winner from the same scan in case the new hypothesis fails. At 1080p the wider horizontal search uses both halves of the unpacked vector.

The [fixed-axis fit](../bench/resident/adaptive/orbit.h) models rotation around one axis at constant zoom. It fits two components of center displacement and one shared curvature on the quarter-resolution luma grids, giving less weight to large residuals. The fit must pass validation at other sample positions and show continuity before it can override a cut. Other motion uses the fallback path.

A point moving towards a screen edge usually speeds up. [Projection](../bench/resident/adaptive/project.h) evaluates the angles for each requested time separately and shares them across a group of tiles. The renderer samples the original images directly. The [stress test](../RESULTS.md#mode-61-on-large-turns) includes turns behind stationary overlays.

### Camera roll and layer boundaries

A camera can turn and roll at the same time. A reticle usually stays fixed.
On a wide lens a feature at the edge of the image can travel much farther
than one near the center. Mode 62 handles these cases with two separate
estimates.

* [Bank](../bench/resident/adaptive/bank.h) looks for a rotation that
  explains patches of the two real images. It uses the quarter and eighth
  resolution luminance levels already in memory. It estimates rotation
  about three axes and the square of half the image width divided by focal
  length. A good match on the search patches still has to predict the
  movement of other patches.
* The screen overlay map looks for texture that stays in place during
  large movement. It can protect a fixed meter even if the rotating
  background defeats the camera fit. A changing digit can still smear.

For each output time [projection](../bench/resident/adaptive/project.h)
follows the rotation back to the original images. It never writes an
intermediate straightened image. A flat pan can take the integer scroll
path before this search starts. Independent motion can still use the
ordinary tile predictions. This model assumes a rectilinear projection.
It cannot identify a unique field of view from every pair or correct
arbitrary lens effects.

At a layer boundary two adjacent tiles may pick different objects.
[The border check](../bench/resident/adaptive/stagger.h) tries the
neighbor's motion within eight pixels of the join. Both of its real
samples must agree closely, at least as well as the stationary samples.
The weight falls toward the interior. Each worker reads motion plans
and the original images and writes only its own tile. On a half-pixel
tie the [second layer](../bench/resident/adaptive/warp.h) uses the same
fraction at both ends. This preserves a one-pixel displacement.

[Scene detection](../bench/resident/adaptive/change.h) checks weak pairs
before resetting. A large brightness change can preserve the ordering of
nearby features. Several moving regions may have no single common shift.
When few fine tiles match, the search needs close matches away from zero
and consistent regional motion in both directions. A cut behind a
stationary menu remains a hard case.

See [measurements and limitations](../RESULTS.md#mode-62-on-camera-roll-and-layer-boundaries)
and [the camera sweep](../examples/README.md#diagonal-turns-with-a-fixed-meter).

### Wide turns with fixed overlays

Mode 63 adds two ways to propose a camera fit when a turn also has substantial roll. The [spoke search](../bench/resident/adaptive/meridian.h) compares shifts along and across twelve directions. The [center search](../bench/resident/adaptive/compass.h) tests nine roll offsets on three rings. Both use the existing luma pyramid. The estimator checks each proposal against the original frames. A reliable short translation can skip this work. When a camera fit fails, local motion and cut detection remain available.

The [fixed overlay check](../bench/resident/adaptive/fixed.h) uses stable edges to extend the area where the worker tests for stationary pixels. Only the original mask can reject a projected source. Changing graphics and extreme perspective can still defeat these tests. The worker needs no game camera parameters, extra frame of history or new motion record fields.

See [both outcomes on a single Balmora frame](progress/README.md#mode-63-on-the-same-routes).

### Projection within strips

When a wide turn bends a straight edge, the ideal source coordinate can move considerably over eight output pixels. Mode 63 could find a good camera transform yet reuse one fractional shift across a strip. Where adjacent strips picked different shifts, a continuous line could break into steps.

1. [Camera fit](../bench/resident/adaptive/project.h). After a strong, continuous rotation, mode 64 can try a less constrained fit with eight coefficients. The trial must improve both fit tests and stay within the motion record's signed range at every grid center. A failed trial keeps the earlier fit.
2. [Sampling](../bench/resident/adaptive/project.h). The renderer estimates how the projected offset changes in both axes. It adjusts fractional weights along the strip while reusing two source rows. The four integer neighborhoods stay fixed. Larger shifts can exceed that range. The [remaining spikes at offsets 8, 16 and 24](progress/mode-64-study.md#tile-and-strip-boundaries) are consistent with this limit.
3. [Stationary detail](../bench/resident/adaptive/fixed.h). Short recurring edges can extend the projected mask once stronger groups establish an overlay. The renderer checks the mask when choosing a source and again when restoring detail. A stationary icon can otherwise land twice, once at its screen position and again at a displaced sample.

The [worker](../bench/resident/adaptive/pipeline.h) temporarily uses midpoint scratch space for a bit map of fixed edges during the search. The camera work finishes before the same memory is reused. The [shared motion record](../bench/resident/adaptive/stack/README.md#record-format) retains the same layout. A different fit can change the vectors. The sampling and restoration steps only change the generated pixels.

### Mode 67 camera recovery

A stationary HUD can hide the difference between two camera fits. A candidate can also appear better by moving difficult samples outside the frame. In [the camera selection step](../bench/resident/adaptive/pipeline.h), when a weak, inconsistent model would be replaced by a strong projection, compare both over the same visible sites away from fixed edges. [The overlap check](../bench/resident/adaptive/bank.h) requires at least 32 sites and over 10% less capped error.

On a roll the center can barely move while the edges cover hundreds of pixels. The estimator can refit a strong rotation from its curvature and compare the actual projected endpoint positions. If earlier fits fail, [the search](../bench/resident/adaptive/compass.h) can retry a secondary peak and test wide rotations. A steep vertical turn with little overlap must pass two denser sampling grids. At a wide lens's rim, [the inverse mapping](../bench/resident/adaptive/view.h) can have multiple solutions. The fit rejects ambiguous or nearly singular samples. Forward rendering still follows the chosen rotation.

### Mode 68 refinement

[The camera fit](../bench/resident/adaptive/view.h) compares the residual at the current estimate with the residual at zero displacement. It reuses samples from iterations 2 and 3 on different grids. Both checks must show insufficient improvement before the fit stops. The general fit retains the search when the perspective terms are large. A failed fit leaves the other motion paths available.

The [controlled turns](../bench/resident/adaptive/stack/README.md#camera-rolls-at-720p) and [OpenMW tests](progress/turns/README.md) compare outputs. Matching images on these inputs do not establish a speedup or rule out differences on other inputs.

### When a camera fit stops

Every step of a fit measures the images on another sparse grid. Close to the answer the steps therefore do not shrink to nothing; they wander about it by up to a pixel. A fit that waits for a tiny step runs to its limit every time. Two rules end it earlier:

* **[Settled](../bench/resident/adaptive/settled.h).** The fit ends when its last four steps together lead less than half as far as they are long, and takes the mean of those four positions.
* **[Out of reach](../bench/resident/adaptive/bank.h).** A new camera has to get its residual below a limit. At step 6 and step 9 the fit gives up if it is still too far above that limit.

Neither saves work in a slow pan. In a fast one the camera fit was a large part of the pair. On 2,146 recorded pairs at both sizes the camera's residual ratio changed by −0.0002 on average, one pair lost its camera and another gained one.

### What a camera turn costs

A projected image takes about twice as long to draw as a shifted one, and the fit and the foreground search come on top. [What each stage costs](../integration/droiddeck-dev/zerosr/measurements/COST.md#fast-camera-turns) has the times on the Thor, before and after the changes of 23 December 2026. [Project](../bench/resident/adaptive/project.h) keeps the drawing affordable by evaluating the camera only at tile corners and edge centers. In between it interpolates, within 1/16 pixel of the exact position.

### Mode 71 scrolling foregrounds

**Mode 71 was removed from the source on 2 January 2027.** Mode 70 is the newest mode, and the client and worker refuse 71. This section explains the experiment. Its last source is [commit `2a5b5c4`](https://github.com/daniel-h-0/zerofg-neuron-plus/tree/2a5b5c460c86a871d2de82557eecde1dde7d6aea).

Mode 71 extended [mode 70](#mode-70-midpoint-sampling). It changed only a single halfway request. A batch of three quarters still used the established multi-output path, including its middle picture.

The [scroll layer](https://github.com/daniel-h-0/zerofg-neuron-plus/blob/2a5b5c460c86a871d2de82557eecde1dde7d6aea/bench/resident/adaptive/scroll_layer.h) looks for a small coherent motion among places where the best scroll fails. On an exact background it tests integer shifts within eight pixels of zero on each axis, using at most 384 mismatched samples. A candidate needs at least eight votes, a quarter of the samples and a lead of two over the runner-up. The search marks neighboring tiles for reconstruction. A pixel can be restored from matching foreground samples, or from a background endpoint when only one side is covered.

A separate horizontal search handles a slower layer on a pan of 6–16 pixels. It checks both correspondences at an odd displacement and leaves matching stationary pixels and matching background samples alone. On the local path, [the subpixel filter](../bench/resident/adaptive/substep.h) compares a proposed shift to the central estimate. A competing copy of a repeating texture can agree at the endpoints while moving the midpoint to the wrong stripe. In that case the filter can retain the layered result.

If either the sprite or the background would read from a confirmed fixed panel, the tile keeps the mode 70 result. This guards the area *beside* a panel, where an offset read can copy the panel onto the scrolling background. [The regression test](https://github.com/daniel-h-0/zerofg-neuron-plus/blob/2a5b5c460c86a871d2de82557eecde1dde7d6aea/bench/resident/adaptive/check_scroll_layer.cpp) checks both pan directions at 720p and 1080p and still requires an improvement on the moving sprite.

These checks change the generated pixels without changing real-frame motion records. Weak evidence, transparency and repeated frames can still defeat them. See the [measured regressions](progress/scroll/README.md).

### Mode 70 midpoint sampling

A feature that moves three pixels between two real frames should be 1.5 pixels from its starting position at halfway. An integer motion estimate can describe the endpoints correctly and still need a better filter at the midpoint. [Mode 70](../bench/resident/adaptive/substep.h) changes that filter and allows a small correction to the displacement.

1. The [pipeline](../bench/resident/adaptive/pipeline.h) requests the extra pass only when there is one output and its phase is halfway. The pass skips a detected scrolling layer and camera translation. Tiles already assigned to other rendering paths stay with those paths.
2. The [tile renderer](../bench/resident/adaptive/stagger.h) checks the local displacement against the main match and four neighboring estimates. It requires usable source pixels on all sides. For a supported tile, the solver samples rows 4, 12, 20 and 28 where available. RGB channels that differ by more than 32 levels contribute no vote.
3. It estimates how a small offset would change the disagreement between the two inputs. A regularized two-variable fit yields a correction rounded to quarter pixels. An unstable fit or one requiring more than a pixel on either axis returns zero correction. The cubic filter can still help a half-pixel sample.
4. Split the correction equally in opposite directions. The eight cubic phases cover one-eighth-pixel offsets. Both endpoints contribute to a revised color. The existing two-grid prediction limits how far that color can move. An exactly stationary pixel stays fixed. Where local estimates disagree, sampling must also improve agreement between the endpoints.
5. The existing overlay pass still runs. The correction never changes the motion records shared with ZeroSR. A quarter frame, a three-quarter frame, and a midpoint requested as part of a larger group are drawn without this filter.

The [controlled test](../bench/resident/adaptive/check_substep.cpp) exercises the cubic coefficients, 3 and 3.25 pixel shifts and the edges of rolling windows. The [measured comparisons](progress/substep/README.md) include moving edges that regress. The [source timing behavior](#mode-69-source-timing) remains available in mode 70.

### Foreground objects in mode 70

A weapon or a hand in a first-person view stays nearly still while the world turns behind it. Drawn with the camera's motion, its edges double. Since 21 December 2026, mode 70 looks for such objects on every pair whose fitted camera turns or rolls, for any number of generated frames. The [foreground stage](../bench/resident/adaptive/foreground.h) marks blocks of 8 × 8 pixels that stay near their place while the camera's prediction misses them. It joins them into objects, gives each tile its own small motion, and paints the objects over the turning background, testing single pixels along the outline. A pair with no such object is drawn as before.

So ×3 and ×4 images of mode 70 can differ from mode 69 where an object is found. The [checks](../bench/resident/adaptive/check_foreground.cpp) cover a still and a swaying weapon, and turns with no object, where the stage has to stay off.

On 1 and 2 January 2027 mode 70 of the standalone engine gained three more steps. The [DroidDeck build](../integration/droiddeck-dev/README.md#applying-the-engine-patch) has an earlier mode 70 without them:

| Problem | What mode 70 does now |
| --- | --- |
| A narrow object, such as a bar or a slat, moves on its own in front of a moving scene | Searches for a separate shift of whole pixels that explains it in both directions. If another shift fits about as well, it changes nothing |
| An object crosses a tile whose center looks the same before and after | Uses one shift that both real frames support. Only in a clocked session with evenly spaced pictures and at most 33.33 ms between real frames |
| Small letters, a minimap or a see-through HUD smear | Remembers details that stand still over several pairs and keeps them in place. This [HUD memory](../bench/resident/adaptive/hud_memory.h) follows ZeroFG 1.4. A repeating pattern that could also be moving is left alone |

The HUD memory takes time. At 1080p 60 → 120 [it misses deadlines](../RESULTS.md#the-hud-memory-and-its-cost). The [check](../bench/resident/adaptive/check_hud_memory.cpp) covers a minimap, letters, a vanishing HUD and a moving railing.

Black bars above and below the picture no longer count when mode 70 looks for a [change of scene](../bench/resident/adaptive/change.h).

### Mode 69 source timing

Suppose the last two pairs moved the camera 24 and 48 pixels. At intervals of 20 and 40 ms that is constant speed. At equal intervals it could indicate acceleration. A single pair cannot distinguish these cases. Mode 69 keeps a short [camera history](../bench/resident/adaptive/acceleration.h) per stream and scales earlier motion to the duration of the current pair.

* The renderer needs at least three consecutive qualifying whole-frame fits. It checks continuity, the fit residuals and agreement between successive changes in velocity. It limits the change relative to camera speed and checks the corners as well as the center.
* A cut, broken sequence, missing duration or unsuitable fit breaks the history. A duration below half or above twice the previous interval also starts a new history. Translation-only fits, scrolling and local motion follow their existing paths.
* For a supported turn, [projection](../bench/resident/adaptive/project.h) adds the same displacement to both sampling positions. The correction scales with `t(1−t)` for the requested phase `t`. It is largest at the midpoint and zero at each real frame. The difference between the two positions stays fixed. A progressive submission saves the correction for the remaining phases and advances the history once.
* The estimator and the [ZeroSR motion record](../bench/resident/adaptive/stack/README.md) still describe the real pair. Neither receives generated samples. The host still chooses the presentation time.

The [inline interface](../bench/resident/present/link/INLINE.md#optional-source-timestamps) accepts a pair of real source timestamps. Packet arrivals and display deadlines can create false acceleration. If capture times are unavailable, keep ordinary submission. The [OpenMW tests](progress/clock/README.md) include a mixed schedule and a comparison without timestamps.

### Mode 66 local motion

Two overlapping grids estimate motion on 32-pixel tiles. A boundary in one grid often passes through the interior of a tile in the other grid. [Mode 66](../bench/resident/adaptive/stagger.h) favors the prediction that crosses that boundary. Its nominal weight is 52/64 on the first pixel, 36/64 on the second and 32/64 farther in. Both predictions have equal spatial weight at a crossing.

A match costing less than 16 gains another 4/64 if its rival costs more than twice as much plus eight. The exact-match check still applies. The [renderer](../bench/resident/adaptive/pipeline.h) uses this rule only when neither the camera nor line fit is valid and the local plan does not request a bracket. Camera projection, cut decisions and exported motion retain their earlier paths.

On HVX the worker reuses clamped edge rows and [scores midpoint candidates](../bench/resident/adaptive/midpoint.h) together within a vector row. The [six desktop replays](progress/seams/README.md) measure image differences. Hardware timing remains open.

### Mode 65 camera and overlay checks

* **Limited overlap.** During a steep turn the two inputs may share only a narrow strip. The [camera search](../bench/resident/adaptive/bank.h) can test support on a second, shifted sampling grid. Where too little of the frame overlaps, one good match is weak evidence. The fit has to explain visible samples on both grids.
* **Camera model.** A small roll can resemble a general perspective change. When an existing continuous fit qualifies, the worker tries a constrained rotation and checks the residual before replacing it. This can change a local motion guide even without full camera projection. [Pipeline order](../bench/resident/adaptive/pipeline.h) · [Rotation search](../bench/resident/adaptive/compass.h)
* **Fixed overlays.** A screen icon can reappear where a camera transform places its projected sample. On susceptible turns the [projection pass](../bench/resident/adaptive/project.h) checks nearby mask entries and compares the suspected source position with that same position in the other real frame. It favors a visible, clean alternative. Where neither sample works, it blends the two original screen positions.

A more accurate camera fit can still choose the wrong surface. [Heel frame 10](progress/README.md#mast-and-rigging) shows a better mast and a worse patch of sky on one turn. The [motion record](../bench/resident/adaptive/stack/README.md#record-format) still contains only endpoint information. The renderer's final sample choice is absent from the record.

### Scrolling and large turns

[Scroll](../bench/resident/adaptive/scroll.h) checks for a single integer displacement before attempting any camera fit in mode 53 or later. A move of −36 pixels over four intervals gives three integer offsets of −9, −18 and −27. In modes 53 through 60, if the displacement does not divide evenly in both directions, the exact scroll path cannot use it. The strongest two clusters of coarse matches suggest where to search. The winner must align at least 95% of the RGBA pixels on a separate grid, improve the error eightfold and pass tests for large misses and meaningful movement.

Mode 61 adds an integer search that depends only on the two real frames. It admits shifts of up to ±200 pixels horizontally and ±72 vertically. Six color samples in each of four neighborhoods distinguish small-palette patterns. Three neighborhoods must agree before the wider check above. The coarse fallback and two-layer alias ranking keep their ×4 preference for every schedule. Strictly periodic images can admit several solutions. Shorter motion wins close scores. If the shortest match fails the independent check, try the best remaining match within the same allowance once. This recovers a 46-pixel pan when flat regions also suggest 45 pixels.

For a verified displacement the renderer rounds the offset at each requested time, with ties away from zero. At ×3, an eight-pixel move gives offsets of three and five. A 23-pixel move at ×4 gives six, twelve and seventeen. Matching endpoint colors alone cannot hold a pixel in place on repeating scenery. Check the moving references as well. At a diagonal corner both references can fall off screen, so look for stationary marks in that half of the image. [check_scroll.cpp](../bench/resident/adaptive/check_scroll.cpp) exercises small palettes, a fixed panel, nonuniform timestamps and reuse of overlapping source bands.

The renderer reads both original images directly. A repeated color may match equally well at rest and in motion. Check where the *unshifted* endpoint pixels would land under the proposed translation. Agreement on a moving path can break this tie. Disagreement can protect a fixed label. At a diagonal corner both checks can land off screen, so a missing check alone cannot force a stationary pixel.

A fast diagonal turn can put even the center outside the usual vertical search. When large moves are widespread and the first fit is weak, mode 54 tries a [second initialization](../bench/resident/adaptive/turn.h). It matches a 12×12 patch at one eighth resolution, testing both axes out to ±160 screen pixels at 720p or ±208 at 1080p. Sparse samples around the center rank possible roll and perspective terms. Refinement and validation then use the existing quarter-resolution images. A candidate must win on those checks to displace an accepted model. Local matches retain their ordinary bounds.

Mode 55 adds [a translation check](../bench/resident/adaptive/translation.h) after those fits fail. It is useful when scrolling is widespread but changing pixels or compression prevent an exact match. Coarse votes nominate up to three shifts. The renderer searches around them on textured strips, also checking a wider horizontal range for repeating tiles. A separate sample of 6,144 pixels has to confirm the improvement, with at least five sixths close and fewer than one sixteenth showing a large residual. Repeated stationary scanlines or columns can veto motion across them.

The resulting shift competes with local motion. It cannot authorize whole-frame projection or override the cut decision. A tile can instead select a slower layer, using an extra half-speed starting point in the fine search. When two moving layers both match a pixel exactly, the renderer favors the local majority only if the translation also agrees with it. This can distinguish two shifts one tile period apart, where the foreground looks right at both endpoints but jumps midway through a scroll.

Mode 56 checks a specific failure in those scenes. Imagine a sprite dropping seven pixels while the map moves ten pixels left. A neighborhood vote can choose the map and the stationary overlay, overlooking the sprite entirely. When the translation guided refinement, [a local check](../bench/resident/adaptive/overlap.h) compares all three motions at the same 128 samples. It only changes a tile if its own estimate beats both popular motions by a wide margin. The shifted grid and fixed-overlay protection still run.

Mode 57 addresses a different failure. A background that repeats every 32 pixels can match both a 12-pixel shift to the left and a 20-pixel shift to the right. At halfway, those choices are 16 pixels apart. A mistaken alternate can move a whole patch even though both endpoints look right.

The [horizontal search](../bench/resident/adaptive/translation.h) keeps the second choice in each 16-pixel interval for the existing final round. It can offer a well-supported pan in a layered scene even if another layer moves differently. That suggestion still has to compete locally. It cannot trigger a full-screen warp or dismiss a cut.

For each horizontal finalist, the worker records which of 1,024 common pixels changed in place and matched after the shift. At least 64 must support both the winner and its rival. Every pixel explained only by the rival needs eight shared matches. Otherwise the rival could represent a real second surface. [The tile vote](../bench/resident/adaptive/overlap.h) uses this evidence only when one trajectory is close to the pan and the other matches the measured spacing or its double. A stationary overlay and a slower layer moving the same way keep their normal checks. Locally ambiguous repeats can still go wrong.

For all three translation modes, the verifier computes bilinear luma costs in units of 1/64. A translation doesn't rotate or zoom, so its sample positions can be reused across a 32-row tile. The [camera test](../bench/resident/adaptive/check_view.cpp) compares this path with the floating-point projection at both resolutions, including arbitrary output times and the short last row of tiles.

A midpoint correction needs either the original match or a neighboring tile to back it up. The check rejects small differences and extensions along the same line as the two votes. Beyond 32 pixels from both votes it requires more evidence, since a repeated pattern can align with the wrong copy. The decision uses the same two images at every requested phase. An accepted movement still gets its own sample positions for each phase.

The Hexagon worker shares the comparisons for the nested 5×5 and 7×7 votes. It preserves the original raster order to resolve ties. Identical shifted-grid candidates are scored once. Where the primary layer is stationary and the other is moving, a batch can reuse the stationary support and visibility probes. Both trajectories and their final blend are evaluated at the requested times.

Constant velocity is still an assumption. A sudden stop near the end of a turn can make a geometrically accurate prediction arrive late. A periodic texture can also make two different shifts look equally plausible. Neither case can always be resolved from two endpoints.

### Small foreground objects

Two horizontal speeds can fill the two available layer slots. A falling character then inherits a background speed even when several overlapping windows tracked the character. In the error view the mistake can end abruptly at a 32-pixel boundary. Black regions of an absolute error view simply mean agreement with the reference.

Mode 59 adds a check at the last choice of motion in [stagger.h](../bench/resident/adaptive/stagger.h). It runs on a layered patch with a verified horizontal translation, after the earlier paths have claimed their patches. Both layer estimates must be horizontal. The center must be unmasked and differ from both choices. At least two of the four shifted windows must agree with it. A vertical component needs support from the original local search. A horizontal correction has to match the verified pan.

The center then goes through the ordinary shifted-grid renderer. No new image is allocated and the estimator sees no extra frame. This can still pick a repeated copy. Reversal or acceleration inside the interval can defeat even a correct endpoint match. [Try the crossing scene](../examples/README.md#falling-foreground-object) to inspect one case.

## Mode guide

Which one to use is in the [overview](../README.md#which-mode). Mode numbers identify experiments. The [client](../bench/resident/present/link/consumer.cpp) accepts 24 through the [current upper bound](../bench/resident/adaptive/modes.h). For a useful comparison, hold input frames, factor, device and driver fixed.

| Modes | Change | Test case |
| --- | --- | --- |
| 24–26 | Early overlap variants with different sampling choices. | Baselines for edge blending. |
| 27–32 | Duplicate and fade shortcuts. Odd modes draw from the local plan, even modes use neighboring overlap. Vote radius rises at 29 and again at 31. | **29** is the light two-layer option in the loaded replay. |
| 33–36 | Modes 33–35 use the offset grid. Midpoint correction starts at 35. Mode 36 keeps correction with a single drawing grid. | Compare 35 and 36 to isolate the drawing path. |
| **37** | Combines raw and corrected votes to retain a second layer. Uses the offset grid. | Client default and [GPU contention baseline](../RESULTS.md). |
| **38** | Merges close, weakly supported motion alternatives and changes fractional rounding. | Lightweight quality and timing baseline. |
| 39 | Tests stationary edges during synthesis. | Compare the crosshair against 38. |
| 40 | Shares a stationary-stroke map across phases and revisits background motion near those strokes. | Thin rules, small text and stationary overlays. |
| 41 | Adjusts how the main and offset grid predictions blend. | Compare seams at 16- and 32-pixel intervals. |
| 42 | Checks for camera motion before accepting a proposed cut. | Fast pans versus genuine changes of scene. |
| 43 | Adds the optional global two-surface fit. | Compare with 42 and record `separated` and `cut`. |
| 44 | Preserves a verified moving mask through a background cut. | Compare with 43 on the same edit, including newly uncovered areas. |
| 45 | Uses both grids when the two trajectories match exactly. | Run the [grid sweep](../examples/README.md#tile-boundary-errors) and compare severe errors alongside seam strength. |
| 46 | Restores persistent edges and corners on the local-motion path. | Compare stable text, small moving wires and translucent overlays against 45. |
| 47 | Separates two independently moving solid colors from a background. | Include overlaps, changing tints, identical velocities, translucent controls and cuts. |
| 48 | Uses a visible boundary to pick between stripe matches. | Test partial clipping, unrelated motion, changing brightness, and a full-screen grating with identical endpoints. |
| 49 | Adjusts the coverage of two-color edges in the stripe path. | Compare average error, large misses and time separately. |
| 50 | Tries a camera prediction during local matching and voting on top of 48. | Test rapid changes of view and foreground motion. |
| 51 | Also renders directly from a strong fit. | Check peripheral detail and stationary overlays. |
| 52 | Also checks individual tiles on less certain fits. | Compare mixed motion and time against 51. |
| 53 | Recognizes exact integer scrolling before trying a camera fit. | Compare pixel art, repeating tiles and anchored labels. |
| 54 | Extends the camera search when even the center moves quickly. | Check combined yaw and pitch, fast stops and edit detection. |
| 55 | Tests a common translation on inexact scrolls and keeps slower layers in the fine search. | Check parallax, fixed patterns and repeated foreground tiles. |
| 56 | Checks whether both common scrolling motions missed a smaller moving object. | Compare sprite edges and repeating textures with mode 55. |
| 57 | Checks whether two competing trajectories follow copies of a repeated texture. | Compare repeated scenery, moving platforms and uneven scrolls with mode 56. |
| 58 | Fits rapid horizontal or vertical turns and varies strip size with the projection. | Compare fast turns, overlays and scrolling layers with mode 57. |
| 59 | Lets overlapping patches recover a small object missed by both scrolling layers. | Inspect the crossing scene, jumps, stops and repeated scenery against mode 58. |
| 60 | Fits combined rotations and checks for a fixed overlay and local motion. | Compare diagonal turns, repeating walls and meters with mode 59. Keep flat scrolling as a control. |
| 61 | Separates integer scrolling and alias selection from the display schedule. Fits larger diagonal turns. | Check odd shifts and flat backgrounds at ×2 through ×4. Try `oblique --stress` for rapid turns behind a reticle. |
| 62 | Fits camera roll, checks neighboring layers and revisits weak scene changes. | Compare `oblique --bank`, a side scroller and a cut behind a menu. Check the result at every phase. |
| 63 | Searches wider rolling turns and checks stationary edges near fixed graphics. | Run `oblique --wide`. Include continuous turns where earlier modes reported a cut. |
| 64 | Varies fractional weights inside projected strips and checks short overlay edges. | Compare [OpenMW frames](progress/README.md#mode-64-on-openmw) and [all 32 grid offsets](progress/mode-64-study.md#tile-and-strip-boundaries). |
| 65 | Checks a second grid on limited overlap and rejects duplicate fixed samples. | [Camera and overlay checks](#mode-65-camera-and-overlay-checks) |
| 66 | Blends local motion at tile boundaries. | [Seam weights](#mode-66-local-motion) |
| 67 | Compares shared visible sites and recovers difficult rotations. | [Camera recovery](#mode-67-camera-recovery) |
| 68 | Stops unproductive refinements after two checks. | [Refinement](#mode-68-refinement) |
| 69 | Adjusts projected sampling positions for acceleration when source intervals are supplied. | [Camera timing](#mode-69-source-timing) |
| 70 | Refines a local half-step, and draws near-still objects apart from a turning view. | [Subpixel correction](#mode-70-midpoint-sampling), [foreground objects and HUDs](#foreground-objects-in-mode-70) |
| 71 (removed) | Tested for competing shifts and an independently moving layer. | [Scrolling foregrounds](#mode-71-scrolling-foregrounds) |

## 1080p memory schedule

The supported resolutions share the estimator. Their full-resolution working sets differ. Each RGBA8 row costs four bytes per pixel. VTCM is fast local memory on the DSP. Its working storage is separate from the shared Android image buffers.

| Worker | Two full source images | Local pixel storage | Client flags |
| --- | ---: | ---: | ---: |
| 1280×720 | 7,372,800 bytes | Two full sources | 3 |
| 1920×1080 | 16,588,800 bytes | Two 520-row windows, 7,987,200 bytes total | 18 |

The two eighth-resolution levels stay in cached memory. Until 23 December 2026 they were in local memory as well, which the scalar units read without a cache: every byte the foreground detector looked at had to wait. Flag 2 is still accepted and still required by the clocked calls. At 720p, reusing a Vulkan source across pairs still allows the DSP to reload its pixels into local memory. The default does not assume that local pixels survive a power transition.

At 1080p, [`Bands`](../bench/resident/adaptive/bands.h) keeps overlapping source rows as the window advances. The extra rows cover motion, neighboring votes and visibility checks beyond the output stripe. Grid coordinates stay global. The renderer writes into the final shared planes. If the completed motion field indicates a cut, it replaces the speculative output before publishing anything.

![For ordinary mode 38 motion, the four input windows start at rows 0, 256, 512 and 768. The output stripes meet at rows 320, 576 and 832.](figures/bands.svg)

The first window draws row 300. The second retains it as input for the next stripe. Both sources advance together. The figure omits bottom padding and shows ordinary motion before scene-cut replacement.

If an artifact appears only at 1080p, compare the whole-frame scalar result with [`check_bands.cpp`](../bench/resident/adaptive/check_bands.cpp) before changing the estimator. A 32-pixel edge in both outputs and a discontinuity at a moving window boundary point to different code paths.
