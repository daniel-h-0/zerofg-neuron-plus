// score SEQDIR OUT.rgba [first=14] [size=1920x1080] [frames=1]: the arithmetic behind score.py.
// Prints JSON: per class the sums described there, and with frames=1 the flicker of each frame.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
static size_t len(const std::string &p) { struct stat s; if (stat(p.c_str(), &s)) { perror(p.c_str()); exit(1); } return s.st_size; }
static const void *map(const std::string &p) { int f = open(p.c_str(), O_RDONLY); void *m = mmap(0, len(p), PROT_READ, MAP_SHARED, f, 0); close(f); if (m == MAP_FAILED) { perror("mmap"); exit(1); } return m; }
static float un(uint16_t h) { int e = (h >> 10) & 31, m = h & 1023; float v = e ? ldexpf(1024 + m, e - 25) : ldexpf(m, -24); return h & 0x8000 ? -v : v; }
int main(int c, char **v) {
    if (c < 3) return 1;
    std::string q = v[1], o = v[2]; int first = 14, w = 1920, h = 1080, per = 0;
    for (int i = 3; i < c; i++) { sscanf(v[i], "first=%d", &first); sscanf(v[i], "size=%dx%d", &w, &h); sscanf(v[i], "frames=%d", &per); }
    const size_t N = (size_t)w * h; const int n = std::min(len(o), len(q + "/truth.rgba")) / (N * 4);
    auto O = (const uint8_t *)map(o), T = (const uint8_t *)map(q + "/truth.rgba"), I = (const uint8_t *)map(q + "/id.bin"); auto F = (const uint16_t *)map(q + "/flow.bin");
    std::vector<float> lut(65536); for (int i = 0; i < 65536; i++) lut[i] = un(i);
    std::vector<float> a(N), t(N), e(N), eb(N), pe(N), pb(N), x1(N), ho(N), ht(N);
    auto blur = [&](const std::vector<float> &s, std::vector<float> &d) {
        for (int y = 0; y < h; y++) { const float *r = &s[(size_t)y * w], *u = &s[(size_t)(y ? y - 1 : 0) * w], *b = &s[(size_t)(y < h - 1 ? y + 1 : y) * w]; float *z = &x1[(size_t)y * w]; for (int x = 0; x < w; x++) z[x] = .25f * (u[x] + 2 * r[x] + b[x]); }
        for (int y = 0; y < h; y++) { const float *r = &x1[(size_t)y * w]; float *z = &d[(size_t)y * w]; for (int x = 0; x < w; x++) z[x] = .25f * (r[x ? x - 1 : 0] + 2 * r[x] + r[x < w - 1 ? x + 1 : x]); }
    };
    double S[9][7]{}; std::string fr;
    for (int f = first - 1; f < n; f++) {
        const uint8_t *po = O + f * N * 4, *pt = T + f * N * 4, *id = I + f * N, *was = f ? id - N : id; const uint16_t *fl = F + f * N * 2;
        for (size_t i = 0; i < N; i++) { a[i] = .299f*po[4*i] + .587f*po[4*i+1] + .114f*po[4*i+2]; t[i] = .299f*pt[4*i] + .587f*pt[4*i+1] + .114f*pt[4*i+2]; e[i] = a[i] - t[i]; }
        blur(e, eb);
        if (f >= first) {
            blur(a, ho); blur(ho, ho); blur(t, ht); blur(ht, ht); double fs = 0; size_t fn = 0;
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
                size_t i = (size_t)y * w + x; int k = id[i] > 7 ? 0 : id[i]; float A = a[i] - ho[i], B = t[i] - ht[i];
                float px = x + lut[fl[2*i]], py = y + lut[fl[2*i+1]]; double d = 0, db = 0; bool ok = px >= 1 && py >= 1 && px < w - 2 && py < h - 2;
                if (ok) { size_t j = (size_t)lroundf(py) * w + lroundf(px); ok = was[j] == id[i]; }
                if (ok) { int X = px, Y = py; float u = px - X, r = py - Y; size_t j = (size_t)Y * w + X;
                    auto s = [&](const std::vector<float> &p) { return (p[j]*(1-u) + p[j+1]*u)*(1-r) + (p[j+w]*(1-u) + p[j+w+1]*u)*r; }; d = e[i] - s(pe); db = eb[i] - s(pb); fs += d*d; fn++; }
                for (int z : {k, 8}) { double *s = S[z]; s[0]++; s[1] += e[i]*e[i]; s[2] += ok; s[3] += d*d; s[4] += db*db; s[5] += A*B; s[6] += B*B; }
            }
            if (per) { char b[64]; snprintf(b, 64, "%s%.2f", fr.empty() ? "" : ", ", sqrt(fs / fn)); fr += b; }
        }
        std::swap(e, pe); std::swap(eb, pb);
    }
    printf("{"); const char *nm[] = {"sky","opaque","foliage","wire","actor","held","hud","live","all"}; const char *sep = "";
    for (int k = 0; k < 9; k++) { double *s = S[k]; if (s[2] < 5000) continue;
        printf("%s\"%s\": {\"err\": %.4f, \"flick\": %.4f, \"flick2\": %.4f, \"detail\": %.4f, \"share\": %.0f}", sep, nm[k], sqrt(s[1]/s[0]), sqrt(s[3]/s[2]), sqrt(s[4]/s[2]), s[5]/std::max(s[6],1e-9), s[0]); sep = ", "; }
    if (per) printf(", \"frames\": [%s]", fr.c_str());
    printf("}\n");
}
