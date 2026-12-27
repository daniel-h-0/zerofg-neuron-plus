// score SEQDIR OUT.rgba [first=14] [size=1920x1080] [frames=1]: the arithmetic behind score.py.
// With timeline=FILE, each output frame maps to a reference index in FILE.
// Repeats have zero motion. Across skips there is no single reference flow,
// so score the image and screen-space change only on that transition.
// match=auto uses nearest-surface admission and renormalises matching taps
// when there are witnesses. Archived sets keep their class-only score.
// Prints JSON: per class the sums described there, and with frames=1 the flicker of each frame.
#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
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
struct Region {
    double error = 0, change = 0;
    size_t count = 0, severe = 0;
    void add(float e, float previous) {
        ++count;
        error += e * e;
        change += (e - previous) * (e - previous);
        severe += std::abs(e) >= 32;
    }
    void print(const char *name) const {
        printf(", \"%s\":{\"count\":%zu,\"severe\":%zu", name, count, severe);
        if (count) printf(",\"err\":%.4f,\"screen\":%.4f", sqrt(error / count), sqrt(change / count));
        printf("}");
    }
};
static bool load_timeline(const std::string &path, size_t frames, size_t refs,
                          std::vector<size_t> &timeline) {
    std::ifstream file(path);
    if (!file || !frames || frames > (size_t)std::numeric_limits<int>::max()) return false;
    for (size_t i = 0; i < frames; ++i) {
        size_t src;
        if (!(file >> src) || src >= refs || (i && src < timeline.back())) return false;
        timeline.push_back(src);
    }
    return (file >> std::ws).eof() && !file.bad();
}

