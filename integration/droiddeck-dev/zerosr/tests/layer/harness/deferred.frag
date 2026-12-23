#version 450
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 0) uniform sampler2D u_albedo;
layout(set = 0, binding = 1) uniform sampler2D u_normal;
layout(set = 0, binding = 2) uniform sampler2D u_depth;
layout(set = 0, binding = 3) uniform sampler2D u_shadow;

layout(push_constant) uniform PC {
    mat4 inv_vp;
    mat4 light_vp;
    vec4 light_dir; // xyz normalized toward light, w = flip_y (1.0 if flipped)
} pc;

void main() {
    // Fullscreen pass reads exact pixel coordinates (like a real deferred lighting pass)
    ivec2 ip = ivec2(gl_FragCoord.xy);
    vec4 alb = texelFetch(u_albedo, ip, 0);
    vec4 nrm_enc = texelFetch(u_normal, ip, 0);
    float d = texelFetch(u_depth, ip, 0).r;

    if (d >= 0.99999) {
        // Clean sky gradient (also makes edge/border seam checks obvious!)
        float t = clamp(v_uv.y, 0.0, 1.0);
        vec3 sky = mix(vec3(0.78, 0.86, 0.96), vec3(0.42, 0.60, 0.85), t);
        // Same-pass HUD writes alpha=0 into normal buffer when present!
        if (nrm_enc.a < 0.05 && alb.a > 0.95) {
            out_color = vec4(alb.rgb, 1.0);
        } else {
            out_color = vec4(sky, 1.0);
        }
        return;
    }

    // Same-pass HUD marker (albedo.a == 1.0 && normal.a == 0.0): pass straight through unlit
    if (nrm_enc.a < 0.05 && alb.a > 0.95) {
        out_color = vec4(alb.rgb, 1.0);
        return;
    }

    // Reconstruct world position from depth assuming UNJITTERED pixel centers (tests deferred mismatch!)
    vec2 size = vec2(textureSize(u_depth, 0));
    vec2 uv = (vec2(ip) + 0.5) / size;
    vec2 ndc_xy = uv * 2.0 - 1.0;
    if (pc.light_dir.w > 0.5) ndc_xy.y = -ndc_xy.y;
    vec4 clip = vec4(ndc_xy, d, 1.0);
    vec4 wp = pc.inv_vp * clip;
    vec3 world = wp.xyz / wp.w;

    // Shadow map lookup (pass 1)
    vec4 lp = pc.light_vp * vec4(world, 1.0);
    vec3 lndc = lp.xyz / lp.w;
    vec2 suv = lndc.xy * 0.5 + 0.5;
    float shadow = 1.0;
    if (suv.x >= 0.0 && suv.x <= 1.0 && suv.y >= 0.0 && suv.y <= 1.0) {
        float sd = textureLod(u_shadow, suv, 0.0).r;
        if (lndc.z - 0.003 > sd) shadow = 0.35;
    }

    vec3 N = normalize(nrm_enc.xyz * 2.0 - 1.0);
    vec3 L = normalize(pc.light_dir.xyz);
    float ndl = max(dot(N, L), 0.0);

    // Rigging wires (mat 0, dark/bright cables) get high contrast; lit floor/pillars use shadow + diffuse
    vec3 col;
    if (alb.a < 0.01) {
        // Unlit/wire material for crisp contrast measurement
        col = alb.rgb * (0.75 + 0.25 * ndl);
    } else if (alb.a > 0.70 && alb.a < 0.85) {
        // Mat 3: lit deferred geometry with hard shadow + subtle specular
        vec3 V = normalize(vec3(0.0, 1.5, 4.0) - world);
        vec3 H = normalize(L + V);
        float spec = pow(max(dot(N, H), 0.0), 32.0) * 0.35 * shadow;
        col = alb.rgb * (0.28 + 0.72 * ndl * shadow) + vec3(spec);
    } else {
        col = alb.rgb * (0.45 + 0.55 * ndl * shadow);
    }
    out_color = vec4(clamp(col, 0.0, 1.0), 1.0);
}
