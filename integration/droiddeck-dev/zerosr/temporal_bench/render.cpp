// Ground-truth scene renderer for judging temporal resolves without a device.
//
// Writes, per sequence, what the compositor would receive (one sample a pixel,
// labelled sub-pixel offset, no anti-aliasing) and what it should have shown
// (the same instant at the output size, averaged over many samples a pixel).
// Alpha-tested foliage moves in the wind and is discarded at 0.5, as in games
// without multisampling, so a needle is either a whole pixel or absent.
//
//   render TEXDIR OUTDIR SCENE SEQUENCE FRAMES [key=value ...]
//   SCENE forest | town | mix | scrub    SEQUENCE rest pan turn walk strafe stopgo cut tour
//   keys: in=1280x720 out=1920x1080 pattern=rgss|grid|halton8|halton|off spp=64 fps=30 wind=1 bias=0 truth=1 seed=7 snapshot=0
//   hud=fixed|hidden|blink|shifted, witness=1 for surface IDs and overlay coverage.
//   inputs=1 adds engine-side inputs and uses linear-light averaging at reference bias zero.
//   layers=1 saves the premultiplied native HUD and a separate world reference for training.
//   tail=N continues for N frames without moving a cut or stop in the original sequence.
// snapshot=1 holds the scene at frame zero and moves the reference by
// the same projection offset as the input. Screen overlays stay put.
//
// in.rgba, truth.rgba (rows top down), flow.bin (float16 x2, output pixels,
// previous position minus current), id.bin (uint8), labels.txt (frame pid jx jy)
#include <EGL/egl.h>
#include <EGL/eglext.h>
#define GL_GLEXT_PROTOTYPES
#include <GL/glcorearb.h>
#include <algorithm>
#include <cmath>
#include <climits>
#include <cstddef>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>
#include <sys/stat.h>

#define DIE(...) do { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); exit(1); } while (0)
struct V { float x, y, z; };
static V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V operator*(V a, float s) { return {a.x * s, a.y * s, a.z * s}; }
struct M { float m[16]; };
static M mul(const M &a, const M &b) {
    M r{}; for (int c = 0; c < 4; c++) for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) r.m[c*4+i] += a.m[k*4+i] * b.m[c*4+k];
    return r;
}

// pos, uv, normal, wind weight, phase, class, texture layer
struct Vert { float p[3], t[2], n[3], wind, phase; float cls, tex, surface; };
enum { SKY, OPAQUE, FOLIAGE, WIRE, ACTOR, HELD, HUD, LIVE };
enum { T_NEEDLE, T_TWIG, T_FERN, T_GRASS, T_STONE, T_GROUND, T_BRICK, T_CLOTH, T_GLYPH, T_N };
// One ID per continuous patch. Do not split a bending card into eight triangles,
// or conflate two such cards because they happen to have the same material.
struct Mesh { std::vector<Vert> v; unsigned surface = 1; };
static void tri(Mesh &m, Vert a, Vert b, Vert c) {
    a.surface = b.surface = c.surface = (float)m.surface;
    m.v.push_back(a); m.v.push_back(b); m.v.push_back(c);
}
static void quad(Mesh &m, Vert a, Vert b, Vert c, Vert d) { tri(m, a, b, c); tri(m, a, c, d); }
static Vert vert(V p, float u, float v, V n, int cls, int tex, float wind = 0, float phase = 0) {
    return {{p.x, p.y, p.z}, {u, v}, {n.x, n.y, n.z}, wind, phase, (float)cls, (float)tex, 0};
}
static float ground_y(float x, float z) {
    return .35f * sinf(x * .35f + 1.f) * cosf(z * .27f) + .12f * sinf(x * 1.3f + z * .9f);
}
static void box(Mesh &m, V c, V h, int cls, int tex, float rep) {
    const float s[6][3] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    for (auto &n : s) {
        ++m.surface;
        V N{n[0], n[1], n[2]}, U = n[1] ? V{1,0,0} : V{0,1,0};
        V W{N.y*U.z - N.z*U.y, N.z*U.x - N.x*U.z, N.x*U.y - N.y*U.x};
        auto at = [&](float a, float b) { return V{c.x + h.x*(N.x + U.x*a + W.x*b), c.y + h.y*(N.y + U.y*a + W.y*b), c.z + h.z*(N.z + U.z*a + W.z*b)}; };
        float lu = 2 * fabsf(U.x*h.x + U.y*h.y + U.z*h.z), lw = 2 * fabsf(W.x*h.x + W.y*h.y + W.z*h.z);
        quad(m, vert(at(-1,-1), 0, lu*rep, N, cls, tex), vert(at(-1,1), lw*rep, lu*rep, N, cls, tex),
             vert(at(1,1), lw*rep, 0, N, cls, tex), vert(at(1,-1), 0, 0, N, cls, tex));
    }
}
// A leaf card from root r, along axis a, half width w, bending with the wind.
static void card(Mesh &m, V r, V a, V w, int tex, float phase, float sway) {
    ++m.surface;
    const int S = 4;
    for (int i = 0; i < S; i++) {
        float t0 = (float)i / S, t1 = (float)(i + 1) / S;
        auto at = [&](float t, float s) { V p = r + a * t + w * s; p.y -= .10f * t * t * fabsf(a.x + a.z); return p; };
        auto uv = [&](float t, float s, float *o) { if (tex == T_NEEDLE) { o[0] = t; o[1] = .5f + .5f*s; } else { o[0] = .5f + .5f*s; o[1] = 1 - t; } };
        float q[4][2]; uv(t0,-1,q[0]); uv(t0,1,q[1]); uv(t1,1,q[2]); uv(t1,-1,q[3]);
        V n{.2f, .9f, .3f};
        quad(m, vert(at(t0,-1), q[0][0], q[0][1], n, FOLIAGE, tex, sway*t0*t0, phase), vert(at(t0,1), q[1][0], q[1][1], n, FOLIAGE, tex, sway*t0*t0, phase),
             vert(at(t1,1), q[2][0], q[2][1], n, FOLIAGE, tex, sway*t1*t1, phase), vert(at(t1,-1), q[3][0], q[3][1], n, FOLIAGE, tex, sway*t1*t1, phase));
    }
}
static void wire(Mesh &m, V a, V b, float r, int cls) {
    ++m.surface;
    V d{b.x-a.x, b.y-a.y, b.z-a.z};
    V u = fabsf(d.y) > .5f * (fabsf(d.x) + fabsf(d.z)) ? V{r,0,0} : V{0,r,0}, w = V{0,0,r};
    if (fabsf(d.z) > fabsf(d.x)) w = V{r,0,0};
    for (V o : {u, w}) quad(m, vert(a + o*-1, 0, 0, {0,1,0}, cls, T_CLOTH), vert(a + o, 0, .02f, {0,1,0}, cls, T_CLOTH),
                            vert(b + o, .02f, .02f, {0,1,0}, cls, T_CLOTH), vert(b + o*-1, .02f, 0, {0,1,0}, cls, T_CLOTH));
}
static void text(Mesh &m, const char *s, V o, V right, V down, int cls) {
    for (int i = 0; s[i]; i++) {
        ++m.surface;
        int c = s[i] - 32; float u = (c % 16) / 16.f, v = (c / 16) / 8.f, e = 1/16.f, f = 1/8.f;
        V p = o + right * (float)i * .62f;
        quad(m, vert(p, u, v, {0,0,1}, cls, T_GLYPH), vert(p + right, u+e, v, {0,0,1}, cls, T_GLYPH),
             vert(p + right + down, u+e, v+f, {0,0,1}, cls, T_GLYPH), vert(p + down, u, v+f, {0,0,1}, cls, T_GLYPH));
    }
}
static void rock(Mesh &m, V c, float r, std::mt19937 &g) {
    ++m.surface;
    std::uniform_real_distribution<float> U(0, 6.28f); float a = U(g), b = U(g);
    const int N = 28;
    auto at = [&](int i, int j) {
        float t = 3.14159f * i / N, p = 6.28318f * j / N;
        V n{sinf(t)*cosf(p), cosf(t), sinf(t)*sinf(p)};
        float d = r * (1 + .22f*sinf(3*n.x + a)*cosf(2.5f*n.z + b) + .07f*sinf(9*n.y + a + 6*n.x));
        return vert({c.x + n.x*d, c.y + n.y*d*.72f, c.z + n.z*d}, 2.f*r*j/N, 1.6f*r*i/N, n, OPAQUE, T_STONE);
    };
    for (int i = 0; i < N; i++) for (int j = 0; j < N; j++) quad(m, at(i,j), at(i+1,j), at(i+1,j+1), at(i,j+1));
}