int main(int c, char **v) {
    if (c < 3) return 1;
    std::string q = v[1], o = v[2], path, match = "auto";
    int first = 14, w = 1920, h = 1080, per = 0;
    for (int i = 3; i < c; i++) {
        sscanf(v[i], "first=%d", &first);
        sscanf(v[i], "size=%dx%d", &w, &h);
        sscanf(v[i], "frames=%d", &per);
        if (std::string(v[i]).rfind("match=", 0) == 0) match = v[i]+6;
        if (std::string(v[i]).rfind("timeline=", 0) == 0) {
            if (!path.empty() || !v[i][9]) return 1;
            path = v[i] + 9;
        }
    }
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384) return 1;
    if (first < 1) { fprintf(stderr, "first must be 1 or more: flicker compares with the frame before\n"); return 1; }
    const size_t N = (size_t)w * h, bytes = N * 4;
    const size_t output = len(o), reference = len(q + "/truth.rgba");
    std::vector<size_t> timeline;
    const std::string instance = q + "/instance.u32", alpha = q + "/coverage.r8";
    const bool witness = !access(instance.c_str(), F_OK) || !access(alpha.c_str(), F_OK);
    if (match == "auto") match = witness ? "support" : "class";
    if ((match != "class" && match != "support" && match != "nearest" && match != "strict") ||
        (match != "class" && !witness)) {
        fprintf(stderr, "need match=class or surface witnesses for nearest, support or strict\n");
        return 1;
    }
    const bool by_surface = match != "class", support = match == "support", strict = match == "strict";
    if (reference % bytes || output % bytes || len(q + "/id.bin") != reference / 4 ||
        len(q + "/flow.bin") != reference ||
        (witness && (len(instance) != reference || len(alpha) != reference / 4)) ||
        (!path.empty() && !load_timeline(path, output / bytes, reference / bytes, timeline))) {
        fprintf(stderr, "expected one ordered reference index per output and complete image, ID and flow data\n");
        return 1;
    }
    size_t count = timeline.empty() ? std::min(output, reference) / bytes : timeline.size();
    if (count <= (size_t)first || count > (size_t)std::numeric_limits<int>::max()) {
        fprintf(stderr, "no valid frame count for first=%d\n", first);
        return 1;
    }
    const int n = (int)count;
    const auto *surface = witness ? (const uint32_t *)map(instance) : nullptr;
    const auto *coverage = witness ? (const uint8_t *)map(alpha) : nullptr;
    Region covered, entered, left, changed, unsupported, mixed, boundary, all;
    auto O = (const uint8_t *)map(o), T = (const uint8_t *)map(q + "/truth.rgba"), I = (const uint8_t *)map(q + "/id.bin"); auto F = (const uint16_t *)map(q + "/flow.bin");
    std::vector<float> lut(65536); for (int i = 0; i < 65536; i++) lut[i] = un(i);
    std::vector<float> a(N), t(N), e(N), eb(N), pe(N), pb(N), x1(N), ho(N), ht(N);
    auto blur = [&](const std::vector<float> &s, std::vector<float> &d) {
        for (int y = 0; y < h; y++) { const float *r = &s[(size_t)y * w], *u = &s[(size_t)(y ? y - 1 : 0) * w], *b = &s[(size_t)(y < h - 1 ? y + 1 : y) * w]; float *z = &x1[(size_t)y * w]; for (int x = 0; x < w; x++) z[x] = .25f * (u[x] + 2 * r[x] + b[x]); }
        for (int y = 0; y < h; y++) { const float *r = &x1[(size_t)y * w]; float *z = &d[(size_t)y * w]; for (int x = 0; x < w; x++) z[x] = .25f * (r[x ? x - 1 : 0] + 2 * r[x] + r[x < w - 1 ? x + 1 : x]); }
    };
    double S[9][7]{}, screen[9]{}; std::string fr;
    for (int f = first - 1; f < n; f++) {
        size_t src = timeline.empty() ? (size_t)f : timeline[f];
        size_t prev = !f ? src : timeline.empty() ? src - 1 : timeline[f-1];
        const uint8_t *po = O + f * bytes, *pt = T + src * bytes;
        const uint8_t *id = I + src * N, *was = I + prev * N;
        const uint16_t *fl = F + src * N * 2;
        for (size_t i = 0; i < N; i++) { a[i] = .299f*po[4*i] + .587f*po[4*i+1] + .114f*po[4*i+2]; t[i] = .299f*pt[4*i] + .587f*pt[4*i+1] + .114f*pt[4*i+2]; e[i] = a[i] - t[i]; }
        blur(e, eb);
        if (f >= first) {
            blur(a, ho); blur(ho, ho); blur(t, ht); blur(ht, ht); double fs = 0; size_t fn = 0;
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
                size_t i = (size_t)y * w + x; int k = id[i] > 7 ? 0 : id[i]; float A = a[i] - ho[i], B = t[i] - ht[i];
                float px = x + (src == prev ? 0.f : lut[fl[2*i]]);
                float py = y + (src == prev ? 0.f : lut[fl[2*i+1]]);
                double d = 0, db = 0;
                bool ok = src - prev <= 1 && px >= 1 && py >= 1 && px < w - 2 && py < h - 2;
                if (!timeline.empty()) {
                    double change = e[i] - pe[i];
                    screen[k] += change * change;
                    screen[8] += change * change;
                }
                if (witness) {
                    const unsigned now = coverage[src*N+i], before = coverage[prev*N+i];
                    all.add(e[i], pe[i]);
                    if (now) covered.add(e[i], pe[i]);
                    if (now && !before) entered.add(e[i], pe[i]);
                    if (before && !now) left.add(e[i], pe[i]);
                    if (before && now && before != now) changed.add(e[i], pe[i]);
                    if (now && now < 255) mixed.add(e[i], pe[i]);
                }
                if (ok) {
                    int X = px, Y = py;
                    float u = px - X, r = py - Y;
                    size_t j = (size_t)Y * w + X;
                    auto same = [&](size_t tap) {
                        return was[tap] == id[i] && surface[prev*N+tap] == surface[src*N+i];
                    };
                    size_t nearest = (size_t)lroundf(py) * w + lroundf(px);
                    ok = by_surface ? same(nearest) : was[nearest] == id[i];
                    const size_t taps[] = {j, j+1, j+w, j+w+1};
                    float weight[] = {(1-u)*(1-r), u*(1-r), (1-u)*r, u*r};
                    float mass = 0;
                    bool conflict = false;
                    if (witness) {
                        for (int t = 0; t < 4; ++t) {
                            if (same(taps[t])) mass += weight[t];
                            else if (weight[t] > 0) { weight[t] = 0; conflict = true; }
                        }
                        if (mass == 0) unsupported.add(e[i], pe[i]);
                        else if (conflict) boundary.add(e[i], pe[i]);
                        if (strict && conflict) ok = false;
                        if (support && mass == 0) ok = false;
                    }
                    if (ok) {
                        auto sample = [&](const std::vector<float> &p) {
                            if (!support || !conflict)
                                return (p[j]*(1-u) + p[j+1]*u)*(1-r) + (p[j+w]*(1-u) + p[j+w+1]*u)*r;
                            float sum = 0;
                            for (int t = 0; t < 4; ++t) sum += weight[t] * p[taps[t]];
                            return sum / mass;
                        };
                        d = e[i] - sample(pe); db = eb[i] - sample(pb); fs += d*d; fn++;
                    }
                }
                for (int z : {k, 8}) { double *s = S[z]; s[0]++; s[1] += e[i]*e[i]; s[2] += ok; s[3] += d*d; s[4] += db*db; s[5] += A*B; s[6] += B*B; }
            }
            if (per) {
                char b[64];
                if (!fr.empty()) fr += ", ";
                if (fn) { snprintf(b, 64, "%.2f", sqrt(fs / fn)); fr += b; }
                else fr += "null";
            }
        }
        std::swap(e, pe); std::swap(eb, pb);
    }
    if (S[8][2] < 5000) { fprintf(stderr, "%s: too few pixels to score from frame %d on\n", v[2], first); return 1; }
    printf("{"); const char *nm[] = {"sky","opaque","foliage","wire","actor","held","hud","live","all"}; const char *sep = "";
    for (int k = 0; k < 9; k++) { double *s = S[k]; if (s[2] < 5000) continue;
        printf("%s\"%s\": {\"err\": %.4f, \"flick\": %.4f, \"flick2\": %.4f, \"detail\": %.4f, \"share\": %.0f", sep, nm[k], sqrt(s[1]/s[0]), sqrt(s[3]/s[2]), sqrt(s[4]/s[2]), s[5]/std::max(s[6],1e-9), s[0]);
        if (!timeline.empty()) printf(", \"screen\": %.4f", sqrt(screen[k]/s[0]));
        if (!timeline.empty() || witness) printf(", \"tracked\": %.0f", s[2]);
        printf("}");
        sep = ", ";
    }
    if (per) printf(", \"frames\": [%s]", fr.c_str());
    if (witness) {
        printf(", \"visibility\":{\"match\":\"%s\"", match.c_str());
        all.print("all");
        covered.print("covered");
        entered.print("entered");
        left.print("left");
        changed.print("changed");
        mixed.print("partial");
        unsupported.print("no_support");
        boundary.print("boundary");
        printf("}");
    }
    printf("}\n");
}
