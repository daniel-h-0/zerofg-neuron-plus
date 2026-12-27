// Shared by the continuous and post paths in jsr_acc.frag. The
// caller supplies unshifted c and q1..3, the packed slope and the
// projection offsets. Keep the fit in the caller's precision scope.
// Both paths use estimate and confidence for the final display blend.
// For a fixed overlay the four unshifted taps agree.
// For a jittered ramp their differences should disappear
// when projected onto the measured slope. Test the fit
// in luma and limit the residual in every colour channel.
vec3 mid = .25 * (c + q1 + q2 + q3);
vec4 before = 255. * vec4(dot(c - mid, ycc), dot(q1 - mid, ycc),
                          dot(q2 - mid, ycc), dot(q3 - mid, ycc));
vec2 g = unpackHalf2x16(rampSlope);
vec4 predicted = 255. * vec4(dot(g, move), dot(g, pc.er[0].xy),
                              dot(g, pc.er[1].xy), dot(g, pc.er[2].xy));
vec4 after = before + predicted;
vec3 b0 = abs(255. * (c - mid) + predicted.x);
vec3 b1 = abs(255. * (q1 - mid) + predicted.y);
vec3 b2 = abs(255. * (q2 - mid) + predicted.z);
vec3 b3 = abs(255. * (q3 - mid) + predicted.w);
vec3 worst = max(max(b0, b1), max(b2, b3));
float span = max(max(before.x, before.y), max(before.z, before.w))
           - min(min(before.x, before.y), min(before.z, before.w));
float mismatch = dot(after, after) / (.5 + dot(before, before));
float error = max(worst.r, max(worst.g, worst.b));
float confidence = rampGain * (1. - smoothstep(.18, .37, mismatch))
                 * smoothstep(1.25, 1.9, span)
                 * (1. - smoothstep(.51, .71, error));
// A linear ramp needs no additional detail. Use this
// frame for the overlay and the cycle mean for the scene.
float centre = dot(mid, ycc);
vec3 estimate = vec3(centre, .5 * (mid.r - mid.b), mid.g - centre);