static const char *VS = R"(#version 460
layout(location=0) in vec3 p; layout(location=1) in vec2 t; layout(location=2) in vec3 n;
layout(location=3) in vec2 w; layout(location=4) in vec2 ct;
layout(location=5) in float patch_id;
flat out float instance;
layout(std430, binding=0) readonly buffer S { mat4 vp[2]; vec4 time; vec4 offs; vec4 actor[2]; vec4 eye; mat4 hand[2]; };
out vec2 uv; out vec3 nn; out vec3 wp; flat out ivec2 id; out vec4 now, was;
vec4 place(int k) {
    vec3 q = p; int c = int(ct.x);
    float T = k == 0 ? time.x : time.y;
    if (w.x > 0.0) {
        float gust = 0.6 + 0.4 * sin(T * 0.7 + q.x * 0.3);
        q += time.z * w.x * gust * vec3(sin(T * 2.1 + w.y) + 0.45 * sin(T * 5.3 + 2.0 * w.y), 0.25 * sin(T * 3.1 + w.y), 0.6 * cos(T * 1.7 + w.y));
    }
    if (c == 4) {                                   // actor: limbs swing about their joints
        float a = actor[k].w, s = 0.0; vec3 o = vec3(0.0);
        if (w.y != 0.0) { s = 0.6 * a * sin(T * 5.0 + (w.y > 0.0 ? 0.0 : 3.14159)); o.y = abs(w.y); }
        q -= o; q.yz = mat2(cos(s), sin(s), -sin(s), cos(s)) * q.yz; q += o + actor[k].xyz;
        q.x += 0.008 * sin(T * 1.9);
    }
    if (c == 5) return hand[k] * vec4(q, 1.0);      // held item: fixed to the camera
    if (c == 6) return vec4(q.xy, 0.0, 1.0);        // HUD: no projection, no jitter
    return vp[k] * vec4(q, 1.0);
}
void main() {
    now = place(0); was = place(1); uv = t; nn = n; wp = p; id = ivec2(ct);
    instance = patch_id;
    gl_Position = now;
    if (id.x != 6) gl_Position.xy += offs.xy * now.w;
    else gl_Position.xy += offs.zw;
}
)";
static const char *FS = R"(#version 460
layout(location=0) out vec4 col; layout(location=1) out vec4 aux;
in vec2 uv; in vec3 nn; in vec3 wp; flat in ivec2 id; in vec4 now, was;
flat in float instance;
layout(std430, binding=0) readonly buffer S { mat4 vp[2]; vec4 time; vec4 offs; vec4 actor[2]; vec4 eye; mat4 hand[2]; };
layout(binding=0) uniform sampler2D tex[9];
layout(location=0) uniform vec2 out_size; layout(location=1) uniform float bias;
vec4 look(int i, vec2 u) {
    switch (i) { case 0: return texture(tex[0],u,bias); case 1: return texture(tex[1],u,bias); case 2: return texture(tex[2],u,bias);
      case 3: return texture(tex[3],u,bias); case 4: return texture(tex[4],u,bias); case 5: return texture(tex[5],u,bias);
      case 6: return texture(tex[6],u,bias); case 7: return texture(tex[7],u,bias); }
    return texture(tex[8],u,bias);
}
void main() {
    vec4 t = look(id.y, uv);
    if (id.x == 6 || id.y == 8) { if (id.x != 6 && t.a < 0.5) discard; }
    else if (t.a < 0.5) discard;
    vec3 c = t.rgb;
    if (id.x == 6) { if (uv.x < 0.0) { c = vec3(0.16, 0.15, 0.13); t.a = 0.8; } else c = vec3(0.93, 0.91, 0.84); }
    else {
        if (id.y == 8) c = vec3(0.94, 0.9, 0.7);
        if (id.x == 3) c = vec3(0.07, 0.07, 0.08);
        if (id.x == 7) c = 0.5 + 0.5 * vec3(texture(tex[4], uv * 2.0 + vec2(time.x * 0.11, time.x * 0.05)).r);
        vec3 L = normalize(vec3(0.45, 0.8, 0.35));
        float d = id.x == 2 ? 0.8 : max(dot(normalize(nn), L), 0.0);
        // Dappled canopy shadow, drifting slowly over whatever it falls on.
        float s = texture(tex[5], wp.xz * 0.045 + vec2(0.006 * sin(time.x * 1.3), 0.005 * time.x)).r;
        s = id.x >= 4 && id.x <= 5 ? 1.0 : 0.38 + 0.62 * smoothstep(0.32, 0.42, s);
        c *= 0.34 + 1.05 * d * s;
        float z = id.x == 5 ? 0.0 : distance(wp, eye.xyz);
        c = mix(c, vec3(0.70, 0.60, 0.53), 1.0 - exp(-z * eye.w));
    }
    // Empty glyph texels must preserve the surface, motion and depth below.
    if (id.x == 6 && t.a <= 0.0) discard;
    col = vec4(clamp(c, 0.0, 1.0), id.x == 6 ? t.a : 0.0);
    vec2 a = now.xy / now.w, b = was.xy / was.w;
    aux = vec4((b - a) * 0.5 * out_size, float(id.x), instance);
}
)";
static GLuint shader(GLenum k, const char *s) {
    GLuint o = glCreateShader(k); glShaderSource(o, 1, &s, 0); glCompileShader(o);
    GLint ok; glGetShaderiv(o, GL_COMPILE_STATUS, &ok);
    if (!ok) { char l[4096]; glGetShaderInfoLog(o, 4096, 0, l); DIE("%s", l); }
    return o;
}
static const char *QVS = "#version 460\nvoid main(){vec2 p=vec2(gl_VertexID&1,gl_VertexID>>1)*4.0-1.0;gl_Position=vec4(p,0,1);}";
static const char *SKYFS = R"(#version 460
layout(location=0) out vec4 col; layout(location=1) out vec4 aux;
layout(std430, binding=0) readonly buffer S { mat4 vp[2]; vec4 time; vec4 offs; vec4 actor[2]; vec4 eye; mat4 hand[2]; };
layout(location=0) uniform vec2 size; layout(location=2) uniform mat4 inv; layout(location=3) uniform vec2 out_size;
void main() {
    vec2 q = gl_FragCoord.xy / size * 2.0 - 1.0 - offs.xy;
    vec4 d = inv * vec4(q, 0.0, 1.0); vec3 r = normalize(d.xyz / d.w - eye.xyz);
    col = vec4(mix(vec3(0.76, 0.62, 0.55), vec3(0.46, 0.50, 0.60), clamp(r.y * 1.6 + 0.1, 0.0, 1.0)), 0.0);
    vec4 w = vp[1] * vec4(r, 0.0); // direction at infinity, independent of translation
    aux = vec4((w.xy / w.w - q) * 0.5 * out_size, 0.0, 0.0);
})";
static const char *ACCUMULATE = R"(#version 460
layout(binding=12) uniform sampler2D t;
layout(location=0) out vec4 c;
layout(location=0) uniform float k;
layout(location=1) uniform int transfer;
void main() {
    vec4 v = texelFetch(t, ivec2(gl_FragCoord.xy), 0);
    vec3 x = clamp(v.rgb, 0., 1.);
    if (transfer == 1)
        v.rgb = mix(x / 12.92, pow((x + .055) / 1.055, vec3(2.4)), greaterThan(x, vec3(.04045)));
    if (transfer == 2)
        v.rgb = mix(x * 12.92, 1.055 * pow(x, vec3(1./2.4)) - .055, greaterThan(x, vec3(.0031308)));
    c = v * k;
})";
struct Target { GLuint fb, c, a, z; int w, h; };
static Target target(int w, int h, GLenum cf) {
    Target t{}; t.w = w; t.h = h;
    glCreateTextures(GL_TEXTURE_2D, 1, &t.c); glTextureStorage2D(t.c, 1, cf, w, h);
    glCreateTextures(GL_TEXTURE_2D, 1, &t.a); glTextureStorage2D(t.a, 1, GL_RGBA32F, w, h);
    glCreateTextures(GL_TEXTURE_2D, 1, &t.z); glTextureStorage2D(t.z, 1, GL_DEPTH_COMPONENT32F, w, h);
    glCreateFramebuffers(1, &t.fb);
    glNamedFramebufferTexture(t.fb, GL_COLOR_ATTACHMENT0, t.c, 0); glNamedFramebufferTexture(t.fb, GL_COLOR_ATTACHMENT1, t.a, 0);
    glNamedFramebufferTexture(t.fb, GL_DEPTH_ATTACHMENT, t.z, 0);
    return t;
}
struct Scene { float vp[2][16], time[4], offs[4], actor[2][4], eye[4], hand[2][16]; };
static M view(V e, float yaw, float pitch, float w, float h, bool local) {
    float f = 1.f / tanf(.5f * 1.0f), n = .05f; // 57 degree vertical field of view
    // Row zero of the image is the top, so clip y points down.
    M P{}; P.m[0] = f * h / w; P.m[5] = -f; P.m[10] = -1; P.m[11] = -1; P.m[14] = -2*n;
    if (local) return P;
    float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    M Y{}; Y.m[0]=cy; Y.m[8]=sy; Y.m[5]=1; Y.m[2]=-sy; Y.m[10]=cy; Y.m[15]=1;
    M X{}; X.m[0]=1; X.m[5]=cp; X.m[9]=-sp; X.m[6]=sp; X.m[10]=cp; X.m[15]=1;
    M T{}; T.m[0]=T.m[5]=T.m[10]=T.m[15]=1; T.m[12]=-e.x; T.m[13]=-e.y; T.m[14]=-e.z;
    return mul(P, mul(X, mul(Y, T)));
}
static bool invert(const float *m, float *o) {
    double a[4][8]; for (int i=0;i<4;i++) for (int j=0;j<4;j++) { a[i][j]=m[j*4+i]; a[i][j+4]=i==j; }
    for (int i=0;i<4;i++) { int p=i; for (int r=i;r<4;r++) if (fabs(a[r][i])>fabs(a[p][i])) p=r; if (fabs(a[p][i])<1e-14) return false;
        for (int j=0;j<8;j++) std::swap(a[i][j],a[p][j]); double d=a[i][i]; for (int j=0;j<8;j++) a[i][j]/=d;
        for (int r=0;r<4;r++) if (r!=i) { double f=a[r][i]; for (int j=0;j<8;j++) a[r][j]-=f*a[i][j]; } }
    for (int i=0;i<4;i++) for (int j=0;j<4;j++) o[j*4+i]=(float)a[i][j+4]; return true;
}
struct Pose { V e; float yaw, pitch; };
static Pose pose(const std::string &q, float t, int f, int n, float fps, unsigned seed) {
    if (q == "tour") { std::mt19937 g(seed * 1000 + f); std::uniform_real_distribution<float> U(0, 1); // another place in every frame
        Pose p{{-12 + 24*U(g), .5f + 2.5f*U(g), -26 + 30*U(g)}, 6.28f*U(g), -.5f + .7f*U(g)}; p.e.y += ground_y(p.e.x, p.e.z); return p; }
    Pose p{{0, 1.7f, 0}, 0, -.06f};
    auto walk = [&](float s) { p.e.z -= 3.0f * s; p.e.y += .035f * sinf(s * 11.f); p.e.x += .02f * sinf(s * 5.5f); };
    if (q == "pan") { p.yaw = .21f * t; p.pitch -= .03f * t; }
    else if (q == "turn") p.yaw = 2.1f * t - .4f;
    else if (q == "walk") walk(t);
    else if (q == "strafe") p.e.x = -1.0f + 1.6f * t;
    else if (q == "stopgo") { float a = n / 3 / fps; p.yaw = .30f * std::min(t, a); if (t > 2*a) walk(t - 2*a); }
    else if (q == "cut" && f >= n / 2) { p.e = {-1.5f, 1.4f, -9.f}; p.yaw = 2.2f; }
    p.e.y += ground_y(p.e.x, p.e.z);
    return p;
}
int main(int c, char **v) {
    if (c < 6) DIE("usage: render TEXDIR OUTDIR forest|town|mix|scrub SEQUENCE FRAMES [key=value ...]");
    std::string texdir = v[1], out = v[2], scene = v[3], seq = v[4], pattern = "rgss"; int frames = atoi(v[5]);
    int iw = 1280, ih = 720, ow = 1920, oh = 1080, spp = 64; float fps = 30, wind = 1, bias = 0; bool truth = true; unsigned seed = 7;
    bool snapshot = false, inputs = false, witness = true, layers = false;
    std::string hud = "fixed";
    int tail = 0;
    for (int i = 6; i < c; i++) {
        std::string s = v[i]; size_t e = s.find('='); if (e == s.npos) DIE("bad option %s", v[i]);
        std::string k = s.substr(0, e), x = s.substr(e + 1);
        if (k == "in") sscanf(x.c_str(), "%dx%d", &iw, &ih); else if (k == "out") sscanf(x.c_str(), "%dx%d", &ow, &oh);
        else if (k == "snapshot") snapshot = x != "0";
        else if (k == "inputs") inputs = x != "0";
        else if (k == "layers") layers = x == "1";
        else if (k == "tail") {
            char *end = nullptr;
            const long n = strtol(x.c_str(), &end, 10);
            if (x.empty() || *end || n < 0 || n > 64) DIE("bad tail length");
            tail = int(n);
        }
        else if (k == "witness") witness = x != "0";
        else if (k == "hud") hud = x;
        else if (k == "pattern") pattern = x; else if (k == "spp") spp = atoi(x.c_str()); else if (k == "fps") fps = atof(x.c_str());
        else if (k == "wind") wind = atof(x.c_str()); else if (k == "truth") truth = x != "0"; else if (k == "bias") bias = atof(x.c_str()); else if (k == "seed") seed = atoi(x.c_str()); else DIE("unknown key %s", k.c_str());
    }
    if (frames > INT_MAX - tail) DIE("too many frames");
    if (hud != "fixed" && hud != "hidden" && hud != "shifted" && hud != "blink") DIE("bad HUD mode");
    if (layers && (inputs || !truth)) DIE("layers=1 needs a standard reference");
    if (pattern != "rgss" && pattern != "grid" && pattern != "halton" && pattern != "halton8" &&
        pattern != "rgss2" && pattern != "off") DIE("bad jitter pattern");
    if (iw < 1 || ih < 1 || ow < 1 || oh < 1 || iw > 16384 || ih > 16384 || ow > 16384 || oh > 16384 ||
        !std::isfinite(fps) || fps <= 0 || frames < 1 || spp < 1 || spp > 4096) DIE("bad resolution, frame rate or sample count");
    const int side = (int)lroundf(sqrtf(spp));
    if (side * side != spp) DIE("spp must be a square");
    const int cycle = (int)ceil(8. * ow * ow / ((double)iw * iw));
    mkdir(out.c_str(), 0755);
    auto devs = (PFNEGLQUERYDEVICESEXTPROC)eglGetProcAddress("eglQueryDevicesEXT");
    auto plat = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDeviceEXT dv[8]; EGLint nd = 0; devs(8, dv, &nd); EGLContext cx = 0; EGLDisplay dp = 0;
    for (int i = 0; i < nd && !cx; i++) {
        dp = plat(EGL_PLATFORM_DEVICE_EXT, dv[i], 0); if (!eglInitialize(dp, 0, 0)) continue;
        eglBindAPI(EGL_OPENGL_API); EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 6, EGL_NONE};
        cx = eglCreateContext(dp, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca);
        if (cx && !eglMakeCurrent(dp, 0, 0, cx)) cx = 0;
    }
    if (!cx) DIE("no OpenGL 4.6 device");
    const char *names[] = {"needle_512x512","twig_512x512","fern_512x512","grass_512x512","stone_1024x1024","ground_1024x1024","brick_1024x1024","cloth_1024x1024","glyphs_1024x512"};
    GLuint tex[T_N]; glCreateTextures(GL_TEXTURE_2D, T_N, tex);
    for (int i = 0; i < T_N; i++) {
        int w, h; sscanf(strchr(names[i], '_') + 1, "%dx%d", &w, &h); std::vector<uint8_t> b(w * h * 4);
        FILE *f = fopen((texdir + "/" + names[i] + ".rgba").c_str(), "rb"); if (!f || fread(b.data(), 1, b.size(), f) != b.size()) DIE("missing %s", names[i]); fclose(f);
        int lv = i < 4 ? 6 : 10; glTextureStorage2D(tex[i], lv, GL_RGBA8, w, h); glTextureSubImage2D(tex[i], 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, b.data());
        glGenerateTextureMipmap(tex[i]); glTextureParameteri(tex[i], GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR); glTextureParameterf(tex[i], GL_TEXTURE_MAX_ANISOTROPY, 8);
        if (i < 4 || i == T_GLYPH) { glTextureParameteri(tex[i], GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTextureParameteri(tex[i], GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE); }
        glBindTextureUnit(i, tex[i]);
    }
    std::mt19937 g(seed); std::uniform_real_distribution<float> U(0, 1); Mesh m, hud0;
    auto R = [&](float a, float b) { return a + (b - a) * U(g); };
    for (int z = 0; z < 110; z++) for (int x = 0; x < 80; x++) {
        auto at = [&](int i, int j) { float X = (i - 40) * .8f, Z = 8 - j * .8f; return vert({X, ground_y(X, Z), Z}, X * .35f, Z * .35f, {0,1,0}, OPAQUE, scene == "town" ? T_BRICK : scene == "mix" ? T_GRASS + 1 + (int)(seed % 4) : T_GROUND); };
        quad(m, at(x,z), at(x,z+1), at(x+1,z+1), at(x+1,z));
    }
    if (scene == "forest") {
        for (int i = 0; i < 26; i++) { float x = R(-13, 13), z = R(-34, -2); if (fabsf(x) < 1.8f) x += x < 0 ? -2 : 2; rock(m, {x, ground_y(x,z) + .1f, z}, R(.3f, 1.5f), g); }
        for (int i = 0; i < 26; i++) {
            float x = R(-15, 15), z = R(-38, 5); if (fabsf(x) < 2.6f) x += x < 0 ? -3 : 3;
            if (i == 0) { x = 2.9f; z = -4.6f; }
            float y = ground_y(x, z), h = R(6, 11); box(m, {x, y + h*.45f, z}, {.10f, h*.5f, .10f}, OPAQUE, T_CLOTH, .5f);
            for (int k = 0; k < 62; k++) { float t = k / 62.f, a = k * 2.4f, l = (1 - t) * h * .23f + .35f; V d{cosf(a)*l, -.12f*l, sinf(a)*l};
                card(m, {x, y + .5f + t*h*.94f, z}, d, {-sinf(a)*l*.42f, 0, cosf(a)*l*.42f}, T_NEEDLE, R(0, 6.28f), .055f*l); }
        }
        for (int i = 0; i < 46; i++) {
            float x = R(-9, 9), z = R(-24, 2); if (fabsf(x) < 1.3f) x += x < 0 ? -1.4f : 1.4f; if (i == 0) { x = -.75f; z = -2.7f; } if (i == 1) { x = 1.5f; z = -3.4f; }
            float y = ground_y(x, z), s = R(.7f, 1.3f); int t = i % 3 == 0 ? T_FERN : T_TWIG;
            for (int k = 0; k < 9; k++) { float a = k * .7f + R(-.2f, .2f); card(m, {x + .1f*cosf(a), y - .05f, z + .1f*sinf(a)}, {R(-.2f,.2f)*s, s*R(.8f,1.1f), R(-.2f,.2f)*s}, {cosf(a)*.55f*s, 0, sinf(a)*.55f*s}, t, R(0, 6.28f), .05f*s); }
        }
        for (int i = 0; i < 2600; i++) { float x = R(-11, 11), z = R(-26, 3); if (fabsf(x) < .9f) continue; float a = R(0, 3.14f), s = R(.18f, .42f);
            card(m, {x, ground_y(x,z) - .02f, z}, {0, s, 0}, {cosf(a)*s*.6f, 0, sinf(a)*s*.6f}, T_GRASS, R(0, 6.28f), .06f*s); }
    } else if (scene == "scrub") { // Training only. Dense cover with a new camera on each frame.
        for (int i = 0; i < 18; ++i) {
            const float x = R(-11, 11), z = R(-23, 8);
            rock(m, {x, ground_y(x,z), z}, R(.2f, 2.1f), g);
        }
        for (int i = 0; i < 140; ++i) {
            const float x = R(-11, 11), z = R(-24, 6), h = R(.65f, 5.9f), y = ground_y(x,z);
            for (int k = 0; k < 18; ++k) {
                const float a = R(0, 6.28f), s = R(.05f,.40f)*h+.13f;
                card(m, {x, y+R(.15f,1.f)*h, z}, {s*cosf(a), R(-.2f,.6f)*s, s*sinf(a)},
                     {-.33f*s*sinf(a), 0, .33f*s*cosf(a)}, i%3 ? T_NEEDLE : T_TWIG, R(0, 6.28f), .07f*s);
            }
        }
        for (int i = 0; i < 1600; ++i) {
            const float x = R(-10,10), z = R(-25,8), a = R(0,6.28f), h = R(.1f,.9f);
            card(m, {x, ground_y(x,z), z}, {R(-.1f,.1f), h, R(-.1f,.1f)},
                 {cosf(a)*h, 0, sinf(a)*h}, i%5 ? T_GRASS : T_FERN, R(0,6.28f), .06f*h);
        }
    } else if (scene == "mix") { // training pictures: anything anywhere, never a scene that the tables measure
        auto X = [&] { return R(-14, 14); }; auto Z = [&] { return R(-30, 6); }; auto any = [&] { return T_STONE + (int)(U(g) * 3.99f); };
        for (int i = 0; i < 34; i++) { float x = X(), z = Z(); box(m, {x, ground_y(x,z) + R(0, 1.6f), z}, {R(.05f,1.4f), R(.1f,2.4f), R(.05f,1.4f)}, OPAQUE, any(), R(.3f, 3)); }
        for (int i = 0; i < 12; i++) { float x = X(), z = Z(); rock(m, {x, ground_y(x,z), z}, R(.2f, 1.4f), g); }
        for (int i = 0; i < 40; i++) { float x = X(), z = Z(), y = R(0, 4); wire(m, {x, y, z}, {x + R(-6,6), y + R(-2,2), z + R(-6,6)}, R(.004f, .03f), WIRE); }
        for (int i = 0; i < 8; i++) { float x = X(), z = Z(), dx = R(.1f, .5f); for (int k = 0; k < 24; k++) wire(m, {x + k*dx, 0, z}, {x + k*dx, R(1, 1.2f), z}, .008f, WIRE); }
        for (int i = 0; i < 900; i++) { float x = X(), z = Z(), a = R(0, 6.28f), s = R(.2f, 1.6f); card(m, {x, ground_y(x,z) + R(0, 3) * (i % 3 == 0), z}, {R(-.4f,.4f)*s, s, R(-.4f,.4f)*s}, {cosf(a)*.5f*s, 0, sinf(a)*.5f*s}, i % 4, R(0, 6.28f), .05f*s); }
        for (int i = 0; i < 26; i++) { char w[20]; for (int k = 0; k < 19; k++) w[k] = 33 + (int)(U(g) * 90); w[19] = 0; float s = R(.05f, .4f); text(m, w, {X(), R(.4f, 3), Z()}, {s, 0, 0}, {0, -1.5f*s, 0}, OPAQUE); }
    } else {
        for (int i = 0; i < 9; i++) for (int s = -1; s <= 1; s += 2) { float z = -2.f - i * 5.2f, x = s * R(5.2f, 6.4f), h = R(3, 6);
            box(m, {x, h - .5f, z}, {1.8f, h, 2.2f}, OPAQUE, T_BRICK, .5f);
            for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++) box(m, {x - s*1.81f, 1.2f + b*1.5f, z - 1.4f + a*1.4f}, {.02f, .45f, .32f}, OPAQUE, T_STONE, .8f); }
        for (int i = 0; i < 5; i++) { float z = -3.f - i*6.f; wire(m, {-4.6f, 3.4f, z}, {4.6f, 3.1f, z - 3.f}, .011f, WIRE); wire(m, {-4.6f, 3.7f, z - 1}, {4.6f, 3.5f, z - 2.f}, .008f, WIRE); }
        for (int i = 0; i < 90; i++) { float z = 1 - i*.24f; wire(m, {2.4f, 0, z}, {2.4f, 1.05f, z}, .009f, WIRE); }
        wire(m, {2.4f, 1.05f, 1}, {2.4f, 1.05f, -21}, .012f, WIRE);
        for (int i = 0; i < 6; i++) box(m, {R(-3.6f, 3.6f), .4f, -4.f - i*3.f}, {R(.2f,.5f), .4f, R(.2f,.5f)}, OPAQUE, i % 2 ? T_CLOTH : T_STONE, 1);
        for (int i = 0; i < 10; i++) { float x = i % 2 ? 3.1f : -3.2f, z = -3.f - i*1.9f; for (int k = 0; k < 6; k++) card(m, {x, .2f, z}, {R(-.2f,.2f), R(.7f,1.f), R(-.2f,.2f)}, {cosf(k*1.f)*.4f, 0, sinf(k*1.f)*.4f}, T_FERN, R(0,6.28f), .04f); }
    }
    { float z = -4.2f, x = -1.35f, y = ground_y(x, z); box(m, {x, y + 1.35f, z}, {.62f, .34f, .03f}, OPAQUE, T_CLOTH, 1); box(m, {x, y + .5f, z}, {.04f, .6f, .03f}, OPAQUE, T_CLOTH, 1);
      text(m, "RIVERWOOD 3", {x - .56f, y + 1.62f, z + .035f}, {.16f, 0, 0}, {0, -.24f, 0}, OPAQUE); text(m, "Whiterun 12 miles", {x - .55f, y + 1.33f, z + .035f}, {.10f, 0, 0}, {0, -.15f, 0}, OPAQUE); }
    { // an actor: torso, head and four limbs, in its own space
      box(m, {0, 1.15f, 0}, {.21f, .32f, .13f}, ACTOR, T_CLOTH, 3); box(m, {0, 1.62f, 0}, {.10f, .13f, .11f}, ACTOR, T_STONE, 4);
      for (int s = -1; s <= 1; s += 2) { size_t q = m.v.size(); box(m, {s*.28f, 1.12f, 0}, {.06f, .30f, .07f}, ACTOR, T_GROUND, 4); for (size_t i = q; i < m.v.size(); i++) m.v[i].phase = s * 1.4f;
        q = m.v.size(); box(m, {s*.11f, .42f, 0}, {.08f, .42f, .09f}, ACTOR, T_CLOTH, 4); for (size_t i = q; i < m.v.size(); i++) m.v[i].phase = -s * .84f; } }
    { box(m, {.26f, -.22f, -.62f}, {.018f, .30f, .02f}, HELD, T_CLOTH, 5); box(m, {.26f, -.20f, -.60f}, {.03f, .05f, .03f}, HELD, T_GROUND, 5);
      box(m, {.42f, -.32f, -.75f}, {.05f, .05f, .22f}, HELD, T_STONE, 4); wire(m, {.20f, .05f, -.60f}, {.215f, -.5f, -.60f}, .0009f, HELD); }
    ++m.surface;
    for (int i = 0; i < 18; i++) for (int j = 0; j < 18; j++) { auto at = [&](int a, int b) { float X = -9.f + a*.3f, Z = -30.f - b*.9f; return vert({X + 12.f, .7f, Z}, X*.2f, Z*.2f, {0,1,0}, LIVE, T_STONE); };
        quad(m, at(i,j), at(i,j+1), at(i+1,j+1), at(i+1,j)); }
    size_t world = m.v.size();
    GLuint vbo, vao, sb; glCreateBuffers(1, &vbo); glNamedBufferData(vbo, (world + 4096) * sizeof(Vert), 0, GL_DYNAMIC_DRAW); glNamedBufferSubData(vbo, 0, world * sizeof(Vert), m.v.data());
    glCreateVertexArrays(1, &vao); glVertexArrayVertexBuffer(vao, 0, vbo, 0, sizeof(Vert));
    int off[] = {0, 12, 20, 32, 40}, cnt[] = {3, 2, 3, 2, 2};
    for (int i = 0; i < 5; i++) { glEnableVertexArrayAttrib(vao, i); glVertexArrayAttribFormat(vao, i, cnt[i], GL_FLOAT, 0, off[i]); glVertexArrayAttribBinding(vao, i, 0); }
    glEnableVertexArrayAttrib(vao, 5);
    glVertexArrayAttribFormat(vao, 5, 1, GL_FLOAT, 0, offsetof(Vert, surface));
    glVertexArrayAttribBinding(vao, 5, 0);
    glBindVertexArray(vao); glCreateBuffers(1, &sb); glNamedBufferStorage(sb, sizeof(Scene), 0, GL_DYNAMIC_STORAGE_BIT); glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, sb);
    auto program = [&](const char *a, const char *b) { GLuint p = glCreateProgram(); glAttachShader(p, shader(GL_VERTEX_SHADER, a)); glAttachShader(p, shader(GL_FRAGMENT_SHADER, b)); glLinkProgram(p);
        GLint ok; glGetProgramiv(p, GL_LINK_STATUS, &ok); if (!ok) { char l[2048]; glGetProgramInfoLog(p, 2048, 0, l); DIE("%s", l); } return p; };
    GLuint geo = program(VS, FS), sky = program(QVS, SKYFS);
    GLuint add = program(QVS, ACCUMULATE);
    for (int i = 0; i < T_N; i++) glProgramUniform1i(geo, glGetUniformLocation(geo, ("tex[" + std::to_string(i) + "]").c_str()), i);
    Target ti = target(iw, ih, GL_RGBA8), to = target(ow, oh, inputs ? GL_RGBA32F : GL_RGBA8);
    Target sum = target(ow, oh, GL_RGBA32F), final = target(ow, oh, GL_RGBA8);
    Target under = layers ? target(ow, oh, GL_RGBA32F) : Target{};
    GLenum two[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    for (GLuint f : {ti.fb, to.fb}) glNamedFramebufferDrawBuffers(f, 2, two);
    FILE *fi = fopen((out + "/in.rgba").c_str(), "wb"), *ft = fopen((out + "/truth.rgba").c_str(), "wb"), *ff = fopen((out + "/flow.bin").c_str(), "wb"), *fd = fopen((out + "/id.bin").c_str(), "wb"), *fl = fopen((out + "/labels.txt").c_str(), "w");
    if (!fi || !ft || !ff || !fd || !fl) DIE("cannot write %s", out.c_str());
    auto extra = [&](const char *name, bool enabled) -> FILE * {
        const std::string path = out + "/" + name;
        if (!enabled) {
            // Never consume old provenance with freshly rendered data.
            if (!remove(path.c_str()) || errno == ENOENT) return nullptr;
            DIE("cannot remove stale %s", path.c_str());
        }
        FILE *file = fopen(path.c_str(), "wb");
        if (!file) DIE("cannot write %s", path.c_str());
        return file;
    };
    FILE *surfaces = extra("instance.u32", witness && truth);
    FILE *coverage = extra("coverage.r8", witness && truth);
    FILE *screen = extra("screen.rgba", layers), *background = extra("world.rgba", layers);
    FILE *depth = extra("depth.r32f", inputs), *motion = extra("motion.rg16f", inputs);
    FILE *reactive = extra("reactive.r8", inputs), *linear = extra("truth.rgb16f", inputs && truth);
    const int RG[4][2] = {{-2,-6},{6,-2},{-6,2},{2,6}}, GR[4][2] = {{-4,-4},{4,-4},{-4,4},{4,4}}; // as the layer labels them
    const size_t ni = (size_t)iw * ih, no = (size_t)ow * oh, capacity = std::max(ni, no);
    std::vector<uint8_t> px(capacity * 4), ids(no), mask(capacity);
    std::vector<float> ax(capacity * 4), z(inputs ? ni : 0);
    std::vector<uint16_t> hf(no * 2), rgb(inputs ? no * 3 : 0);
    std::vector<uint32_t> instances(no);
    auto half = [](float f) { uint32_t b; memcpy(&b, &f, 4); int e = (int)((b >> 23) & 255) - 112; uint32_t s = (b >> 16) & 0x8000; if (e <= 0) return (uint16_t)s; if (e >= 31) return (uint16_t)(s | 0x7bff); return (uint16_t)(s | (e << 10) | ((b >> 13) & 1023)); };
    auto paint = [&](const Target &t, size_t h) {
        glBindFramebuffer(GL_FRAMEBUFFER, t.fb);
        glUseProgram(geo);
        glDisable(GL_DEPTH_TEST); glEnablei(GL_BLEND, 0);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glUniform1f(1, 0); glDrawArrays(GL_TRIANGLES, world, h); glDisable(GL_BLEND);
    };
    auto accumulate = [&](const Target &dst) {
        glBindFramebuffer(GL_FRAMEBUFFER, dst.fb);
        glUseProgram(add);
        glUniform1f(0, 1.f / (side * side));
        glBindTextureUnit(12, to.c);
        glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glDisable(GL_BLEND);
    };
    auto draw = [&](const Target &t, const Scene &s, size_t n, size_t h) {
        const bool integrated = inputs && t.fb == ti.fb;
        const float mw = integrated ? iw : ow, mh = integrated ? ih : oh;
        glNamedBufferSubData(sb, 0, sizeof s, &s); glBindFramebuffer(GL_FRAMEBUFFER, t.fb); glViewport(0, 0, t.w, t.h);
        float one = 1; glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDepthMask(1); glClearNamedFramebufferfv(t.fb, GL_DEPTH, 0, &one);
        float inv[16]; invert(s.vp[0], inv); glUseProgram(sky); glUniform2f(0, t.w, t.h); glUniformMatrix4fv(2, 1, 0, inv); glUniform2f(3, mw, mh); glDrawArrays(GL_TRIANGLES, 0, 3);
        glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glUseProgram(geo); glUniform2f(0, mw, mh);
        glUniform1f(1, inputs && !integrated ? 0.f : bias);
        glDrawArrays(GL_TRIANGLES, 0, n);
        paint(t, h);
    };
    for (int f = 0; f < frames + tail; f++) {
        const int tick = snapshot ? 0 : f;
        Mesh h; auto bar = [&](float x0, float y0, float x1, float y1) { quad(h, vert({x0,y0,0}, -1, 0, {0,0,1}, HUD, T_GLYPH), vert({x1,y0,0}, -1, 0, {0,0,1}, HUD, T_GLYPH), vert({x1,y1,0}, -1, 0, {0,0,1}, HUD, T_GLYPH), vert({x0,y1,0}, -1, 0, {0,0,1}, HUD, T_GLYPH)); };
        h.surface = m.surface + 1;
        bar(-.32f, -.93f, .32f, -.87f); text(h, "N    |    NE    |    E", {-.24f, -.945f, 0}, {.032f,0,0}, {0,.075f,0}, HUD);
        char num[32]; snprintf(num, sizeof num, "HP %d/100", 87 - tick / 8); text(h, num, {-.93f, .80f, 0}, {.04f,0,0}, {0,.09f,0}, HUD); text(h, "Press [E] to talk", {.45f, .55f, 0}, {.026f,0,0}, {0,.06f,0}, HUD); text(h, "+", {-.016f, -.036f, 0}, {.032f,0,0}, {0,.072f,0}, HUD);
        if (hud == "hidden" || (hud == "blink" && (tick / 3) % 2 == 0)) h.v.clear();
        if (!h.v.empty()) glNamedBufferSubData(vbo, world * sizeof(Vert), h.v.size() * sizeof(Vert), h.v.data());
        Scene s{}; const float T = 3 + tick / fps, L = snapshot ? T : T - 1 / fps;
        for (int k = 0; k < 2; k++) {
            int ff2 = k && tick ? tick - 1 : tick; Pose p = pose(seq, ff2 / fps, ff2, frames, fps, seed); M a = view(p.e, p.yaw, p.pitch, ow, oh, false), b = view(p.e, 0, 0, ow, oh, true);
            memcpy(s.vp[k], a.m, 64); memcpy(s.hand[k], b.m, 64); if (!k) { s.eye[0] = p.e.x; s.eye[1] = p.e.y; s.eye[2] = p.e.z; s.eye[3] = .018f; }
            float t = k ? L : T, X = .9f - .45f * (t - 3), Z = -5.2f; s.actor[k][0] = X; s.actor[k][1] = ground_y(X, Z); s.actor[k][2] = Z; s.actor[k][3] = 1;
        }
        s.time[0] = T; s.time[1] = f ? L : T; s.time[2] = wind;
        int pid = f & 3; float jx = 0, jy = 0;
        if (pattern == "rgss") { jx = RG[pid][0] / 16.f; jy = RG[pid][1] / 16.f; } else if (pattern == "grid") { jx = GR[pid][0] / 16.f; jy = GR[pid][1] / 16.f; }
        else if (pattern == "halton8" || pattern == "halton") {
            pid = f % (pattern == "halton8" ? 8 : cycle);
            float a = 0, b = 0, q = .5f;
            for (int i = pid + 1; i; i >>= 1, q *= .5f) a += q * (i & 1);
            q = 1/3.f;
            for (int i = pid + 1; i; i /= 3, q /= 3) b += q * (i % 3);
            jx = a - .5f; jy = b - .5f;
        }
        // The training pass for 2x2 coverage halves the offsets along with the dimensions.
        else if (pattern == "rgss2") { jx = RG[pid][0] / 8.f; jy = RG[pid][1] / 8.f; }
        // Clip y points down with the rows, and a label moves the picture towards +x, +y.
        s.offs[0] = 2 * jx / iw; s.offs[1] = 2 * jy / ih;
        if (hud == "shifted") { s.offs[2] = s.offs[0]; s.offs[3] = s.offs[1]; }
        draw(ti, s, world, h.v.size());
        glNamedFramebufferReadBuffer(ti.fb, GL_COLOR_ATTACHMENT0); glBindFramebuffer(GL_READ_FRAMEBUFFER, ti.fb); glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, iw, ih, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        if (inputs) {
            glReadBuffer(GL_COLOR_ATTACHMENT1);
            glReadPixels(0, 0, iw, ih, GL_RGBA, GL_FLOAT, ax.data());
            glReadPixels(0, 0, iw, ih, GL_DEPTH_COMPONENT, GL_FLOAT, z.data());
            const bool reset = !tick || seq == "tour" || (seq == "cut" && tick == frames / 2);
            // Input-space unjittered backward motion. For the already
            // composited display HUD, use the near plane and its true alpha.
            for (size_t i = 0; i < ni; ++i) {
                const int cls = (int)ax[4*i+2];
                z[i] = cls == HUD ? 1.f : 1.f - z[i];
                mask[i] = cls == LIVE ? 255 : px[4*i+3];
                for (int k = 0; k < 2; ++k) {
                    const float mv = ax[4*i+k];
                    ax[2*i+k] = reset || !std::isfinite(mv) ? 0.f : std::clamp(mv, -65504.f, 65504.f);
                }
            }
            // Reuse the raw RGBA staging buffer after saving the color below.
            fwrite(z.data(), 4, ni, depth);
            fwrite(mask.data(), 1, ni, reactive);
        }
        for (size_t i = 3; i < ni*4; i += 4) px[i] = 255;
        fwrite(px.data(), 1, ni*4, fi);
        if (inputs) {
            for (size_t i = 0; i < ni*2; ++i) {
                const uint16_t mv = half(ax[i]);
                memcpy(px.data() + 2*i, &mv, 2);
            }
            fwrite(px.data(), 4, ni, motion);
        }
        if (GLenum e = glGetError()) DIE("GL error %x at input %d", e, f);
        fprintf(fl, "%d %d %g %g\n", f, pid, jx, jy); if (!truth) continue;
        float zero[4]{}; glClearNamedFramebufferfv(sum.fb, GL_COLOR, 0, zero);
        if (layers) {
            // The input HUD has its actual rasterization, filtering, alpha
            // and projection. Never infer its colour from a covered world.
            glClearNamedFramebufferfv(ti.fb, GL_COLOR, 0, zero);
            paint(ti, h.v.size());
            glReadPixels(0, 0, iw, ih, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            fwrite(px.data(), 1, ni * 4, screen);
            glClearNamedFramebufferfv(under.fb, GL_COLOR, 0, zero);
        }
        glProgramUniform1i(add, 1, inputs ? 1 : 0);
        for (int i = 0; i < side * side; i++) {
            s.offs[0] = s.offs[2] = 2 * ((i % side + .5f) / side - .5f) / ow;
            s.offs[1] = s.offs[3] = 2 * ((i / side + .5f) / side - .5f) / oh;
            if (snapshot) { s.offs[0] += 2 * jx / iw; s.offs[1] += 2 * jy / ih; }
            draw(to, s, world, layers ? 0 : h.v.size());
            if (layers) {
                accumulate(under);
                paint(to, h.v.size());
            }
            accumulate(sum);
        }
        if (layers) {
            // Use the same RGBA8 conversion as truth.rgba. Reading the
            // float target straight to bytes rounds half values differently.
            glBindFramebuffer(GL_FRAMEBUFFER, final.fb);
            glUseProgram(add);
            glUniform1f(0, 1);
            glBindTextureUnit(12, under.c);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glReadPixels(0, 0, ow, oh, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            for (size_t i = 3; i < no*4; i += 4) px[i] = 255;
            fwrite(px.data(), 1, no*4, background);
        }
        if (linear) {
            glReadPixels(0, 0, ow, oh, GL_RGB, GL_HALF_FLOAT, rgb.data());
            fwrite(rgb.data(), 2, rgb.size(), linear);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, final.fb); glUseProgram(add); glUniform1f(0, 1);
        glUniform1i(1, inputs ? 2 : 0); glBindTextureUnit(12, sum.c); glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, final.fb); glReadPixels(0, 0, ow, oh, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        for (size_t i = 0; i < no; i++) { mask[i] = px[4*i+3]; px[4*i+3] = 255; }
        if (coverage) fwrite(mask.data(), 1, no, coverage);
        fwrite(px.data(), 1, no*4, ft);
        memset(s.offs, 0, sizeof s.offs);
        if (snapshot) { s.offs[0] = 2 * jx / iw; s.offs[1] = 2 * jy / ih; }
        draw(to, s, world, h.v.size());
        glBindFramebuffer(GL_READ_FRAMEBUFFER, to.fb); glReadBuffer(GL_COLOR_ATTACHMENT1); glReadPixels(0, 0, ow, oh, GL_RGBA, GL_FLOAT, ax.data()); glReadBuffer(GL_COLOR_ATTACHMENT0);
        for (int i = 0; i < ow*oh; i++) { hf[2*i] = half(ax[4*i]); hf[2*i+1] = half(ax[4*i+1]); ids[i] = (uint8_t)lroundf(ax[4*i+2]); }
        if (surfaces) {
            for (size_t i = 0; i < no; ++i) instances[i] = (uint32_t)ax[4*i+3];
            fwrite(instances.data(), 4, no, surfaces);
        }
        fwrite(hf.data(), 2, hf.size(), ff); fwrite(ids.data(), 1, ids.size(), fd);
        if (GLenum e = glGetError()) DIE("GL error %x at frame %d", e, f);
    }
    for (FILE *file : {fi, ft, ff, fd, fl, surfaces, coverage, screen, background, depth, motion, reactive, linear})
        if (file && (ferror(file) || fclose(file))) DIE("write failed in %s", out.c_str());
    printf("%s: %d frames %dx%d -> %dx%d %s\n", out.c_str(), frames, iw, ih, ow, oh, glGetString(GL_RENDERER));
}
