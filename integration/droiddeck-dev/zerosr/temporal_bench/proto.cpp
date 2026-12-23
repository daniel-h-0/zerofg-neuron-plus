// Try a resolve in OpenGL before it is moved into the compositor.
//
//   proto SHADERDIR SEQDIR OUT.rgba [flow=gt|tile|zero|est] [spat=FILE.rgba] [drop=N] [-DNAME=VALUE ...]
//
// Runs box.frag (source size, two targets) and accum.frag (output size, float
// history) over a render.cpp sequence. flow=gt hands the resolve the renderer's
// own motion, tile the median of it in 16-pixel source tiles, est runs flow_*.comp
// on the pictures alone, so that the resolve and the motion search can be judged apart.
// With flow=est the error of the estimate against the truth is printed.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#define GL_GLEXT_PROTOTYPES
#include <GL/glcorearb.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#define DIE(...) do { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); exit(1); } while (0)
static std::string defs, dir;
static std::string text(const std::string &p) { std::ifstream f(p); if (!f) DIE("missing %s", p.c_str()); std::stringstream s; s << f.rdbuf(); return s.str(); }
static GLuint shader(GLenum k, const std::string &src) {
    GLuint o = glCreateShader(k); const char *s = src.c_str(); glShaderSource(o, 1, &s, 0); glCompileShader(o); GLint ok; glGetShaderiv(o, GL_COMPILE_STATUS, &ok);
    if (!ok) { char l[8192]; glGetShaderInfoLog(o, 8192, 0, l); DIE("%s", l); } return o;
}
static GLuint link(std::vector<GLuint> s) { GLuint p = glCreateProgram(); for (GLuint x : s) glAttachShader(p, x); glLinkProgram(p); GLint ok; glGetProgramiv(p, GL_LINK_STATUS, &ok); if (!ok) { char l[8192]; glGetProgramInfoLog(p, 8192, 0, l); DIE("%s", l); } return p; }
static std::string body(const std::string &n) { return "#version 460\n" + defs + text(dir + "/" + n); }
static GLuint frag(const char *n) { return link({shader(GL_VERTEX_SHADER, "#version 460\nvoid main(){vec2 p=vec2(gl_VertexID&1,gl_VertexID>>1)*4.0-1.0;gl_Position=vec4(p,0,1);}"), shader(GL_FRAGMENT_SHADER, body(n))}); }
static GLuint tex(int w, int h, GLenum f, bool lin, int lv = 1) {
    GLuint t; glCreateTextures(GL_TEXTURE_2D, 1, &t); glTextureStorage2D(t, lv, f, w, h); GLint m = lin ? GL_LINEAR : GL_NEAREST;
    glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, lv > 1 ? GL_LINEAR_MIPMAP_NEAREST : m); glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, m); glTextureParameteri(t, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTextureParameteri(t, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    float z[4]{}; for (int i = 0; i < lv; i++) glClearTexImage(t, i, GL_RGBA, GL_FLOAT, z); return t;
}
static GLuint fbo(std::vector<GLuint> t) { GLuint f; glCreateFramebuffers(1, &f); GLenum a[4]; for (size_t i = 0; i < t.size(); i++) { a[i] = GL_COLOR_ATTACHMENT0 + i; glNamedFramebufferTexture(f, a[i], t[i], 0); } glNamedFramebufferDrawBuffers(f, t.size(), a); return f; }
static float un(uint16_t h) { int e = (h >> 10) & 31, m = h & 1023; float v = e ? ldexpf(1024 + m, e - 25) : ldexpf(m, -24); return h & 0x8000 ? -v : v; }
int main(int c, char **v) {
    if (c < 4) DIE("usage: proto SHADERDIR SEQDIR OUT.rgba [flow=gt|tile|zero|est] [spat=FILE] [drop=N] [-DNAME=VALUE ...]");
    dir = v[1]; std::string q = v[2], flow = "gt", spat; int drop = 0, W = 1280, H = 720, OW = 1920, OH = 1080;
    for (int i = 4; i < c; i++) { std::string s = v[i]; if (!s.rfind("flow=", 0)) flow = s.substr(5); else if (!s.rfind("spat=", 0)) spat = s.substr(5); else if (!s.rfind("drop=", 0)) drop = atoi(s.c_str() + 5);
        else if (sscanf(v[i], "size=%dx%d", &W, &H) == 2 || sscanf(v[i], "out=%dx%d", &OW, &OH) == 2) {}
        else if (!s.rfind("-D", 0)) { s = s.substr(2); size_t e = s.find('='); defs += "#undef " + s.substr(0, e) + "\n#define " + s.substr(0, e) + " " + (e == s.npos ? "1" : s.substr(e + 1)) + "\n"; } else DIE("unknown option %s", v[i]); }
    auto devs = (PFNEGLQUERYDEVICESEXTPROC)eglGetProcAddress("eglQueryDevicesEXT"); auto plat = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDeviceEXT dv[8]; EGLint nd = 0; devs(8, dv, &nd); EGLContext cx = 0;
    for (int i = 0; i < nd && !cx; i++) { EGLDisplay dp = plat(EGL_PLATFORM_DEVICE_EXT, dv[i], 0); if (!eglInitialize(dp, 0, 0)) continue; eglBindAPI(EGL_OPENGL_API);
        EGLint a[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 6, EGL_NONE}; cx = eglCreateContext(dp, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, a); if (cx && !eglMakeCurrent(dp, 0, 0, cx)) cx = 0; }
    if (!cx) DIE("no OpenGL 4.6"); GLuint vao; glCreateVertexArrays(1, &vao); glBindVertexArray(vao);
    FILE *fi = fopen((q + "/in.rgba").c_str(), "rb"), *fl = fopen((q + "/labels.txt").c_str(), "r"), *ff = fopen((q + "/flow.bin").c_str(), "rb"), *fd8 = fopen((q + "/id.bin").c_str(), "rb"), *fs = spat.empty() ? 0 : fopen(spat.c_str(), "rb"), *fo = fopen(v[3], "wb");
    if (!fi || !fl || !ff || !fo || (!spat.empty() && !fs)) DIE("cannot open the sequence or the output");
    const int N = 8, TW = (W + 15) / 16, TH = (H + 15) / 16; GLuint cur[N]; for (auto &t : cur) t = tex(W, H, GL_RGBA8, true);
    GLuint hist[2] = {tex(OW, OH, GL_RGBA16F, true), tex(OW, OH, GL_RGBA16F, true)}, aux[2] = {tex(OW, OH, GL_RGBA16F, true), tex(OW, OH, GL_RGBA16F, true)};
    GLuint lo[2] = {tex(W, H, GL_RGBA8, true), tex(W, H, GL_RGBA8, true)}, hi[2] = {tex(W, H, GL_RGBA8, true), tex(W, H, GL_RGBA8, true)};
    GLuint sp = tex(OW, OH, GL_RGBA8, true), fg = tex(OW, OH, GL_RG16F, true), ft = tex(TW, TH, GL_RGBA16F, true), out = tex(OW, OH, GL_RGBA8, false);
    GLuint pyr[2] = {tex(W / 2, H / 2, GL_R16F, true, 6), tex(W / 2, H / 2, GL_R16F, true, 6)}, est[2] = {tex(TW, TH, GL_RGBA16F, false), tex(TW, TH, GL_RGBA16F, false)}, prevf = tex(TW, TH, GL_RGBA16F, true);
    GLuint fb[2] = {fbo({lo[0], hi[0]}), fbo({lo[1], hi[1]})}, fa[2] = {fbo({hist[0]}), fbo({hist[1]})}, fz = fbo({out});
    GLuint dense = tex(W / 2, H / 2, GL_RGBA16F, false), fd = fbo({dense}), pd = frag("flow_dense.frag"); GLuint ps = frag("sharp.frag"); GLuint pb = frag("box.frag"), pa = frag("accum.frag"), pp = 0, pc = 0, pf = 0, pm = 0;
    if (flow == "est") { pp = link({shader(GL_COMPUTE_SHADER, body("flow_pyr.comp"))}); pc = link({shader(GL_COMPUTE_SHADER, body("flow_coarse.comp"))}); pf = link({shader(GL_COMPUTE_SHADER, body("flow_fine.comp"))}); pm = link({shader(GL_COMPUTE_SHADER, body("flow_smooth.comp"))}); }
    std::vector<uint8_t> px((size_t)OW * OH * 4); std::vector<uint16_t> gt((size_t)OW * OH * 2); std::vector<uint8_t> ids((size_t)OW * OH); std::vector<float> tl(TW * TH * 4), lut(65536); for (int i = 0; i < 65536; i++) lut[i] = un(i);
    float J[N][2]{}; int f, pid, last = -1, valid = 0; float jx, jy; double fe = 0, fe1 = 0, de = 0, de1 = 0; long fn = 0, dnn = 0, cn[8]{}; double cd[8]{}, c5[8]{}; GLuint tq; glCreateQueries(GL_TIME_ELAPSED, 1, &tq); double ns = 0; int nq = 0;
    for (int k = 0; fscanf(fl, "%d %d %f %f", &f, &pid, &jx, &jy) == 4; ) {
        if (fread(px.data(), 1, (size_t)W * H * 4, fi) != (size_t)W * H * 4) break;
        std::vector<uint8_t> in(px.begin(), px.begin() + (size_t)W * H * 4); size_t got = fread(gt.data(), 4, (size_t)OW * OH, ff); got = fread(ids.data(), 1, ids.size(), fd8); if (fs) got = fread(px.data(), 1, px.size(), fs); (void)got;
        if (drop && f && f % drop == 0) { glGetTextureImage(out, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.size(), px.data()); fwrite(px.data(), 1, px.size(), fo); continue; }
        int a = k & 1, b = !a, n = k % N; glTextureSubImage2D(cur[n], 0, 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, in.data()); J[n][0] = jx; J[n][1] = jy; if (fs) glTextureSubImage2D(sp, 0, 0, 0, OW, OH, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        if (flow == "gt") glTextureSubImage2D(fg, 0, 0, 0, OW, OH, GL_RG, GL_HALF_FLOAT, gt.data());
        std::vector<float> med(TW * TH * 2);
        for (int y = 0; y < TH; y++) for (int x = 0; x < TW; x++) { std::vector<float> X, Y; for (int j = 1; j < 24; j += 3) for (int i = 1; i < 24; i += 3) { int xx = x * 24 + i, yy = y * 24 + j; if (xx < OW && yy < OH) { size_t z = ((size_t)yy * OW + xx) * 2; X.push_back(lut[gt[z]]); Y.push_back(lut[gt[z + 1]]); } }
            std::nth_element(X.begin(), X.begin() + X.size() / 2, X.end()); std::nth_element(Y.begin(), Y.begin() + Y.size() / 2, Y.end()); size_t z = y * TW + x; med[2*z] = X[X.size() / 2]; med[2*z+1] = Y[Y.size() / 2]; tl[4*z] = med[2*z]; tl[4*z+1] = med[2*z+1]; tl[4*z+2] = 0; tl[4*z+3] = 1; }
        if (flow == "tile") glTextureSubImage2D(ft, 0, 0, 0, TW, TH, GL_RGBA, GL_FLOAT, tl.data());
        const int p1 = (k + N - 1) % N; auto common = [&](GLuint p) { glUseProgram(p); glUniform4f(0, W, H, OW, OH); glUniform4f(1, jx, jy, J[p1][0], J[p1][1]); glUniform4f(2, valid, k, flow == "gt" ? 0 : 1, fs ? 1 : 0); while (glGetError()) {} /* a pass may not use all three */ };
        glBeginQuery(GL_TIME_ELAPSED, tq);
        if (flow == "est") {
            for (int m = 0; m < 2; m++) { common(pp); glUniform1i(3, m); glBindTextureUnit(0, m ? hist[b] : cur[n]); glBindImageTexture(0, pyr[m], 0, 0, 0, GL_WRITE_ONLY, GL_R16F); glDispatchCompute((W / 2 + 7) / 8, (H / 2 + 7) / 8, 1); glMemoryBarrier(GL_ALL_BARRIER_BITS); glGenerateTextureMipmap(pyr[m]); }
            glBindTextureUnit(0, pyr[0]); glBindTextureUnit(1, pyr[1]);
            common(pc); glBindTextureUnit(2, prevf); glBindImageTexture(0, est[0], 0, 0, 0, GL_WRITE_ONLY, GL_RGBA16F); glDispatchCompute((TW + 7) / 8, (TH + 7) / 8, 1); glMemoryBarrier(GL_ALL_BARRIER_BITS);
            common(pf); glBindTextureUnit(2, est[0]); glBindTextureUnit(5, prevf); glBindImageTexture(0, est[1], 0, 0, 0, GL_WRITE_ONLY, GL_RGBA16F); glDispatchCompute((TW + 7) / 8, (TH + 7) / 8, 1); glMemoryBarrier(GL_ALL_BARRIER_BITS);
            common(pm); glBindTextureUnit(0, est[1]); glBindImageTexture(0, ft, 0, 0, 0, GL_WRITE_ONLY, GL_RGBA16F); glDispatchCompute((TW + 7) / 8, (TH + 7) / 8, 1); glMemoryBarrier(GL_ALL_BARRIER_BITS); glBindTextureUnit(0, pyr[0]);
            common(pd); glBindTextureUnit(2, ft); glViewport(0, 0, W / 2, H / 2); glBindFramebuffer(GL_FRAMEBUFFER, fd); glDrawArrays(GL_TRIANGLES, 0, 3);
            glCopyImageSubData(ft, GL_TEXTURE_2D, 0, 0, 0, 0, prevf, GL_TEXTURE_2D, 0, 0, 0, 0, TW, TH, 1);
        }
        GLuint F = flow == "gt" ? fg : flow == "est" ? dense : ft; if (!valid && flow != "gt") { float z[4]{}; glClearTexImage(ft, 0, GL_RGBA, GL_FLOAT, z); glClearTexImage(dense, 0, GL_RGBA, GL_FLOAT, z); }
        common(pb); glViewport(0, 0, W, H); glBindFramebuffer(GL_FRAMEBUFFER, fb[a]); glBindTextureUnit(0, cur[n]); glBindTextureUnit(1, lo[b]); glBindTextureUnit(2, hi[b]); glBindTextureUnit(3, F); glBindTextureUnit(4, cur[p1]); glDrawArrays(GL_TRIANGLES, 0, 3);
        common(pa); glViewport(0, 0, OW, OH); glBindFramebuffer(GL_FRAMEBUFFER, fa[a]); glBindTextureUnit(0, cur[n]); glBindTextureUnit(1, hist[b]); glBindTextureUnit(2, aux[b]); glBindTextureUnit(3, F); glBindTextureUnit(4, lo[a]); glBindTextureUnit(5, hi[a]); glBindTextureUnit(6, sp);
        glBindTextureUnit(7, cur[(k + N - 4) % N]); glBindTextureUnit(8, cur[p1]); glDrawArrays(GL_TRIANGLES, 0, 3);
        common(ps); glBindFramebuffer(GL_FRAMEBUFFER, fz); glBindTextureUnit(0, hist[a]); glDrawArrays(GL_TRIANGLES, 0, 3);
        glEndQuery(GL_TIME_ELAPSED); GLuint64 t; glGetQueryObjectui64v(tq, GL_QUERY_RESULT, &t); if (k > 7) { ns += t; nq++; }
        if (flow == "est" && getenv("DUMP") && f == atoi(getenv("DUMP"))) { FILE *g = fopen("dump.bin", "wb"); std::vector<float> z(TW * TH * 4); for (GLuint t : {est[0], est[1], ft}) { glGetTextureImage(t, 0, GL_RGBA, GL_FLOAT, z.size() * 4, z.data()); fwrite(z.data(), 4, z.size(), g); } fwrite(med.data(), 4, med.size(), g); fclose(g); }
        if (flow == "est" && valid) { std::vector<float> dn(W / 2 * (H / 2) * 4); glGetTextureImage(dense, 0, GL_RGBA, GL_FLOAT, dn.size() * 4, dn.data()); for (int y = 0; y < H / 2; y += 3) for (int x = 0; x < W / 2; x += 3) { size_t z = ((size_t)(y * 3 + 1) * OW + x * 3 + 1) * 2, w = (size_t)(y * (W / 2) + x) * 4; if (OW != 1920 || W != 1280) break; int id = ids[z / 2]; if (id == 0 || id == 7) continue; double d = hypot(dn[w] - lut[gt[z]], dn[w+1] - lut[gt[z+1]]); de += std::min(d, 20.0); de1 += d < .5; dnn++; cd[id] += std::min(d, 20.0); c5[id] += d < .5; cn[id]++; } glGetTextureImage(ft, 0, GL_RGBA, GL_FLOAT, tl.size() * 4, tl.data()); for (size_t z = 0; z < med.size() / 2; z++) { if (!ids[((z / TW) * 24 + 12) * (size_t)OW + (z % TW) * 24 + 12]) continue; double d = hypot(tl[4*z] - med[2*z], tl[4*z+1] - med[2*z+1]); fe += std::min(d, 20.0); fe1 += d < 1; fn++; } }
        glGetTextureImage(out, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.size(), px.data()); fwrite(px.data(), 1, px.size(), fo); valid = 1; last = f; k++;
        if (GLenum e = glGetError()) DIE("GL error %x at frame %d", e, f);
    }
    fclose(fo); (void)last; fprintf(stderr, "%s: %.0f us a frame", v[3], ns / std::max(nq, 1) / 1000); if (fn) fprintf(stderr, ", motion error %.2f px, %.0f %% within 1 px", fe / fn, 100 * fe1 / fn); if (dnn) fprintf(stderr, "; per pixel %.2f px, %.0f %% within 0.5 px", de / dnn, 100 * de1 / dnn); const char *nm[] = {"", "opaque", "foliage", "wire", "actor", "held", "hud"}; for (int i = 1; i < 7; i++) if (cn[i] > 500) fprintf(stderr, "; %s %.2f/%.0f%%", nm[i], cd[i] / cn[i], 100 * c5[i] / cn[i]); fputc('\n', stderr);
}
