// Only compiled in a private copy of the desktop replay. Record the
// predictor inputs where the actual shader invokes it. Motion truth,
// unoccluded neighbours and target RGB enter later in the offline sampler.
layout(set = 3, binding = 0, std430) writeonly buffer Examples { uvec2 values[]; };
void record4(int index, vec4 v) {
    int pixel = int(gl_FragCoord.y) * int(pc.size.z) + int(gl_FragCoord.x);
    values[pixel * 11 + index] = uvec2(packHalf2x16(v.xy), packHalf2x16(v.zw));
}

float zsr_learn(mediump vec4 a0, mediump vec4 a1, mediump vec4 a2, mediump vec4 a3, mediump vec4 a4,
                mediump vec4 s0, mediump vec4 s1) {
    record4(0, a0);
    record4(1, a1);
    record4(2, a2);
    record4(3, a3);
    record4(4, a4);
    record4(5, s0);
    record4(6, s1);
    return 0.;
}
