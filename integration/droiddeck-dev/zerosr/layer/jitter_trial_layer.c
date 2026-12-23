/*
 * VK_LAYER_THOR_jitter_trial: DroidDeck-level sub-pixel jitter injection trial for ZeroSR.
 *
 * Implements three switchable injection backends in one standalone Vulkan layer (Windows x64 + DroidDeck aarch64 glibc):
 *   1. mode=viewport   — sub-pixel VkViewport.x/y shift (|j| < 0.5), Vulkan 1.0 core, pass + draw gated
 *                        (handles both dynamic viewports and static pipeline viewports + DXVK secondary CBs).
 *   2. mode=spirv      — SPIR-V vertex shader BuiltIn Position patcher reading a 64-bit BDA struct
 *                        { jx_ndc, jy_ndc, w_guard, 0 } with bit-exact w != 1.0 perspective guard
 *                        (zero descriptor/push-constant collisions; automatically spares fullscreen quads & 2D HUD).
 *   3. mode=sampleloc  — VK_EXT_sample_locations at VK_SAMPLE_COUNT_1_BIT (desktop comparison baseline;
 *                        cleanly refuses on Adreno/Turnip where sampleLocationSampleCounts omits 1_BIT).
 *
 * Settings: environment first, then JITTER_TRIAL_CONFIG file (reread every 0.5 s):
 *   mode=viewport|spirv|sampleloc|off      env JITTER_TRIAL_MODE     (default viewport)
 *   pattern=rgss4|halton8|diag2|fixed|off  env JITTER_TRIAL_PATTERN  (default rgss4)
 *   fixed_x=4  fixed_y=-4                  (in 1/16 px steps, for pattern=fixed)
 *   skip=swapchain,ldr,fullscreen,small    env JITTER_TRIAL_SKIP     (default swapchain,ldr,fullscreen,small)
 *   reach=wide|classic|ortho               env JITTER_TRIAL_REACH    (default wide: mode=spirv finds the scene by where the
 *                                        game draws solid geometry, see "which passes show the scene"; classic:
 *                                        skip, require_depth and match_res decide, as in the other modes, and as they
 *                                        do when skip or match_res is set without reach; ortho: wide, and vertices
 *                                        with w == 1 move too. The compositor's check can choose classic or ortho
 *                                        for one process: classic_pid, ortho_pid in the skip file)
 *   require_depth=1                        env JITTER_TRIAL_REQ_DEPTH (default 1: pass must have depth attachment)
 *   require_depth_state=1                  env JITTER_TRIAL_REQ_DSTATE (default 1: pipeline depthTest||depthWrite)
 *   w_guard=1                              env JITTER_TRIAL_W_GUARD  (default 1: spirv skips bit-exact w==1.0)
 *   match_res=auto|any|WxH                 env JITTER_TRIAL_RES      (default auto)
 *   flip_y=auto|0|1                        env JITTER_TRIAL_FLIP_Y   (default auto: infer from viewport.height < 0)
 *   step_on=present|submit                 env JITTER_TRIAL_STEP_ON  (default present; submit for headless tests)
 *   queue_us=0..25000                     paired adaptive pacing deadline (Linux/Android, default off)
 *   queue_next=2                         defer receipt and explicit cap until next publish (non-paired SPIR-V only);
 *                                        with pace_fps=60 and queue_us=25000, each entry first spaces four
 *                                        publications 25 ms apart to drain a compositor backlog. Any other
 *                                        value, or no key, keeps the post-present receipt and cap.
 *   queue_feedback=1                     opt in to a matched period up to 26250 us with RGSS4,
 *                                        post-present pacing, pace_fps=40 and queue_us=25000
 *   pace_fps=30..120                      explicit game cap, overrides adaptive rate (default off)
 *   log_every=5                            env JITTER_TRIAL_LOG_EVERY
 *   dump=1                                 (list every pass and draw class of next frame)
 *   phase_log=<path>                       env JITTER_TRIAL_PHASE_LOG (optional per-frame phase ledger)
 *   Log: JITTER_TRIAL_LOG, else stderr.
 *   State for the app: layer.state beside JITTER_TRIAL_SHM, one line per process (Linux/Android,
 *   see "state for the app" below). It says whether the process can jitter and, when not, why.
 */
#include "vulkan/vk_layer.h"
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define EXPORT
typedef volatile long jt_atomic;
static long at_get(jt_atomic *v) { return InterlockedCompareExchange(v, 0, 0); }
static void at_set(jt_atomic *v, long x) { InterlockedExchange(v, x); }
static long at_add(jt_atomic *v, long x) { return InterlockedExchangeAdd(v, x); }
static void lock_take(jt_atomic *l) { while (InterlockedExchange(l, 1)) YieldProcessor(); }
static void lock_give(jt_atomic *l) { InterlockedExchange(l, 0); }
static uint64_t now_ms(void) { return GetTickCount64(); }
static uint64_t now_ns(void) {
    /* Millisecond system ticks can repeat across consecutive desktop frames.
     * Use the monotonic counter so the same history checks run on both hosts. */
    LARGE_INTEGER count, freq;
    if (!QueryPerformanceFrequency(&freq) || !QueryPerformanceCounter(&count) || !freq.QuadPart)
        return now_ms() * 1000000ull;
    uint64_t q = (uint64_t)count.QuadPart, f = (uint64_t)freq.QuadPart;
    return (q / f) * 1000000000ull + (q % f) * 1000000000ull / f;
}
static unsigned long proc_id(void) { return GetCurrentProcessId(); }
static void write_shm_file(const char *path, int *fd_inout, const void *buf, size_t len) {
    (void)fd_inout;
    if (!path || !*path) return;
    FILE *f = fopen(path, "wb");
    if (f) { fwrite(buf, 1, len, f); fclose(f); }
}
static int read_small_file(const char *path, char *buf, int cap) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    int n = (int)fread(buf, 1, (size_t)cap - 1, f);
    fclose(f);
    buf[n < 0 ? 0 : n] = 0;
    return n;
}
static void append_log(const char *path, const char *text, int len) {
    if (path && *path) {
        FILE *f = fopen(path, "ab");
        if (f) { fwrite(text, 1, (size_t)len, f); fclose(f); return; }
    }
    fwrite(text, 1, (size_t)len, stderr);
    fflush(stderr);
}
#else
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);
char *getenv(const char *);
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
int vsnprintf(char *, size_t, const char *, va_list);
int open(const char *, int, ...);
long read(int, void *, size_t);
long write(int, const void *, size_t);
long pwrite(int, const void *, size_t, long);
long pread(int, void *, size_t, long);
int close(int);
struct jt_timespec { long tv_sec; long tv_nsec; };
int clock_gettime(int, struct jt_timespec *);
int nanosleep(const struct jt_timespec *, struct jt_timespec *);
int getpid(void);
int rename(const char *, const char *);
int unlink(const char *);
#define JT_O_RDONLY  0
#define JT_O_WRONLY  01
#define JT_O_CREAT   0100
#define JT_O_TRUNC   01000
#define JT_O_APPEND  02000
#define JT_O_CLOEXEC 02000000
/* The one flag here whose value depends on the architecture. */
#if defined(__aarch64__) || defined(__arm__)
#define JT_O_NOFOLLOW 0100000
#else
#define JT_O_NOFOLLOW 0400000
#endif
#define JT_CLOCK_MONOTONIC 1
#define JT_CLOCK_BOOTTIME 7
#define EXPORT __attribute__((visibility("default")))
typedef volatile long jt_atomic;
static long at_get(jt_atomic *v) { return __atomic_load_n(v, __ATOMIC_ACQUIRE); }
static void at_set(jt_atomic *v, long x) { __atomic_store_n(v, x, __ATOMIC_RELEASE); }
static long at_add(jt_atomic *v, long x) { return __atomic_fetch_add(v, x, __ATOMIC_RELAXED); }
#if defined(__aarch64__)
static void cpu_relax(void) { __asm__ __volatile__("yield"); }
#elif defined(__x86_64__) || defined(__i386__)
static void cpu_relax(void) { __asm__ __volatile__("pause"); }
#else
static void cpu_relax(void) {}
#endif
static void lock_take(jt_atomic *l) { while (__atomic_exchange_n(l, 1, __ATOMIC_ACQUIRE)) cpu_relax(); }
static void lock_give(jt_atomic *l) { __atomic_store_n(l, 0, __ATOMIC_RELEASE); }
static uint64_t now_ms(void) {
    struct jt_timespec t;
    clock_gettime(JT_CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}
static uint64_t now_ns(void) {
    struct jt_timespec t;
    clock_gettime(JT_CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
static unsigned long proc_id(void) { return (unsigned long)getpid(); }
static void write_shm_file(const char *path, int *fd_inout, const void *buf, size_t len) {
    if (!path || !*path) return;
    if (*fd_inout < 0)
        *fd_inout = open(path, JT_O_WRONLY | JT_O_CREAT | JT_O_CLOEXEC, 0644);
    if (*fd_inout >= 0) {
        if (pwrite(*fd_inout, buf, len, 0) != (long)len) { close(*fd_inout); *fd_inout = -1; }
    }
}
static int read_small_file(const char *path, char *buf, int cap) {
    int fd = open(path, JT_O_RDONLY | JT_O_CLOEXEC);
    if (fd < 0) return -1;
    int n = 0;
    while (n < cap - 1) {
        long r = read(fd, buf + n, (size_t)(cap - 1 - n));
        if (r <= 0) break;
        n += (int)r;
    }
    close(fd);
    buf[n] = 0;
    return n;
}
static void append_log(const char *path, const char *text, int len) {
    int fd = -1;
    if (path && *path) fd = open(path, JT_O_WRONLY | JT_O_CREAT | JT_O_APPEND | JT_O_CLOEXEC, 0644);
    if (fd >= 0) { write(fd, text, (size_t)len); close(fd); }
    else write(2, text, (size_t)len);
}
#endif

#include "spirv_jitter.h"
#include "jitter_shm.h"

#define LAYER_NAME "VK_LAYER_THOR_jitter_trial"
#define MAX_INSTANCES 8
#define MAX_DEVICES 16
#define MAX_VPS 16

static float jt_fabs(float x) { return x < 0.0f ? -x : x; }

/* ---------------------------------------------------------------- patterns & modes */

enum { MODE_OFF = 0, MODE_VIEWPORT = 1, MODE_SPIRV = 2, MODE_SAMPLELOC = 3 };
enum { PAT_OFF = 0, PAT_RGSS4 = 1, PAT_HALTON8 = 2, PAT_DIAG2 = 3, PAT_FIXED = 4, PAT_GRID2X2 = 5 };
enum { SKIP_SWAPCHAIN = 1, SKIP_LDR = 2, SKIP_DEPTHONLY = 4, SKIP_FULLSCREEN = 8, SKIP_SMALL = 16 };
enum { RES_AUTO = 0, RES_ANY = 1, RES_EXACT = 2 };
enum { FLIP_AUTO = 0, FLIP_OFF = 1, FLIP_ON = 2 };
enum { STEP_PRESENT = 0, STEP_SUBMIT = 1 };

static const char *mode_name(int m) {
    static const char *names[4] = { "off", "viewport", "spirv", "sampleloc" };
    return names[m & 3];
}
static const char *pat_name(int p) {
    static const char *names[6] = { "off", "rgss4", "halton8", "diag2", "fixed", "grid2x2" };
    return (p >= 0 && p < 6) ? names[p] : "off";
}

/* All offsets in 1/16th pixel steps, strictly in [-7, +7] so |j| <= 0.4375 < 0.5 */
static const int8_t RGSS4[4][2]   = { { -2, -6 }, {  6, -2 }, { -6,  2 }, {  2,  6 } };
static const int8_t GRID2X2[4][2] = { { -4, -4 }, {  4, -4 }, { -4,  4 }, {  4,  4 } };
static const int8_t DIAG2[2][2]   = { { -4, -4 }, {  4,  4 } };
static const int8_t HALTON8[8][2] = { {  0, -3 }, { -4,  3 }, {  4, -5 }, { -6, -1 },
                                      {  2,  5 }, { -2, -7 }, {  6,  1 }, { -7,  7 } };

static struct {
    jt_atomic mode, pattern, fixed_x, fixed_y, arm;
    jt_atomic skip, req_depth, req_dstate, w_guard, skip_alpha_test;
    jt_atomic auto_skip_upscale, auto_skip_scaled, pid_autoskipped;
    jt_atomic reach;     /* 1: the wide pass rules ("which passes show the scene") */
    jt_atomic classic;   /* the compositor's check sent this process back to the classic rules */
    jt_atomic ortho;     /* and this: nothing followed, so vertices with w == 1 may be the scene */
    int classic_epoch;   /* the settings epoch of those decisions. Guarded by lock. */
    jt_atomic res_mode, res_w, res_h;
    jt_atomic flip_y, step_on, log_every, dump;
    jt_atomic queue_us, pace_fps, queue_next, queue_feedback;
    jt_atomic queue_hits, queue_late, queue_time;
    uint32_t prime_config; /* Guarded by lock. Counts reloads that change the pacing policy. */
    uint32_t dump_hash;
    char config[512], log[512], phase_log[512], shm_path[512], autoskip_path[512];
    /* The state file for the app (see "state for the app"). Guarded by lock.
     * An empty path means none: no call is made for it. */
    char state_path[512], state_tmp[544];
    int state_code;      /* what this process last published, 0 before the first */
    uint64_t state_at;   /* CLOCK_BOOTTIME ms of that state's first publication */
    int upscaler;        /* the in-game upscaler switched the jitter off at the last reload */
    uint32_t upscaler_status; /* hash of its last status, and when that last changed */
    uint64_t upscaler_at;
    int shm_fd;
    uint32_t shm_seq;
    struct jitter_shm_state shm_buf;
    jt_atomic lock;
    uint64_t last_reload, last_log;
    int ready;
} cfg;

/* Why this process is not jittering, as published in the state file. The
 * numbers are read by the app and never change meaning. 1 to 19: this device
 * cannot run the requested mode. 20 to 39: the process has the jitter off. */
enum {
    JT_WHY_NO_BDA = 1,          /* device lacks bufferDeviceAddress */
    JT_WHY_APP_FEATURES = 2,    /* the application declared it off and its feature list is not copyable */
    JT_WHY_PROTECTED = 3,       /* protected queue requested */
    JT_WHY_LEGACY_BDA = 4,      /* legacy buffer address extension enabled */
    JT_WHY_NO_SL_1X = 5,        /* sample locations: no 1x count or no variable locations */
    JT_WHY_NO_SL_EXT = 6,       /* device lacks VK_EXT_sample_locations */
    JT_WHY_REJECTED = 7,        /* vkCreateDevice rejected the injected features */
    JT_WHY_NO_MEMORY = 8,       /* feature list allocation failed */
    JT_WHY_NO_BUFFER = 9,       /* the BDA uniform buffer could not be allocated */
    JT_WHY_NO_SL_CALL = 10,     /* vkCmdSetSampleLocationsEXT missing */
    JT_WHY_UNPREPARED = 11,     /* created unarmed, or for a mode other than the requested one */
    JT_WHY_BORN_OFF = 12,       /* created with mode=off and unarmed: no hooks, so it stays off */
    JT_WHY_SETTINGS = 20,       /* settings: mode=off */
    JT_WHY_UPSCALER = 21,       /* in-game upscaler active */
    JT_WHY_AUTOSKIP = 22,       /* the compositor's check named this process in the skip file */
    JT_STATE_ACTIVE = 100       /* this device can jitter in the requested mode */
};

static struct {
    jt_atomic frames, passes, passes_jit, draws, draws_jit, draws_skipped_fs, draws_skipped_dstate, draws_skipped_alpha;
    jt_atomic shaders_seen, shaders_patched, pipelines, pipes_static_vp, pipes_sl;
    jt_atomic lost[8], unpatched; /* lost: one for each enum rule */
    jt_atomic asked;              /* pipelines refused once, to get the shader behind a fingerprint */
} counts;

static void phase_of_q16(long frame_idx, int pat, int *ix_out, int *iy_out, int *pid_out, uint32_t *period_out) {
    int ix = 0, iy = 0, pid = 0;
    uint32_t period = 1;
    if (pat == PAT_RGSS4) {
        period = 4; pid = (int)((unsigned long)frame_idx & 3u);
        ix = RGSS4[pid][0]; iy = RGSS4[pid][1];
    } else if (pat == PAT_HALTON8) {
        period = 8; pid = (int)((unsigned long)frame_idx & 7u);
        ix = HALTON8[pid][0]; iy = HALTON8[pid][1];
    } else if (pat == PAT_DIAG2) {
        period = 2; pid = (int)((unsigned long)frame_idx & 1u);
        ix = DIAG2[pid][0]; iy = DIAG2[pid][1];
    } else if (pat == PAT_GRID2X2) {
        period = 4; pid = (int)((unsigned long)frame_idx & 3u);
        ix = GRID2X2[pid][0]; iy = GRID2X2[pid][1];
    } else if (pat == PAT_FIXED) {
        period = 1; pid = 0;
        ix = (int)at_get(&cfg.fixed_x);
        iy = (int)at_get(&cfg.fixed_y);
        if (ix < -7) ix = -7;
        if (ix > 7) ix = 7;
        if (iy < -7) iy = -7;
        if (iy > 7) iy = 7;
    }
    if (ix_out) *ix_out = ix;
    if (iy_out) *iy_out = iy;
    if (pid_out) *pid_out = pid;
    if (period_out) *period_out = period;
}

static void jlog(const char *fmt, ...) {
    char line[1024];
    int head = 0;
    const char *p = "jitter-trial[";
    while (*p) line[head++] = *p++;
    char digits[24]; int nd = 0;
    unsigned long id = proc_id();
    do { digits[nd++] = (char)('0' + id % 10); id /= 10; } while (id && nd < 20);
    while (nd) line[head++] = digits[--nd];
    line[head++] = ']'; line[head++] = ':'; line[head++] = ' ';
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line + head, sizeof(line) - (size_t)head - 2, fmt, ap);
    va_end(ap);
    if (n < 0) n = 0;
    if (n > (int)sizeof(line) - head - 2) n = (int)sizeof(line) - head - 2;
    n += head;
    line[n++] = '\n';
    line[n] = 0;
    append_log(cfg.log, line, n);
}

static int jt_snprintf(char *buf, size_t cap, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, cap, fmt, ap);
    va_end(ap);
    return n;
}

static void log_phase_entry(long frame, int pid, float jx, float jy, int mode, int applied_passes, int applied_draws) {
    if (!cfg.phase_log[0]) return;
    char line[160];
    int n = jt_snprintf(line, sizeof(line), "%ld %d %.6f %.6f %s %d %d\n",
                        frame, pid, (double)jx, (double)jy, mode_name(mode), applied_passes, applied_draws);
    if (n > 0) append_log(cfg.phase_log, line, n < (int)sizeof(line) ? n : (int)sizeof(line) - 1);
}

/* ---------------------------------------------------------------- config parsing */

static int word_is(const char *s, int len, const char *word) {
    int wl = (int)strlen(word);
    return len == wl && !strncmp(s, word, (size_t)wl);
}

static int parse_int(const char *s, int len, int *out) {
    int i = 0, neg = 0, v = 0, digits = 0;
    if (i < len && s[i] == '-') { neg = 1; i++; }
    else if (i < len && s[i] == '+') i++;
    for (; i < len && s[i] >= '0' && s[i] <= '9'; i++) {
        int digit = s[i] - '0';
        if (v > (INT32_MAX - digit) / 10) return 0;
        v = v * 10 + digit;
        digits++;
    }
    if (!digits || i != len) return 0;
    *out = neg ? -v : v;
    return 1;
}

static int parse_mode(const char *s, int len) {
    if (word_is(s, len, "off")) return MODE_OFF;
    if (word_is(s, len, "viewport")) return MODE_VIEWPORT;
    if (word_is(s, len, "spirv")) return MODE_SPIRV;
    if (word_is(s, len, "sampleloc")) return MODE_SAMPLELOC;
    return -1;
}

static int parse_pat(const char *s, int len) {
    if (word_is(s, len, "off")) return PAT_OFF;
    if (word_is(s, len, "rgss4")) return PAT_RGSS4;
    if (word_is(s, len, "halton8")) return PAT_HALTON8;
    if (word_is(s, len, "diag2")) return PAT_DIAG2;
    if (word_is(s, len, "grid2x2")) return PAT_GRID2X2;
    if (word_is(s, len, "fixed")) return PAT_FIXED;
    return -1;
}

static int parse_skip(const char *s, int len) {
    int mask = 0, i = 0;
    while (i < len) {
        int j = i;
        while (j < len && s[j] != ',' && s[j] != ' ') j++;
        if (word_is(s + i, j - i, "swapchain")) mask |= SKIP_SWAPCHAIN;
        else if (word_is(s + i, j - i, "ldr")) mask |= SKIP_LDR;
        else if (word_is(s + i, j - i, "depthonly")) mask |= SKIP_DEPTHONLY;
        else if (word_is(s + i, j - i, "fullscreen")) mask |= SKIP_FULLSCREEN;
        else if (word_is(s + i, j - i, "small")) mask |= SKIP_SMALL;
        i = j + 1;
    }
    return mask;
}

static void parse_res(const char *s, int len, int *rmode, int *rw, int *rh) {
    if (word_is(s, len, "auto")) { *rmode = RES_AUTO; return; }
    if (word_is(s, len, "any"))  { *rmode = RES_ANY;  return; }
    int x = -1;
    for (int i = 0; i < len; i++) if (s[i] == 'x' || s[i] == 'X') { x = i; break; }
    int w = 0, h = 0;
    if (x > 0 && parse_int(s, x, &w) && parse_int(s + x + 1, len - x - 1, &h) && w > 0 && h > 0) {
        *rmode = RES_EXACT; *rw = w; *rh = h;
    }
}

static void copy_env(char *dst, int cap, const char *name) {
    const char *v = getenv(name);
    int n = v ? (int)strlen(v) : 0;
    if (n >= cap) n = cap - 1;
    if (n) memcpy(dst, v, (size_t)n);
    dst[n] = 0;
}

static int atoi_simple(const char *s) { int v = 0; return (s && parse_int(s, (int)strlen(s), &v)) ? v : 0; }

/* DroidDeck's in-game upscaler. The variable only says that its layer is loaded: a
 * game may never call it. That layer writes its status once, with an empty render
 * size, when the game starts, and four times a second while the game calls it. So a
 * status that changes says that it is in use, for ten seconds. No file yet means that
 * nothing has called it. Only without a name for the file does the variable alone count.
 * DROIDDECK_UPSCALE_MODE is the player's choice and no sign: "auto" stays there for a
 * game in which nothing can be replaced. Called with cfg.lock held. */
#define UPSCALER_HOLD_MS 10000u

static int upscaler_in_use(void) {
    const char *u = getenv("DROIDDECK_UPSCALE");
    if (!u || !u[0] || !strcmp(u, "0") || !strcmp(u, "off")) return 0;
    const char *path = getenv("DROIDDECK_UPSCALE_STATUS_FILE");
    if (!path || !path[0]) return 1;
    static const char none[] = "render=0x0\n";
    char text[1024];
    int n = read_small_file(path, text, sizeof(text)), idle = 0, m = 0;
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; i++) {
        h = (h ^ (uint8_t)text[i]) * 16777619u;
        m = text[i] == none[m] ? m + 1 : text[i] == none[0];
        if (!none[m]) { idle = 1; m = 0; }
    }
    if (n > 0) {
        /* The first status read may be left over from another game. */
        if (idle) cfg.upscaler_at = 0;
        else if (cfg.upscaler_status && h != cfg.upscaler_status) cfg.upscaler_at = now_ms();
        cfg.upscaler_status = h ? h : 1;
    }
    return cfg.upscaler_at && now_ms() - cfg.upscaler_at < UPSCALER_HOLD_MS;
}

/* An unversioned config accepts only legacy decisions. A delayed verdict from
 * the previous detector run must not pause a newly armed one for the same PID. */
static int file_names_my_pid(const char *path, int epoch, const char *word) {
    if (!epoch || !path || !path[0]) return 0;
    char text[1024];
    int n = read_small_file(path, text, sizeof(text));
    if (n <= 0) return 0;
    unsigned long me = proc_id();
    char tagged[64];
    if (epoch > 0) jt_snprintf(tagged, sizeof(tagged), "%s=%lu@%d", word, me, epoch);
    int i = 0;
    while (i < n) {
        int j = i;
        while (j < n && text[j] != '\n' && text[j] != '\r') j++;
        int k = i;
        while (k < j && text[k] != '=') k++;
        if (epoch > 0) {
            if (word_is(text + i, j - i, tagged)) return 1;
        } else if (k < j && word_is(text + i, k - i, word)) {
            int p = 0;
            if (parse_int(text + k + 1, j - k - 1, &p) && (unsigned long)p == me) return 1;
        }
        i = j + 1;
    }
    return 0;
}

static void reload(int first) {
    int mode = MODE_VIEWPORT, pat = PAT_RGSS4, fx = 4, fy = -4, arm = 0;
    int skip = SKIP_SWAPCHAIN | SKIP_LDR | SKIP_FULLSCREEN | SKIP_SMALL;
    int req_depth = 1, req_dstate = 1, w_guard = 1, skip_alpha = 0;
    int auto_up = 1, auto_sc = 1, taa_epoch = -1;
    int queue_us = 0, pace_fps = 0, queue_next = 0, feedback = 0;
    int rmode = RES_AUTO, rw = 0, rh = 0, flip_y = FLIP_AUTO, step_on = STEP_PRESENT, every = 5;
    int reach = -1; /* unset: wide, unless the settings choose passes by hand */
    const char *e; int tmp;
    if ((e = getenv("JITTER_TRIAL_MODE")) && (tmp = parse_mode(e, (int)strlen(e))) >= 0) mode = tmp;
    if ((e = getenv("JITTER_TRIAL_PATTERN")) && (tmp = parse_pat(e, (int)strlen(e))) >= 0) pat = tmp;
    if ((e = getenv("JITTER_TRIAL_ARM")) && parse_int(e, (int)strlen(e), &tmp)) arm = tmp != 0;
    if ((e = getenv("JITTER_TRIAL_FIXED_X")) && parse_int(e, (int)strlen(e), &tmp)) fx = tmp;
    if ((e = getenv("JITTER_TRIAL_FIXED_Y")) && parse_int(e, (int)strlen(e), &tmp)) fy = tmp;
    int by_hand = 0;
    if ((e = getenv("JITTER_TRIAL_REACH"))) reach = !strcmp(e, "ortho") ? 2 : strcmp(e, "classic") != 0;
    if ((e = getenv("JITTER_TRIAL_SKIP"))) { skip = parse_skip(e, (int)strlen(e)); by_hand = 1; }
    if ((e = getenv("JITTER_TRIAL_REQ_DEPTH")) && parse_int(e, (int)strlen(e), &tmp)) req_depth = tmp != 0;
    if ((e = getenv("JITTER_TRIAL_REQ_DSTATE")) && parse_int(e, (int)strlen(e), &tmp)) req_dstate = tmp != 0;
    if ((e = getenv("JITTER_TRIAL_W_GUARD")) && parse_int(e, (int)strlen(e), &tmp)) w_guard = tmp != 0;
    if ((e = getenv("JITTER_TRIAL_SKIP_ALPHA_TEST")) && parse_int(e, (int)strlen(e), &tmp)) skip_alpha = tmp != 0;
    if ((e = getenv("JITTER_TRIAL_RES"))) { parse_res(e, (int)strlen(e), &rmode, &rw, &rh); by_hand |= rmode != RES_AUTO; }
    if ((e = getenv("JITTER_TRIAL_FLIP_Y"))) {
        if (!strcmp(e, "0")) flip_y = FLIP_OFF;
        else if (!strcmp(e, "1")) flip_y = FLIP_ON;
        else flip_y = FLIP_AUTO;
    }
    if ((e = getenv("JITTER_TRIAL_STEP_ON")) && !strcmp(e, "submit")) step_on = STEP_SUBMIT;
    if ((e = getenv("JITTER_TRIAL_LOG_EVERY")) && parse_int(e, (int)strlen(e), &tmp) && tmp >= 0) every = tmp;

    uint32_t dump_hash = cfg.dump_hash;
    if (cfg.config[0]) {
        char text[1024];
        int n = read_small_file(cfg.config, text, sizeof(text));
        int i = 0;
        while (n > 0 && i < n) {
            int j = i;
            while (j < n && text[j] != '\n' && text[j] != '\r') j++;
            int k = i;
            while (k < j && text[k] != '=') k++;
            if (k < j) {
                const char *key = text + i, *val = text + k + 1;
                int kl = k - i, vl = j - k - 1;
                while (vl && (val[vl - 1] == ' ' || val[vl - 1] == '\t')) vl--;
                if (word_is(key, kl, "mode") && (tmp = parse_mode(val, vl)) >= 0) mode = tmp;
                else if (word_is(key, kl, "pattern") && (tmp = parse_pat(val, vl)) >= 0) pat = tmp;
                else if (word_is(key, kl, "arm") && parse_int(val, vl, &tmp)) arm = tmp != 0;
                else if (word_is(key, kl, "queue_us") && parse_int(val, vl, &tmp))
                    queue_us = tmp > 0 && tmp <= 25000 ? tmp : 0;
                else if (word_is(key, kl, "queue_feedback"))
                    feedback = word_is(val, vl, "1");
                else if (word_is(key, kl, "queue_next"))
                    queue_next = word_is(val, vl, "2");
                else if (word_is(key, kl, "pace_fps") && parse_int(val, vl, &tmp))
                    pace_fps = tmp >= 30 && tmp <= 120 ? tmp : 0;
                else if (word_is(key, kl, "fixed_x") && parse_int(val, vl, &tmp)) fx = tmp;
                else if (word_is(key, kl, "fixed_y") && parse_int(val, vl, &tmp)) fy = tmp;
                else if (word_is(key, kl, "skip")) { skip = parse_skip(val, vl); by_hand = 1; }
                else if (word_is(key, kl, "reach")) reach = word_is(val, vl, "ortho") ? 2 : !word_is(val, vl, "classic");
                else if (word_is(key, kl, "require_depth") && parse_int(val, vl, &tmp)) req_depth = tmp != 0;
                else if (word_is(key, kl, "require_depth_state") && parse_int(val, vl, &tmp)) req_dstate = tmp != 0;
                else if (word_is(key, kl, "w_guard") && parse_int(val, vl, &tmp)) w_guard = tmp != 0;
                else if (word_is(key, kl, "skip_alpha_test") && parse_int(val, vl, &tmp)) skip_alpha = tmp != 0;
                else if (word_is(key, kl, "taa_epoch"))
                    taa_epoch = parse_int(val, vl, &tmp) && tmp > 0 ? tmp : 0;
                else if (word_is(key, kl, "auto_skip_upscale") && parse_int(val, vl, &tmp)) auto_up = tmp != 0;
                else if (word_is(key, kl, "auto_skip_scaled") && parse_int(val, vl, &tmp)) auto_sc = tmp != 0;
                else if (word_is(key, kl, "match_res")) { parse_res(val, vl, &rmode, &rw, &rh); by_hand |= rmode != RES_AUTO; }
                else if (word_is(key, kl, "flip_y")) {
                    if (word_is(val, vl, "0")) flip_y = FLIP_OFF;
                    else if (word_is(val, vl, "1")) flip_y = FLIP_ON;
                    else flip_y = FLIP_AUTO;
                } else if (word_is(key, kl, "step_on")) {
                    step_on = word_is(val, vl, "submit") ? STEP_SUBMIT : STEP_PRESENT;
                } else if (word_is(key, kl, "log_every") && parse_int(val, vl, &tmp) && tmp >= 0) every = tmp;
                else if (word_is(key, kl, "dump")) {
                    uint32_t h = 2166136261u;
                    for (int q = 0; q < vl; q++) h = (h ^ (uint8_t)val[q]) * 16777619u;
                    dump_hash = h;
                }
            }
            i = j + 1;
        }
    }
    int upscaler = auto_up && upscaler_in_use();
    if (upscaler != cfg.upscaler)
        jlog(upscaler ? "auto-skip: in-game upscaler in use; jitter disabled" : "in-game upscaler no longer in use");
    cfg.upscaler = upscaler;
    if (cfg.upscaler) {
        mode = MODE_OFF;
        arm = 0;
    }
    if (reach < 0) reach = !by_hand;
    /* One step before "no jitter": a picture that did not follow the shift
     * under the wide rules goes back to the classic ones and is checked
     * again. The file names one process, so the decision is kept here. */
    if (cfg.classic_epoch != taa_epoch || pat != PAT_RGSS4) { at_set(&cfg.classic, 0); at_set(&cfg.ortho, 0); }
    if (reach == 2) at_set(&cfg.ortho, 1); /* by hand */
    if (reach && pat == PAT_RGSS4 && !at_get(&cfg.classic) && !at_get(&cfg.ortho) &&
        file_names_my_pid(cfg.autoskip_path, taa_epoch, "ortho_pid")) {
        at_set(&cfg.ortho, 1);
        jlog("nothing in the picture followed the shift: moving vertices with w == 1 as well for pid %lu", proc_id());
    }
    if (reach && pat == PAT_RGSS4 && !at_get(&cfg.classic) &&
        file_names_my_pid(cfg.autoskip_path, taa_epoch, "classic_pid")) {
        at_set(&cfg.classic, 1);
        jlog("the picture did not follow the shift under the wide pass rules: classic rules for pid %lu", proc_id());
    }
    cfg.classic_epoch = taa_epoch;
    at_set(&cfg.reach, reach);
    if (pat == PAT_RGSS4 && file_names_my_pid(cfg.autoskip_path, taa_epoch, "skip_pid")) {
        if (!at_get(&cfg.pid_autoskipped)) {
            at_set(&cfg.pid_autoskipped, 1);
            jlog("auto-skip: compositor detected native TAA / low shift gain for pid %lu; jitter disabled", proc_id());
        }
        mode = MODE_OFF;
    } else if (at_get(&cfg.pid_autoskipped)) {
        at_set(&cfg.pid_autoskipped, 0);
    }

    int old_mode = (int)at_get(&cfg.mode), old_pat = (int)at_get(&cfg.pattern);
    at_set(&cfg.mode, mode); at_set(&cfg.pattern, pat); at_set(&cfg.arm, arm);
    at_set(&cfg.fixed_x, fx); at_set(&cfg.fixed_y, fy);
    at_set(&cfg.skip, skip); at_set(&cfg.req_depth, req_depth);
    at_set(&cfg.req_dstate, req_dstate); at_set(&cfg.w_guard, w_guard);
    at_set(&cfg.skip_alpha_test, skip_alpha);
    at_set(&cfg.auto_skip_upscale, auto_up); at_set(&cfg.auto_skip_scaled, auto_sc);
    /* A changed pacing policy asks for a fresh drain on the next deferred
     * present. Rereading an unchanged file does not. */
    if (at_get(&cfg.queue_next) != queue_next || at_get(&cfg.pace_fps) != pace_fps ||
        at_get(&cfg.queue_us) != queue_us || old_mode != mode || old_pat != pat ||
        at_get(&cfg.step_on) != step_on) ++cfg.prime_config;
    at_set(&cfg.queue_feedback, feedback && !queue_next && pace_fps == 40 && queue_us == 25000 &&
           mode == MODE_SPIRV && pat == PAT_RGSS4 && step_on == STEP_PRESENT);
    at_set(&cfg.queue_next, queue_next);
    at_set(&cfg.queue_us, queue_us); at_set(&cfg.pace_fps, pace_fps);
    at_set(&cfg.res_mode, rmode); at_set(&cfg.res_w, rw); at_set(&cfg.res_h, rh);
    at_set(&cfg.flip_y, flip_y); at_set(&cfg.step_on, step_on); at_set(&cfg.log_every, every);
    if (!first && dump_hash != cfg.dump_hash && at_get(&cfg.dump) == 0) at_set(&cfg.dump, 1);
    else if (first && getenv("JITTER_TRIAL_DUMP") && atoi_simple(getenv("JITTER_TRIAL_DUMP"))) at_set(&cfg.dump, 2);
    cfg.dump_hash = dump_hash;
    if (first || mode != old_mode || pat != old_pat)
        jlog("%s mode=%s pattern=%s reach=%s skip=0x%x req_depth=%d req_dstate=%d w_guard=%d skip_alpha=%d step_on=%s",
             first ? "settings:" : "settings changed:", mode_name(mode), pat_name(pat), reach == 2 ? "ortho" : reach ? "wide" : "classic",
             skip, req_depth, req_dstate, w_guard, skip_alpha, step_on == STEP_SUBMIT ? "submit" : "present");
}

static void settings_init(void) {
    lock_take(&cfg.lock);
    if (!cfg.ready) {
        copy_env(cfg.config, sizeof(cfg.config), "JITTER_TRIAL_CONFIG");
        copy_env(cfg.log, sizeof(cfg.log), "JITTER_TRIAL_LOG");
        copy_env(cfg.phase_log, sizeof(cfg.phase_log), "JITTER_TRIAL_PHASE_LOG");
        copy_env(cfg.shm_path, sizeof(cfg.shm_path), "JITTER_TRIAL_SHM");
        copy_env(cfg.autoskip_path, sizeof(cfg.autoskip_path), "JITTER_TRIAL_AUTOSKIP");
        if (!cfg.autoskip_path[0] && cfg.shm_path[0]) {
            /* Default auto-skip.state beside jitter-state.bin */
            size_t sl = strlen(cfg.shm_path);
            while (sl > 0 && cfg.shm_path[sl - 1] != '/' && cfg.shm_path[sl - 1] != '\\') sl--;
            if (sl > 0 && sl + 16 < sizeof(cfg.autoskip_path)) {
                memcpy(cfg.autoskip_path, cfg.shm_path, sl);
                memcpy(cfg.autoskip_path + sl, "auto-skip.state", 16);
            }
        }
#ifndef _WIN32
        if (cfg.shm_path[0]) {
            /* layer.state beside jitter-state.bin, and this process's own temporary name. */
            size_t sl = strlen(cfg.shm_path);
            while (sl > 0 && cfg.shm_path[sl - 1] != '/') sl--;
            if (sl > 0 && sl + 12 < sizeof(cfg.state_path)) {
                memcpy(cfg.state_path, cfg.shm_path, sl);
                memcpy(cfg.state_path + sl, "layer.state", 12);
                jt_snprintf(cfg.state_tmp, sizeof(cfg.state_tmp), "%s.%lu.tmp", cfg.state_path, proc_id());
            }
        }
#endif
        cfg.shm_fd = -1;
        reload(1);
        cfg.last_reload = cfg.last_log = now_ms();
        cfg.ready = 1;
    }
    lock_give(&cfg.lock);
}

/* ---------------------------------------------------------------- handle maps */

#define TOMB (~(uint64_t)0)
struct map { jt_atomic lock; uint64_t *keys, *vals; uint32_t cap, used, live; };

static uint32_t hash64(uint64_t k) {
    k ^= k >> 33; k *= 0xff51afd7ed558ccdull; k ^= k >> 33; k *= 0xc4ceb9fe1a85ec53ull; k ^= k >> 33;
    return (uint32_t)k;
}

/* Rehash a tombstone-heavy table in place of growing it. Transient
 * descriptor/image views and command pools can churn for a whole game. */
static int map_grow(struct map *m) {
    uint32_t cap = m->cap ? m->cap : 256;
    if (m->live >= cap / 2) {
        if (cap > UINT32_MAX / 2) return 0;
        cap *= 2;
    }
    uint64_t *keys = (uint64_t *)calloc(cap, sizeof(uint64_t)), *vals = (uint64_t *)calloc(cap, sizeof(uint64_t));
    if (!keys || !vals) { free(keys); free(vals); return 0; }
    uint32_t used = 0;
    for (uint32_t i = 0; i < m->cap; i++) {
        uint64_t k = m->keys[i];
        if (!k || k == TOMB) continue;
        uint32_t s = hash64(k) & (cap - 1);
        while (keys[s]) s = (s + 1) & (cap - 1);
        keys[s] = k; vals[s] = m->vals[i]; used++;
    }
    free(m->keys); free(m->vals);
    m->keys = keys; m->vals = vals; m->cap = cap; m->used = m->live = used;
    return 1;
}

static int map_put(struct map *m, uint64_t k, uint64_t v) {
    if (!k || k == TOMB) return 0;
    lock_take(&m->lock);
    if (m->used >= m->cap / 2 && !map_grow(m)) {
        lock_give(&m->lock);
        return 0;
    }
    uint32_t s = hash64(k) & (m->cap - 1), tomb = UINT32_MAX;
    for (;;) {
        uint64_t c = m->keys[s];
        if (c == k) { m->vals[s] = v; break; }
        if (c == TOMB && tomb == UINT32_MAX) tomb = s;
        if (!c) {
            if (tomb != UINT32_MAX) s = tomb; else m->used++;
            m->keys[s] = k; m->vals[s] = v; m->live++;
            break;
        }
        s = (s + 1) & (m->cap - 1);
    }
    lock_give(&m->lock);
    return 1;
}

static int map_get(struct map *m, uint64_t k, uint64_t *v) {
    int found = 0;
    if (!k || k == TOMB) return 0;
    lock_take(&m->lock);
    if (m->cap) {
        uint32_t s = hash64(k) & (m->cap - 1);
        for (uint32_t n = 0; n < m->cap; n++) {
            uint64_t c = m->keys[s];
            if (!c) break;
            if (c == k) { *v = m->vals[s]; found = 1; break; }
            s = (s + 1) & (m->cap - 1);
        }
    }
    lock_give(&m->lock);
    return found;
}

static void map_del(struct map *m, uint64_t k) {
    if (!k || k == TOMB) return;
    lock_take(&m->lock);
    if (m->cap) {
        uint32_t s = hash64(k) & (m->cap - 1);
        for (uint32_t n = 0; n < m->cap; n++) {
            uint64_t c = m->keys[s];
            if (!c) break;
            if (c == k) { m->keys[s] = TOMB; m->live--; break; }
            s = (s + 1) & (m->cap - 1);
        }
    }
    lock_give(&m->lock);
}

static void map_del_value(struct map *m, uint64_t v) {
    lock_take(&m->lock);
    for (uint32_t i = 0; i < m->cap; i++)
        if (m->keys[i] && m->keys[i] != TOMB && m->vals[i] == v) {
            m->keys[i] = TOMB;
            m->live--;
        }
    lock_give(&m->lock);
}

static void map_free_ptrs(struct map *m) {
    for (uint32_t i = 0; i < m->cap; i++)
        if (m->keys[i] && m->keys[i] != TOMB && m->vals[i]) free((void *)(uintptr_t)m->vals[i]);
    free(m->keys); free(m->vals);
    m->keys = m->vals = NULL; m->cap = m->used = m->live = 0;
}

static void map_free(struct map *m) {
    free(m->keys); free(m->vals);
    m->keys = m->vals = NULL; m->cap = m->used = m->live = 0;
}

#define H(x) ((uint64_t)(uintptr_t)(x))

/* ---------------------------------------------------------------- tracked objects */

/* A recording copies only the scalar fields. The pipeline map owns a
 * single allocation with exactly static_vp_count VkViewports after the
 * header. The common dynamic case needs no viewport storage at all. */
struct pipe_info {
    uint8_t patched : 1, alpha_test : 1;
    uint8_t sampled;
    uint8_t dynamic_vp, dynamic_vp_count;
    uint8_t depth_test, depth_write;
    uint8_t has_dyn_depth_test, has_dyn_depth_write;
    uint32_t static_vp_count;
};

static const VkViewport *stored_viewports(const struct pipe_info *info) {
    return (const VkViewport *)(info + 1);
}

/* A recording may be discarded, replayed or submitted after another frame.
 * Keep the exact phase and its provenance with the commands that use it. */
struct phase {
    int mode, pattern, ix, iy, pid, flip_known;
    uint32_t period, flags, w, h;
};

/* Solid draws (depth test and depth write on, so a scene and not a screen
 * effect or a 2D page) by the size of the target they went to, with the
 * largest viewport they used. */
struct scene_vote { uint32_t w, h, vw, vh, draws; };
#define SCENE_VOTES 4

/* Why a pass gets no jitter. The names are for the log. */
enum rule { RULE_NONE, RULE_OFF, RULE_UNTRACKED, RULE_SWAPCHAIN, RULE_DEPTHONLY, RULE_LDR, RULE_NO_DEPTH, RULE_SIZE, RULES };
static const char *const rule_name[RULES] = { "", "off", "untracked_attachment", "swapchain", "depthonly", "ldr", "no_depth", "size" };

struct rendered {
    struct phase phase;
    int mixed;
    int wide;               /* some of these draws only the wide rules accept */
    uint32_t passes_jit, draws_jit;
    uint32_t passes, draws, skip_fs, skip_depth, skip_alpha;
    uint32_t flat_draws;    /* draws without a depth attachment at the output's size */
    uint32_t unpatched;     /* draws of accepted passes whose shader could not be patched */
    uint32_t lost[RULES];   /* draws of refused passes, by the rule */
    struct scene_vote votes[SCENE_VOTES];
};

enum viewport_command { VP_RANGE, VP_COUNT, VP_COUNT_EXT };

struct cb_state {
    int bda_valid;
    float bda_value[3];
    int in_pass;
    int pass_eligible;
    int pass_is_secondary;
    int pass_counted;
    uint32_t inherited_draws;
    int pass_rule, pass_wide, pass_flat, pass_ortho, votes_here;
    uint32_t pass_w, pass_h;
    struct scene_vote solid; /* this pass's own, credited when it ends */
    uint32_t solid_small; /* no viewport of the solid draws is large enough for a scene */
    int solid_vp_old;
    struct phase current;
    struct rendered recorded;

    int has_pipe;
    struct pipe_info pipe;
    int dyn_depth_test;
    int dyn_depth_write;
    int dyn_depth_test_set;
    int dyn_depth_write_set;

    uint32_t orig_vp_count;
    uint32_t orig_vp_mask;
    enum viewport_command vp_command;
    VkViewport orig_vps[MAX_VPS];
    int vp_jittered, vp_checked, infer_vp;

    float jx, jy;
    VkCommandPool pool; /* immutable while other pools are being recorded */
};

typedef void *dkey;
static dkey key_of(const void *object) { return *(dkey *)object; }

/* A dispatchable handle is externally synchronized at destruction. A
 * matching caller can use its immutable slot without taking a process-wide
 * lock. Never dereference another handle's value on a miss. Writers hold
 * the owning table lock and never evict a live key. */
struct dispatch_slot { void *volatile key; void *value; };
static void *dispatch_key(struct dispatch_slot *slot) {
#if defined(_WIN32)
    return InterlockedCompareExchangePointer(&slot->key, NULL, NULL);
#else
    return __atomic_load_n(&slot->key, __ATOMIC_ACQUIRE);
#endif
}
static void set_dispatch(struct dispatch_slot *slot, void *key, void *value) {
    if (key) slot->value = value;
#if defined(_WIN32)
    InterlockedExchangePointer(&slot->key, key);
#else
    __atomic_store_n(&slot->key, key, __ATOMIC_RELEASE);
#endif
    if (!key) slot->value = NULL;
}
#define CB_CACHE_BUCKETS 128

struct inst {
    dkey key;
    VkInstance handle;
    uint32_t api;
    PFN_vkGetInstanceProcAddr gipa;
    PFN_vkDestroyInstance destroy;
    PFN_vkGetPhysicalDeviceFeatures2 features2;
    PFN_vkGetPhysicalDeviceProperties props;
    PFN_vkGetPhysicalDeviceProperties2 props2;
    PFN_vkGetPhysicalDeviceMemoryProperties mem_props;
    PFN_vkEnumerateDeviceExtensionProperties dev_exts;
};

struct dev {
    dkey key;
    VkDevice handle;
    int active_mode;     /* actual initialized mode (may downgrade to MODE_OFF if unsupported) */
    int armed;           /* 1 if initialized with live mode switching enabled */
    int why, why_mode;   /* JT_WHY_* and the mode it was found for, which this device cannot run; 0 when there is none */
    int has_bda;
    int has_sampleloc_1x;
    float vp_min, vp_max;
    VkPipelineStageFlags bda_stages;
    VkBuffer bda_buf;
    VkDeviceMemory bda_mem;
    VkDeviceAddress bda_addr;

    jt_atomic frame_seq;
    jt_atomic swap_w, swap_h;
    jt_atomic inferred_flip_y;  /* 0 unknown, 1 normal (h>0), 2 flipped (h<0) */
    jt_atomic latched_flip_y;   /* latched at frame boundary so flip_y never changes mid-frame! */
    jt_atomic flip_kept;        /* the latched direction was seen again in this frame */
    /* What the last frames showed, for the wide rules. Written at the frame
     * boundary, so that every pass of one frame gets the same shift. */
    jt_atomic scene_w, scene_h, view_w, view_h, flat;
    int scene_other, flat_run, wide_used; /* guarded by submit_lock */
    jt_atomic submit_lock, pace_last_ns;
#ifndef _WIN32
    /* Guarded by cfg.lock. A pending receipt belongs to one live swapchain. */
    struct jitter_queue_ack next_ack;
    VkQueue next_queue;
    VkSwapchainKHR next_sc;
    VkSwapchainKHR tagged_sc; /* cfg.lock */
    uint64_t tagged_owner; /* full process-local generation, never truncated to the wire epoch */
    jt_atomic tagged_ack;
    long next_fps, next_budget;
    /* Queue drain state, also guarded by cfg.lock. prime_sc is the
     * swapchain of the last present that passed jt_prime_step's envelope
     * check; destroying that swapchain clears it, so a recreated chain
     * that reuses the handle still counts as a new chain. */
    uint32_t prime_config;
    VkSwapchainKHR prime_sc;
    uint64_t prime_last, prime_started;
    unsigned prime_stable, prime_remaining;
#endif
    struct rendered submitted;

    PFN_vkGetDeviceProcAddr gdpa;
    PFN_vkDestroyDevice destroy;
    PFN_vkCreateImage create_img;
    PFN_vkCreateImageView create_view;
    PFN_vkDestroyImageView destroy_view;
    PFN_vkCreateSwapchainKHR create_sc;
    PFN_vkGetSwapchainImagesKHR get_sc_images;
    PFN_vkDestroySwapchainKHR destroy_sc;
    PFN_vkCreateFramebuffer create_fb;
    PFN_vkDestroyFramebuffer destroy_fb;
    PFN_vkCreateRenderPass create_rp;
    PFN_vkCreateRenderPass2 create_rp2, create_rp2_khr;
    PFN_vkDestroyRenderPass destroy_rp;
    PFN_vkCreateShaderModule create_sm;
    PFN_vkDestroyShaderModule destroy_sm;
    PFN_vkCreateGraphicsPipelines create_gp;
    PFN_vkDestroyPipeline destroy_pipe;
    PFN_vkAllocateCommandBuffers alloc_cbs;
    PFN_vkBeginCommandBuffer begin_cb;
    PFN_vkFreeCommandBuffers free_cbs;
    PFN_vkDestroyCommandPool destroy_pool;
    PFN_vkCmdBeginRendering begin_rendering, begin_rendering_khr;
    PFN_vkCmdEndRendering end_rendering, end_rendering_khr;
    PFN_vkCmdExecuteCommands execute;
    PFN_vkCmdBeginRenderPass begin_rp;
    PFN_vkCmdBeginRenderPass2 begin_rp2, begin_rp2_khr;
    PFN_vkCmdEndRenderPass end_rp;
    PFN_vkCmdEndRenderPass2 end_rp2, end_rp2_khr;
    PFN_vkCmdBindPipeline bind_pipe;
#ifdef VK_EXT_shader_object
    PFN_vkCmdBindShadersEXT bind_shaders;
#endif
    PFN_vkCmdSetViewport set_vp;
    PFN_vkCmdSetViewportWithCount set_vp_cnt, set_vp_cnt_ext;
    PFN_vkCmdSetDepthTestEnable set_depth_test, set_depth_test_ext;
    PFN_vkCmdSetDepthWriteEnable set_depth_write, set_depth_write_ext;
    PFN_vkCmdSetSampleLocationsEXT set_sl;
    PFN_vkCmdUpdateBuffer update_buf;
    PFN_vkCmdPipelineBarrier barrier;
    PFN_vkCmdDraw draw;
    PFN_vkCmdDrawIndexed draw_idx;
    PFN_vkCmdDrawIndirect draw_ind;
    PFN_vkCmdDrawIndexedIndirect draw_idx_ind;
    PFN_vkCmdDrawIndirectCount draw_ind_cnt, draw_ind_cnt_khr;
    PFN_vkCmdDrawIndexedIndirectCount draw_idx_ind_cnt, draw_idx_ind_cnt_khr;
    PFN_vkQueueSubmit queue_submit;
    PFN_vkQueueSubmit2 queue_submit2, queue_submit2_khr;
    PFN_vkQueuePresentKHR present;
    /* Internal BDA lifecycle */
    PFN_vkCreateBuffer create_buf;
    PFN_vkDestroyBuffer destroy_buf;
    PFN_vkGetBufferMemoryRequirements buf_mem_req;
    PFN_vkAllocateMemory alloc_mem;
    PFN_vkFreeMemory free_mem;
    PFN_vkBindBufferMemory bind_buf_mem;
    PFN_vkGetBufferDeviceAddress get_bda, get_bda_khr;

    struct map views;    /* image view -> format << 8 | swapchain_bit */
    struct map images;   /* swapchain image -> swapchain */
    struct map fbs;      /* framebuffer -> (swapchain_bit | imageless_bit | 4) | (w << 16) | (h << 40) */
    struct map rps;      /* render pass -> colours | all_ldr << 8 | has_depth << 9 | first_fmt << 32 */
    struct map variants;     /* unmodified app module -> optional jitter shader */
    struct map frag_discard; /* fragment module -> refcount (present iff fragment shader has discard) */
    jt_atomic variant_lock;
    struct map pipes;          /* pipeline -> struct pipe_info * */
    struct map unpatched_libs; /* patched PRE_RASTERIZATION GPL lib -> companion unpatched VkPipeline */
    struct map cbs;      /* command buffer -> struct cb_state * */
    struct dispatch_slot recording[CB_CACHE_BUCKETS][2];
};

static jt_atomic table_lock;
static struct inst instances[MAX_INSTANCES];
static struct dispatch_slot devices[MAX_DEVICES];

static void set_device_slot(int i, struct dev *d) {
    set_dispatch(&devices[i], d ? d->key : NULL, d);
}

static struct inst *inst_of(const void *object) {
    dkey k = key_of(object);
    struct inst *found = NULL;
    lock_take(&table_lock);
    for (int i = 0; i < MAX_INSTANCES; i++)
        if (instances[i].handle && instances[i].key == k) { found = &instances[i]; break; }
    lock_give(&table_lock);
    return found;
}

static struct dev *dev_of(const void *object) {
    dkey k = key_of(object);
    for (int i = 0; i < MAX_DEVICES; i++)
        if (dispatch_key(&devices[i]) == k) return (struct dev *)devices[i].value;
    return NULL;
}

static struct dispatch_slot *recording_slots(struct dev *d, VkCommandBuffer cb) {
    return d->recording[hash64(H(cb)) & (CB_CACHE_BUCKETS - 1)];
}

static void forget_recording(struct dev *d, VkCommandBuffer cb) {
    struct dispatch_slot *slots = recording_slots(d, cb);
    for (unsigned i = 0; i < 2; ++i)
        if (dispatch_key(&slots[i]) == cb) set_dispatch(&slots[i], NULL, NULL);
}

static struct cb_state *cb_get(struct dev *d, VkCommandBuffer cb, int create) {
    if (!cb) return NULL;
    struct dispatch_slot *slots = recording_slots(d, cb);
    for (unsigned i = 0; i < 2; ++i)
        if (dispatch_key(&slots[i]) == cb) return (struct cb_state *)slots[i].value;
    /* Keep the map authoritative on collisions and for pool teardown. */
    uint64_t v = 0;
    if (map_get(&d->cbs, H(cb), &v) && v) return (struct cb_state *)(uintptr_t)v;
    if (!create) return NULL;
    struct cb_state *st = (struct cb_state *)calloc(1, sizeof(*st));
    if (!st || !map_put(&d->cbs, H(cb), H(st))) { free(st); return NULL; }
    lock_take(&d->cbs.lock);
    for (unsigned i = 0; i < 2; ++i) {
        if (!dispatch_key(&slots[i])) {
            set_dispatch(&slots[i], cb, st);
            break;
        }
    }
    lock_give(&d->cbs.lock);
    return st;
}

static int supports_mode(const struct dev *d, int mode) {
    if (d->active_mode == MODE_OFF) return 0;
    if (mode == MODE_VIEWPORT) return d->active_mode == MODE_VIEWPORT || d->armed;
    if (mode == MODE_SPIRV) return d->has_bda;
    if (mode == MODE_SAMPLELOC) return d->has_sampleloc_1x;
    return 0;
}

/* ---------------------------------------------------------------- state for the app
 *
 * layer.state, beside the ledger, says whether each process that loaded the
 * layer can jitter and, when it cannot, why. One line per process:
 *
 *     L1 <CLOCK_BOOTTIME ms> <process id> <code>
 *
 * with a JT_WHY_* code or JT_STATE_ACTIVE, and the time this process first
 * published that code. A process rewrites the whole file through its own
 * temporary file and a rename: the other processes' lines, the newest
 * JT_STATE_LINES - 1 of them, then its own. Lines stamped after now are from
 * an earlier boot and are dropped.
 *
 * It is written after vkCreateDevice and from the settings tick of the
 * present hook, when the code changed or the line is no longer in the file
 * (two processes can rewrite at once, and the later one wins). Nothing here
 * can fail towards the game: a file that cannot be written is tried again at
 * the next change or tick. The ledger is not involved. */
#ifndef _WIN32
#define JT_STATE_LINES 8

static uint64_t boot_ms(void) {
    struct jt_timespec t;
    if (clock_gettime(JT_CLOCK_BOOTTIME, &t)) return 0;
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}

/* The state of this process as seen from device d. Called with cfg.lock held. */
static int state_code(const struct dev *d) {
    int mode = (int)at_get(&cfg.mode);
    if (cfg.upscaler) return JT_WHY_UPSCALER;
    if (at_get(&cfg.pid_autoskipped)) return JT_WHY_AUTOSKIP;
    /* A device that is off and unarmed has no hooks (jt_GetDeviceProcAddr): this
     * is its only word, and the settings may change after it. */
    if (mode == MODE_OFF) return d->active_mode == MODE_OFF && !d->armed ? JT_WHY_BORN_OFF : JT_WHY_SETTINGS;
    if (!supports_mode(d, mode)) return d->why && d->why_mode == mode ? d->why : JT_WHY_UNPREPARED;
    return JT_STATE_ACTIVE;
}

static int state_number(const char *s, int n, int *i, uint64_t *out) {
    uint64_t v = 0;
    int digits = 0;
    while (*i < n && s[*i] >= '0' && s[*i] <= '9' && digits < 19) {
        v = v * 10u + (uint64_t)(s[*i] - '0');
        ++*i;
        ++digits;
    }
    *out = v;
    return digits > 0;
}

/* 1 when s[0..n) is one whole "L1 <ms> <pid> <code>" line without its newline. */
static int state_line(const char *s, int n, uint64_t *at, uint64_t *pid, uint64_t *code) {
    int i = 3;
    if (n < 9 || s[0] != 'L' || s[1] != '1' || s[2] != ' ') return 0;
    if (!state_number(s, n, &i, at) || i >= n || s[i++] != ' ') return 0;
    if (!state_number(s, n, &i, pid) || i >= n || s[i++] != ' ') return 0;
    return state_number(s, n, &i, code) && i == n;
}

/* 1 when the file holds this process's line with this code. */
static int state_listed(int mine) {
    char old[1024];
    int n = read_small_file(cfg.state_path, old, sizeof(old));
    for (int i = 0; i < n;) {
        int j = i;
        uint64_t at, pid, code;
        while (j < n && old[j] != '\n') j++;
        if (j < n && state_line(old + i, j - i, &at, &pid, &code) &&
            pid == (uint64_t)proc_id() && code == (uint64_t)mine) return 1;
        i = j + 1;
    }
    return 0;
}

static void state_write(void) {
    char old[1024], text[JT_STATE_LINES * 64];
    struct { uint64_t at; int from, size; } keep[JT_STATE_LINES - 1];
    int kept = 0, size = 0;
    const uint64_t now = boot_ms();
    if (!now) return;
    if (!cfg.state_at || cfg.state_at > now) cfg.state_at = now;
    int n = read_small_file(cfg.state_path, old, sizeof(old));
    for (int i = 0; i < n;) {
        int j = i;
        uint64_t at, pid, code;
        while (j < n && old[j] != '\n') j++;
        if (j < n && j - i < 63 && state_line(old + i, j - i, &at, &pid, &code) &&
            at <= now && pid != (uint64_t)proc_id()) {
            if (kept == JT_STATE_LINES - 1) {
                /* Full: the oldest line goes, this one included. */
                int oldest = 0;
                for (int k = 1; k < kept; k++) if (keep[k].at < keep[oldest].at) oldest = k;
                if (keep[oldest].at < at) {
                    for (int k = oldest; k + 1 < kept; k++) keep[k] = keep[k + 1];
                    kept--;
                }
            }
            if (kept < JT_STATE_LINES - 1) {
                keep[kept].at = at;
                keep[kept].from = i;
                keep[kept].size = j - i + 1;
                kept++;
            }
        }
        i = j + 1;
    }
    for (int k = 0; k < kept; k++) {
        memcpy(text + size, old + keep[k].from, (size_t)keep[k].size);
        size += keep[k].size;
    }
    int mine = jt_snprintf(text + size, sizeof(text) - (size_t)size, "L1 %llu %lu %d\n",
                           (unsigned long long)cfg.state_at, proc_id(), cfg.state_code);
    if (mine <= 0 || mine >= (int)sizeof(text) - size) return;
    size += mine;
    int fd = open(cfg.state_tmp, JT_O_WRONLY | JT_O_CREAT | JT_O_TRUNC | JT_O_CLOEXEC | JT_O_NOFOLLOW, 0600);
    if (fd < 0) return;
    int whole = write(fd, text, (size_t)size) == (long)size;
    if (close(fd) == 0 && whole && rename(cfg.state_tmp, cfg.state_path) == 0) return;
    unlink(cfg.state_tmp);
}

/* Publish this process's state as device d has it. Called with cfg.lock held. */
static void state_note(const struct dev *d) {
    if (!cfg.state_path[0]) return;
    int code = state_code(d);
    if (code != cfg.state_code) {
        cfg.state_code = code;
        cfg.state_at = 0;
    } else if (state_listed(code)) {
        return;
    }
    state_write();
}
#endif

/* ---------------------------------------------------------------- format & pass rules */

static int is_ldr(VkFormat f) {
    switch (f) {
    case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_R8G8B8A8_SRGB:
    case VK_FORMAT_B8G8R8A8_UNORM: case VK_FORMAT_B8G8R8A8_SRGB:
    case VK_FORMAT_A8B8G8R8_UNORM_PACK32: case VK_FORMAT_A8B8G8R8_SRGB_PACK32:
    case VK_FORMAT_A2B10G10R10_UNORM_PACK32: case VK_FORMAT_A2R10G10B10_UNORM_PACK32:
        return 1;
    default:
        return 0;
    }
}

static int is_depth_fmt(VkFormat f) {
    switch (f) {
    case VK_FORMAT_D16_UNORM: case VK_FORMAT_X8_D24_UNORM_PACK32:
        case VK_FORMAT_D32_SFLOAT:
    case VK_FORMAT_D16_UNORM_S8_UINT: case VK_FORMAT_D24_UNORM_S8_UINT:
    case VK_FORMAT_D32_SFLOAT_S8_UINT:
        return 1;
    default:
        return 0;
    }
}

struct pass_desc {
    int outer, is_secondary;
    int resuming;
    int swapchain, colours, all_ldr, has_depth, unknown_attachment;
    uint32_t w, h;
    VkFormat first_colour;
};

static int pass_res_matches(struct dev *d, uint32_t w, uint32_t h) {
    if (w == 0 || h == 0) return 1; /* secondary CB without explicit dimensions */
    int rmode = (int)at_get(&cfg.res_mode);
    if (rmode == RES_ANY) return 1;
    if (rmode == RES_EXACT) return w == (uint32_t)at_get(&cfg.res_w) && h == (uint32_t)at_get(&cfg.res_h);
    /* RES_AUTO: reject square shadow maps (when swapchain isn't square or w==h) and tiny mip/bloom targets */
    uint32_t sw = (uint32_t)at_get(&d->swap_w), sh = (uint32_t)at_get(&d->swap_h);
    if (sw > 0 && sh > 0) {
        if (w == sw && h == sh) return 1;
        if (at_get(&cfg.auto_skip_scaled)) {
            int dw = (int)w - (int)sw, dh = (int)h - (int)sh;
            if (dw >= -4 && dw <= 4 && dh >= -4 && dh <= 4) return 1;
            return 0;
        }
        if (w == h && sw != sh) return 0; /* square shadow map / cubemap */
        if (w * 3 < sw || h * 3 < sh) return 0; /* tiny bloom / blur / mip */
        return 1;
    }
    /* Headless (no swapchain): skip square shadow maps (e.g. 512x512, 1024x1024) and tiny targets */
    if (w == h) return 0;
    if (w < 320 || h < 180) return 0;
    return 1;
}

/* ---- which passes show the scene
 *
 * The classic rules above ask what a pass looks like: a colour format with
 * more than 8 bits, a target that is not the swapchain's, exactly the
 * swapchain's size. They come from the viewport mode, which moves everything a
 * pass draws, and they refuse whole games: one that lights its scene in 8-bit
 * targets, one that renders at a fraction of the output, one that draws
 * straight into the swapchain.
 *
 * The SPIR-V mode moves single vertices, and only those with w != 1. A 2D
 * page, a HUD and a full-screen effect have w == 1 and stay where they are,
 * whatever pass they are in. So the wide rules ask only for the scene:
 *
 *  - a depth attachment, and the size of the scene. The scene's size is where
 *    the solid draws went in the last frame, not the size of the window.
 *  - the shift is one offset in clip space for the whole frame, as an engine's
 *    own jitter would be, and it is measured in pixels of the output. A scene
 *    at 75 % then moves in the output by what the ledger says.
 *  - a game that never draws anything solid (no depth buffer at all) gets its
 *    passes at the output's size, and the ledger says so: the compositor then
 *    waits until it has seen the picture follow.
 *
 * When the compositor finds that the picture does not follow the shift under
 * these rules, it names the process (classic_pid) and the classic rules are
 * tried before the jitter is given up. */
static int output_size(struct dev *d, uint32_t *w, uint32_t *h) {
    *w = (uint32_t)at_get(&d->swap_w);
    *h = (uint32_t)at_get(&d->swap_h);
    if ((!*w || !*h) && at_get(&cfg.res_mode) == RES_EXACT) {
        *w = (uint32_t)at_get(&cfg.res_w);
        *h = (uint32_t)at_get(&cfg.res_h);
    }
    return *w && *h;
}

static int wide_rules(struct dev *d, int mode) {
    uint32_t w, h;
    return mode == MODE_SPIRV && at_get(&cfg.reach) && !at_get(&cfg.classic) && at_get(&cfg.w_guard) &&
           output_size(d, &w, &h);
}

/* The same shape as the output, give or take the rows an engine rounds to. */
static int same_shape(uint32_t w, uint32_t h, uint32_t ow, uint32_t oh) {
    uint64_t a = (uint64_t)w * oh, b = (uint64_t)h * ow;
    return (a > b ? a - b : b - a) <= b / 64 + ow;
}

/* A size the output could show: the whole picture at some scale, a
 * letterboxed one, or one half of a split screen. Not a shadow map, a cube
 * face or a small copy for a blur. */
static int picture_size(uint32_t w, uint32_t h, uint32_t ow, uint32_t oh) {
    if ((uint64_t)w * 3 < ow || (uint64_t)h * 3 < oh || w / 4 > ow || h / 4 > oh) return 0;
    if (w == h && ow != oh) return 0;
    if (same_shape(w, h, ow, oh)) return 1;
    if (w + 4 >= ow && w <= ow + 4) return h <= oh + 4 && (uint64_t)h * 2 >= oh;
    if (h + 4 >= oh && h <= oh + 4) return w <= ow + 4 && (uint64_t)w * 2 >= ow;
    return 0;
}

/* Close enough to the scene's size to be another pass of it: the size of a
 * game with a dynamic resolution moves from frame to frame. A mirror at half
 * the size is not. */
static int near_size(uint32_t w, uint32_t h, uint32_t sw, uint32_t sh) {
    return (uint64_t)w * 5 >= (uint64_t)sw * 3 && (uint64_t)w * 20 <= (uint64_t)sw * 23 + 80 &&
           (uint64_t)h * 5 >= (uint64_t)sh * 3 && (uint64_t)h * 20 <= (uint64_t)sh * 23 + 80;
}

static int scene_size(struct dev *d, uint32_t w, uint32_t h) {
    uint32_t ow, oh, sw = (uint32_t)at_get(&d->scene_w), sh = (uint32_t)at_get(&d->scene_h);
    if (!w || !h) return 1; /* a secondary command buffer without its extent */
    if (!output_size(d, &ow, &oh) || !picture_size(w, h, ow, oh)) return 0;
    return sw && sh ? near_size(w, h, sw, sh) : near_size(w, h, ow, oh);
}

/* Vertices with w == 1 count as the scene too: only in a game that draws solid
 * geometry. Sprites and pages have the same w and gain nothing from a shift. */
static int ortho_scene(struct dev *d) {
    return at_get(&cfg.ortho) && at_get(&d->scene_w);
}

static int output_sized(struct dev *d, uint32_t w, uint32_t h) {
    uint32_t ow, oh;
    return output_size(d, &ow, &oh) && w + 4 >= ow && w <= ow + 4 && h + 4 >= oh && h <= oh + 4;
}

/* The size whose width and height turn an offset in output pixels into clip
 * space: the output's own for a picture of its shape at any scale. A view of
 * another shape (bars, a split screen, a 3D preview on a page) fills only a part
 * of its target, so its own viewport counts, enlarged as the output enlarges the
 * target. A target of another shape is taken to keep it, with bars. */
static void shift_size(struct dev *d, float *w, float *h) {
    uint32_t ow = 0, oh = 0, vw = (uint32_t)at_get(&d->view_w), vh = (uint32_t)at_get(&d->view_h);
    uint32_t tw = (uint32_t)at_get(&d->scene_w), th = (uint32_t)at_get(&d->scene_h);
    output_size(d, &ow, &oh);
    *w = (float)ow;
    *h = (float)oh;
    if (!vw || !vh || !tw || !th || same_shape(vw, vh, ow, oh)) return;
    float kx = (float)tw / (float)ow, ky = (float)th / (float)oh, k = kx > ky ? kx : ky;
    *w = (float)vw / k;
    *h = (float)vh / k;
}

static void add_vote(struct rendered *dst, const struct scene_vote *v) {
    struct scene_vote *slot = NULL;
    if (!v->draws) return;
    for (int i = 0; i < SCENE_VOTES && !slot; ++i)
        if (!dst->votes[i].draws || (dst->votes[i].w == v->w && dst->votes[i].h == v->h)) slot = &dst->votes[i];
    if (!slot) {
        /* More sizes than slots: the one with the fewest draws goes. */
        slot = &dst->votes[0];
        for (int i = 1; i < SCENE_VOTES; ++i) if (dst->votes[i].draws < slot->draws) slot = &dst->votes[i];
        if (slot->draws >= v->draws) return;
        memset(slot, 0, sizeof(*slot));
    }
    slot->w = v->w;
    slot->h = v->h;
    slot->draws += v->draws;
    if ((uint64_t)v->vw * v->vh > (uint64_t)slot->vw * slot->vh) { slot->vw = v->vw; slot->vh = v->vh; }
}

/* At the frame boundary, under submit_lock: where the scene was drawn. The
 * largest size with a real share of the solid draws, so that neither a mirror
 * with as many draws nor a 3D ornament on a page takes its place. Another size
 * has to stay for eight frames, one close by counts at once. */
static void latch_scene(struct dev *d, const struct rendered *f) {
    const struct scene_vote *best = NULL;
    uint32_t top = 0, sw = (uint32_t)at_get(&d->scene_w), sh = (uint32_t)at_get(&d->scene_h);
    for (int i = 0; i < SCENE_VOTES; ++i) if (f->votes[i].draws > top) top = f->votes[i].draws;
    if (!top) {
        d->scene_other = 0;
        /* A game that has shown a solid scene has flat pages, not flat scenes. */
        if (!sw && f->flat_draws && d->flat_run < 60 && ++d->flat_run == 60) at_set(&d->flat, 1);
        return;
    }
    d->flat_run = 0;
    at_set(&d->flat, 0);
    for (int i = 0; i < SCENE_VOTES; ++i) {
        const struct scene_vote *v = &f->votes[i];
        if ((uint64_t)v->draws * 4 >= top && (!best || (uint64_t)v->w * v->h > (uint64_t)best->w * best->h)) best = v;
    }
    if (sw && sh && !near_size(best->w, best->h, sw, sh) && ++d->scene_other < 8) return;
    d->scene_other = 0;
    at_set(&d->scene_w, best->w); at_set(&d->scene_h, best->h);
    at_set(&d->view_w, best->vw); at_set(&d->view_h, best->vh);
}

static enum rule classic_rule(struct dev *d, const struct pass_desc *p) {
    int skip = (int)at_get(&cfg.skip);
    if ((skip & SKIP_SWAPCHAIN) && p->swapchain) return RULE_SWAPCHAIN;
    if ((skip & SKIP_DEPTHONLY) && !p->colours) return RULE_DEPTHONLY;
    if ((skip & SKIP_LDR) && p->colours && p->all_ldr) return RULE_LDR;
    if (at_get(&cfg.req_depth) && !p->has_depth) return RULE_NO_DEPTH;
    if ((skip & SKIP_SMALL) && !pass_res_matches(d, p->w, p->h)) return RULE_SIZE;
    return RULE_NONE;
}

static enum rule wide_rule(struct dev *d, const struct pass_desc *p) {
    if (!p->has_depth && !(at_get(&d->flat) && p->colours && (!p->w || output_sized(d, p->w, p->h)))) return RULE_NO_DEPTH;
    if (p->has_depth && !scene_size(d, p->w, p->h)) return RULE_SIZE;
    return RULE_NONE;
}

static enum rule decide_pass(struct dev *d, const struct pass_desc *p, const struct phase *phase, int wide) {
    enum rule rule = wide ? wide_rule(d, p) : classic_rule(d, p);
    if (!supports_mode(d, phase->mode) || (!phase->ix && !phase->iy)) rule = RULE_OFF;
    else if (p->unknown_attachment) rule = RULE_UNTRACKED;

    if (at_get(&cfg.dump) == 2) {
        jlog("dump: pass%s%s %ux%u col=%d fmt=%u ldr=%d depth=%d sc=%d -> %s%s",
             p->is_secondary ? "(sec)" : "", p->outer ? "(outer)" : "",
             p->w, p->h, p->colours, (unsigned)p->first_colour, p->all_ldr, p->has_depth, p->swapchain,
             rule ? "SKIP:" : "JITTER", rule_name[rule]);
    }
    return rule;
}

/* ---------------------------------------------------------------- mode helpers */

static void apply_sample_locations(struct dev *d, VkCommandBuffer cb, int enable, float jx, float jy) {
    if (!d->has_sampleloc_1x || !d->set_sl) return;
    /* World shifted right by +jx means sample point inside pixel shifts LEFT by -jx: sx = 0.5 - jx */
    VkSampleLocationEXT loc;
    loc.x = enable ? (0.5f - jx) : 0.5f;
    loc.y = enable ? (0.5f - jy) : 0.5f;
    if (loc.x < 0.0f) loc.x = 0.0f;
    if (loc.x > 0.9375f) loc.x = 0.9375f;
    if (loc.y < 0.0f) loc.y = 0.0f;
    if (loc.y > 0.9375f) loc.y = 0.9375f;
    VkSampleLocationsInfoEXT info;
    memset(&info, 0, sizeof(info));
    info.sType = VK_STRUCTURE_TYPE_SAMPLE_LOCATIONS_INFO_EXT;
    info.sampleLocationsPerPixel = VK_SAMPLE_COUNT_1_BIT;
    info.sampleLocationGridSize.width = 1;
    info.sampleLocationGridSize.height = 1;
    info.sampleLocationsCount = 1;
    info.pSampleLocations = &loc;
    d->set_sl(cb, &info);
}

static int update_bda_for_pass(struct dev *d, VkCommandBuffer cb, struct cb_state *st,
                               int eligible, float w, float h, float jx, float jy) {
    if (!d->has_bda || !d->bda_buf || !d->update_buf || !d->barrier) return 0;
    float data[4] = { 0.0f, 0.0f, (st->current.flags & JITTER_SHM_FLAG_WGUARD) ? 1.0f : 0.0f, 0.0f };
    if (st->pass_ortho) data[2] = 2.0f;
    if (eligible && w > 0 && h > 0 && st->current.flip_known) {
        float h_signed = (st->current.flags & JITTER_SHM_FLAG_FLIP_Y) ? -h : h;
        data[0] = (2.0f * jx) / w;
        data[1] = (2.0f * jy) / h_signed;
    }
    int shifted = (data[0] != 0.0f || data[1] != 0.0f);
    /* Only reuse the value inside this recording. Never rely on a previous
     * submit or another command buffer having run in recording order. */
    if (st->bda_valid && st->bda_value[0] == data[0] && st->bda_value[1] == data[1] &&
        st->bda_value[2] == data[2]) return shifted;
    st->bda_valid = 1;
    memcpy(st->bda_value, data, sizeof(st->bda_value));

    /* Limit visibility operations to our own uniform. The previous write
     * can have no intervening read, e.g. an empty render pass. */
    VkBufferMemoryBarrier dep;
    memset(&dep, 0, sizeof(dep));
    dep.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    dep.srcQueueFamilyIndex = dep.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    dep.buffer = d->bda_buf;
    dep.size = sizeof(data);
    dep.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    dep.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    d->barrier(cb, d->bda_stages | VK_PIPELINE_STAGE_TRANSFER_BIT,
               VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 1, &dep, 0, NULL);
    d->update_buf(cb, d->bda_buf, 0, sizeof(data), data);
    dep.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    dep.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    d->barrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, d->bda_stages, 0, 0, NULL, 1, &dep, 0, NULL);
    return shifted;
}

static int viewport_extent(const VkViewport *v, uint32_t *w, uint32_t *h) {
    float height = jt_fabs(v->height);
    if (!(v->width > 0 && v->width < 4294967296.0f && height < 4294967296.0f)) return 0;
    *w = (uint32_t)(v->width + 0.5f);
    *h = (uint32_t)(height + 0.5f);
    return *w && *h;
}

static void infer_viewport(struct dev *d, struct cb_state *st) {
    /* Only a viewport used by a candidate scene draw informs the next
     * frame. HUDs, unrelated pipeline creation and shadow maps do not. */
    if (!(st->orig_vp_mask & 1u)) return;
    for (uint32_t i = 0; i < st->orig_vp_count; ++i) {
        if (!(st->orig_vp_mask & (1u << i))) continue;
        const VkViewport *v = &st->orig_vps[i];
        float bottom = v->height < 0 ? v->y : v->y + v->height;
        float top = v->height < 0 ? v->y + v->height : v->y;
        if (v->x + v->width <= 0 || bottom <= 0 || (st->pass_w && v->x >= (float)st->pass_w) ||
            (st->pass_h && top >= (float)st->pass_h)) continue;
        uint32_t w, h, ow, oh;
        if (!viewport_extent(v, &w, &h)) continue;
        /* A view inside a larger target is as good a witness as a full one.
         * The pass itself has passed the rules. */
        if (st->pass_wide ? output_size(d, &ow, &oh) && (uint64_t)w * 4 >= ow && (uint64_t)h * 4 >= oh :
            w >= 320 && h >= 180 && w != h && (!(at_get(&cfg.skip) & SKIP_SMALL) || pass_res_matches(d, w, h))) {
            const long dir = v->height < 0 ? 2 : 1;
            at_set(&d->inferred_flip_y, dir);
            if (dir == at_get(&d->latched_flip_y)) at_set(&d->flip_kept, 1);
            st->infer_vp = 0;
            break;
        }
    }
}

static void emit_viewports(struct dev *d, VkCommandBuffer cb, struct cb_state *st, int want_jitter) {
    uint32_t n = st->orig_vp_count;
    if (!n || st->orig_vp_mask != ((1u << n) - 1)) return;
    if (want_jitter) {
        if (st->vp_checked) return;
        st->vp_checked = 1;
        if (st->vp_command == VP_RANGE ? !(st->pipe.dynamic_vp || st->pipe.static_vp_count)
                                       : !st->pipe.dynamic_vp_count) return;
    }
    PFN_vkCmdSetViewportWithCount with_count = st->vp_command == VP_COUNT_EXT ? d->set_vp_cnt_ext : d->set_vp_cnt;
    if (st->vp_command == VP_RANGE ? !d->set_vp : !with_count) return;

    VkViewport vps[MAX_VPS];
    if (want_jitter) {
        int shifted = 0, check_size = (at_get(&cfg.skip) & SKIP_SMALL) != 0;
        for (uint32_t i = 0; i < n; ++i) {
            vps[i] = st->orig_vps[i];
            uint32_t w, h;
            if (!viewport_extent(&vps[i], &w, &h) || (check_size && !pass_res_matches(d, w, h))) continue;
            float x = vps[i].x + st->jx, y = vps[i].y + st->jy;
            if (x < d->vp_min || x + vps[i].width > d->vp_max ||
                y < d->vp_min || y > d->vp_max || y + vps[i].height < d->vp_min ||
                y + vps[i].height > d->vp_max) continue;
            vps[i].x = x;
            vps[i].y = y;
            shifted = 1;
        }
        if (!shifted) return;
    }
    const VkViewport *vp = want_jitter ? vps : st->orig_vps;
    if (st->vp_command == VP_RANGE) d->set_vp(cb, 0, n, vp);
    else with_count(cb, n, vp);
    st->vp_jittered = want_jitter;
    st->vp_checked = 0;
}

static void end_pass_common(struct dev *d, VkCommandBuffer cb) {
    struct cb_state *st = cb_get(d, cb, 0);
    if (!st) return;
    add_vote(&st->recorded, &st->solid);
    st->solid.draws = 0;
    /* Dynamic viewport state persists across render passes. Undo a scene
     * shift before a HUD pass can inherit the same game viewport. */
    if (st->vp_jittered) emit_viewports(d, cb, st, 0);
    st->in_pass = 0;
}

static struct phase phase_at(struct dev *d, long frame, uint32_t w, uint32_t h) {
    struct phase phase;
    int fy = (int)at_get(&cfg.flip_y);
    int lat = (int)at_get(&d->latched_flip_y);
    phase.mode = (int)at_get(&cfg.mode);
    phase.pattern = (int)at_get(&cfg.pattern);
    phase.flip_known = fy != FLIP_AUTO || lat != 0;
    phase.flags = (fy == FLIP_ON || (fy == FLIP_AUTO && lat == 2)) ? JITTER_SHM_FLAG_FLIP_Y : 0u;
    if (at_get(&cfg.w_guard)) phase.flags |= JITTER_SHM_FLAG_WGUARD;
    if (at_get(&cfg.queue_feedback)) phase.flags |= JITTER_SHM_FLAG_FEEDBACK;
    phase.w = w;
    phase.h = h;
    phase_of_q16(frame, phase.pattern, &phase.ix, &phase.iy, &phase.pid, &phase.period);
    return phase;
}

static int same_offset(const struct phase *a, const struct phase *b) {
    return a->mode == b->mode && a->pattern == b->pattern && a->pid == b->pid &&
           a->period == b->period && a->ix == b->ix && a->iy == b->iy;
}

static void include_phase(struct rendered *dst, const struct phase *phase) {
    if (!dst->draws_jit) dst->phase = *phase;
    else if (!same_offset(&dst->phase, phase) || dst->phase.flags != phase->flags ||
             dst->phase.w != phase->w || dst->phase.h != phase->h) dst->mixed = 1;
}

static void merge_recording(struct rendered *dst, const struct rendered *src) {
    if (src->draws_jit) include_phase(dst, &src->phase);
    dst->mixed |= src->mixed;
    dst->draws_jit += src->draws_jit;
    dst->passes_jit += src->passes_jit;
    dst->draws += src->draws;
    dst->passes += src->passes;
    dst->skip_fs += src->skip_fs;
    dst->skip_depth += src->skip_depth;
    dst->skip_alpha += src->skip_alpha;
    dst->wide |= src->wide;
    dst->flat_draws += src->flat_draws;
    dst->unpatched += src->unpatched;
    for (int i = 1; i < RULES; ++i) dst->lost[i] += src->lost[i];
    for (int i = 0; i < SCENE_VOTES; ++i) add_vote(dst, &src->votes[i]);
}

static void credit_draws(struct cb_state *st, uint32_t n) {
    if (!st->pass_counted) {
        include_phase(&st->recorded, &st->current);
        st->pass_counted = 1;
        ++st->recorded.passes_jit;
    }
    st->recorded.draws_jit += n;
    st->recorded.wide |= st->pass_wide == 2;
}

/* A draw that tests and writes depth, for latch_scene(). */
static void note_solid(struct cb_state *st) {
    const int test = st->pipe.has_dyn_depth_test ? !st->dyn_depth_test_set || st->dyn_depth_test : st->pipe.depth_test;
    const int write = st->pipe.has_dyn_depth_write ? !st->dyn_depth_write_set || st->dyn_depth_write : st->pipe.depth_write;
    if (!test || !write) return;
    if (!st->solid_vp_old) {
        st->solid_vp_old = 1;
        st->solid_small = 0;
        for (uint32_t i = 0; i < st->orig_vp_count; ++i) {
            uint32_t w, h;
            if (!(st->orig_vp_mask & (1u << i))) continue;
            /* DXVK's stand-in for a viewport that a game never set is 1x1, and an
             * icon is not the scene: a quarter of the target each way, as for the direction. */
            if (!viewport_extent(&st->orig_vps[i], &w, &h) || w < 64 || h < 36 ||
                (uint64_t)w * 4 < st->pass_w || (uint64_t)h * 4 < st->pass_h) { ++st->solid_small; continue; }
            if ((uint64_t)w * h > (uint64_t)st->solid.vw * st->solid.vh) { st->solid.vw = w; st->solid.vh = h; }
        }
        st->solid_small = st->solid_small && st->solid_small == st->orig_vp_count;
    }
    if (!st->solid_small) ++st->solid.draws;
}

static void prepare_draw(struct dev *d, VkCommandBuffer cb, uint32_t vertex_count, int indexed) {
    if (d->active_mode == MODE_OFF) return;
    struct cb_state *st = cb_get(d, cb, 0);
    if (!st || !st->in_pass) return;
    ++st->recorded.draws;
    if (!st->has_pipe) return;
    if (st->infer_vp && (st->current.mode != MODE_SPIRV || st->pipe.patched))
        infer_viewport(d, st);
    /* A continuation secondary doesn't update the buffer. Its patched
     * draws see the enclosing primary's data at execution, even on replay. */
    if (st->pass_is_secondary && st->pipe.patched) ++st->inherited_draws;
    int mode = st->current.mode;
    int want = st->pass_eligible;
    if (mode == MODE_SPIRV) {
        if (st->votes_here && st->pipe.patched) note_solid(st);
        if (!st->pass_is_secondary) {
            st->recorded.flat_draws += st->pass_flat && st->pipe.patched;
            st->recorded.unpatched += !st->pass_rule && !st->pipe.patched;
            if (st->pass_rule && st->pipe.patched) ++st->recorded.lost[st->pass_rule];
        }
        if (want && st->pipe.patched && !st->pass_is_secondary) credit_draws(st, 1);
        else if (want && !st->pipe.patched && st->pipe.alpha_test && !st->pass_is_secondary)
            ++st->recorded.skip_alpha;
        return;
    }
    if (mode == MODE_SAMPLELOC) {
        if (want && st->pipe.sampled) credit_draws(st, 1);
        return;
    }
    if (mode != MODE_VIEWPORT || !want) return;
    int eff_dt = st->pipe.has_dyn_depth_test ? (st->dyn_depth_test_set ? st->dyn_depth_test : 1) : st->pipe.depth_test;
    int eff_dw = st->pipe.has_dyn_depth_write ? (st->dyn_depth_write_set ? st->dyn_depth_write : 1) : st->pipe.depth_write;
    if (at_get(&cfg.req_dstate) && !eff_dt && !eff_dw) {
        want = 0;
        ++st->recorded.skip_depth;
    } else if (at_get(&cfg.skip_alpha_test) && st->pipe.alpha_test) {
        want = 0;
        ++st->recorded.skip_alpha;
    } else if ((at_get(&cfg.skip) & SKIP_FULLSCREEN) && !indexed && vertex_count == 3 && !eff_dw) {
        want = 0;
        ++st->recorded.skip_fs;
    }
    if (want != st->vp_jittered) emit_viewports(d, cb, st, want);
    if (want && st->vp_jittered) credit_draws(st, 1);
}

static void begin_pass_common(struct dev *d, VkCommandBuffer cb, const struct pass_desc *p) {
    struct cb_state *st = cb_get(d, cb, 1);
    if (!st) return;
    st->current = phase_at(d, at_get(&d->frame_seq), p->w, p->h);
    const int wide = wide_rules(d, st->current.mode);
    float shift_w = (float)p->w, shift_h = (float)p->h;
    if (wide) {
        output_size(d, &st->current.w, &st->current.h);
        shift_size(d, &shift_w, &shift_h);
    }
    st->jx = (float)st->current.ix / 16.0f;
    st->jy = (float)st->current.iy / 16.0f;
    st->in_pass = 1;
    st->pass_counted = 0;
    st->pass_is_secondary = p->is_secondary;
    st->pass_rule = decide_pass(d, p, &st->current, wide);
    st->pass_eligible = !st->pass_rule;
    /* 2: the classic rules would refuse this pass or move it by another amount. */
    st->pass_wide = !wide ? 0 : st->pass_eligible && !p->is_secondary &&
        (classic_rule(d, p) || ortho_scene(d) || shift_w != (float)st->current.w || shift_h != (float)st->current.h) ? 2 : 1;
    st->pass_ortho = wide && st->pass_eligible && p->has_depth && ortho_scene(d);
    st->pass_w = p->w;
    st->pass_h = p->h;
    memset(&st->solid, 0, sizeof(st->solid));
    st->solid.w = p->w;
    st->solid.h = p->h;
    st->solid_vp_old = 0;
    uint32_t ow = 0, oh = 0;
    st->votes_here = wide && p->has_depth && (p->is_secondary ||
        (output_size(d, &ow, &oh) && picture_size(p->w, p->h, ow, oh)));
    st->pass_flat = wide && !p->has_depth && p->colours && output_sized(d, p->w, p->h);
    st->infer_vp = st->pass_eligible && at_get(&cfg.flip_y) == FLIP_AUTO;
    st->vp_checked = 0;
    if (!p->is_secondary) ++st->recorded.passes;
    st->vp_jittered = 0;
    int mode = st->current.mode;
    if (p->resuming) {
        /* Vulkan forbids new synchronization and action commands between
         * suspend and resume. Only the original begin may update the BDA; the
         * draws here move with it, so they count like any others. On a tiled
         * GPU vkd3d splits most passes of a D3D12 frame this way. */
        st->bda_valid = 0;
    } else if (d->has_bda && !p->is_secondary) {
        int shifted = update_bda_for_pass(d, cb, st, mode == MODE_SPIRV && st->pass_eligible,
                                          shift_w, shift_h, st->jx, st->jy);
        if (mode == MODE_SPIRV && !shifted) st->pass_eligible = 0;
    }
    if (mode == MODE_SAMPLELOC && d->has_sampleloc_1x)
        apply_sample_locations(d, cb, st->pass_eligible, st->jx, st->jy);
}

/* ---------------------------------------------------------------- pass hooks */

static void colour_into(struct dev *d, struct pass_desc *p, VkImageView view, int resolve) {
    uint64_t v = 0;
    if (!view) return;
    if (!map_get(&d->views, H(view), &v)) { p->unknown_attachment = 1; return; }
    if (v & 1) p->swapchain = 1;
    if (resolve) return;
    VkFormat f = (VkFormat)(v >> 8);
    if (!p->colours) p->first_colour = f;
    p->colours++;
    if (!is_ldr(f)) p->all_ldr = 0;
}

static void begin_rendering_any(VkCommandBuffer cb, const VkRenderingInfo *ri, int khr) {
    struct dev *d = dev_of(cb);
    if (d->active_mode == MODE_OFF) { (khr ? d->begin_rendering_khr : d->begin_rendering)(cb, ri); return; }
    struct pass_desc p;
    memset(&p, 0, sizeof(p));
    p.all_ldr = 1;
    p.outer = (ri->flags & VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT) != 0;
    p.resuming = (ri->flags & VK_RENDERING_RESUMING_BIT) != 0;
    p.w = ri->renderArea.extent.width;
    p.h = ri->renderArea.extent.height;
    for (uint32_t i = 0; i < ri->colorAttachmentCount; i++) {
        const VkRenderingAttachmentInfo *a = &ri->pColorAttachments[i];
        if (!a->imageView) continue;
        colour_into(d, &p, a->imageView, 0);
        if (a->resolveMode != VK_RESOLVE_MODE_NONE) colour_into(d, &p, a->resolveImageView, 1);
    }
    /* A stencil-only UI pass can use an image with a combined depth and
     * stencil format. Only the actual bound depth aspect counts. */
    p.has_depth = ri->pDepthAttachment && ri->pDepthAttachment->imageView;
    begin_pass_common(d, cb, &p);
    (khr ? d->begin_rendering_khr : d->begin_rendering)(cb, ri);
}
static void VKAPI_CALL jt_CmdBeginRendering(VkCommandBuffer cb, const VkRenderingInfo *ri) { begin_rendering_any(cb, ri, 0); }
static void VKAPI_CALL jt_CmdBeginRenderingKHR(VkCommandBuffer cb, const VkRenderingInfo *ri) { begin_rendering_any(cb, ri, 1); }

static void end_rendering_any(VkCommandBuffer cb, int khr) {
    struct dev *d = dev_of(cb);
    (khr ? d->end_rendering_khr : d->end_rendering)(cb);
    end_pass_common(d, cb);
}
static void VKAPI_CALL jt_CmdEndRendering(VkCommandBuffer cb) { end_rendering_any(cb, 0); }
static void VKAPI_CALL jt_CmdEndRenderingKHR(VkCommandBuffer cb) { end_rendering_any(cb, 1); }

static void renderpass_into(struct dev *d, struct pass_desc *p, const VkRenderPassBeginInfo *bi) {
    uint64_t v = 0, f = 0;
    p->all_ldr = 1;
    p->w = bi->renderArea.extent.width;
    p->h = bi->renderArea.extent.height;
    if (map_get(&d->rps, H(bi->renderPass), &v)) {
        p->colours = (int)(v & 0xff);
        p->all_ldr = (int)((v >> 8) & 1);
        p->has_depth = (int)((v >> 9) & 1);
        if (p->colours) p->first_colour = (VkFormat)(v >> 32);
    }
    if (map_get(&d->fbs, H(bi->framebuffer), &f)) {
        if (f & 1) p->swapchain = 1;
        if (p->w == 0) p->w = (uint32_t)((f >> 16) & 0xffffu);
        if (p->h == 0) p->h = (uint32_t)((f >> 32) & 0xffffu);
        if (f & 2) {
            for (const VkBaseInStructure *s = (const VkBaseInStructure *)bi->pNext; s; s = s->pNext)
                if (s->sType == VK_STRUCTURE_TYPE_RENDER_PASS_ATTACHMENT_BEGIN_INFO) {
                    const VkRenderPassAttachmentBeginInfo *a = (const VkRenderPassAttachmentBeginInfo *)s;
                    for (uint32_t i = 0; i < a->attachmentCount; i++) {
                        uint64_t vv;
                        if (map_get(&d->views, H(a->pAttachments[i]), &vv) && (vv & 1)) p->swapchain = 1;
                    }
                }
        }
    }
}

static void VKAPI_CALL jt_CmdBeginRenderPass(VkCommandBuffer cb, const VkRenderPassBeginInfo *bi, VkSubpassContents contents) {
    struct dev *d = dev_of(cb);
    if (d->active_mode == MODE_OFF) { d->begin_rp(cb, bi, contents); return; }
    struct pass_desc p;
    memset(&p, 0, sizeof(p));
    renderpass_into(d, &p, bi);
    p.outer = contents == VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS;
    begin_pass_common(d, cb, &p);
    d->begin_rp(cb, bi, contents);
}

static void begin_rp2_any(VkCommandBuffer cb, const VkRenderPassBeginInfo *bi, const VkSubpassBeginInfo *si, int khr) {
    struct dev *d = dev_of(cb);
    if (d->active_mode == MODE_OFF) { (khr ? d->begin_rp2_khr : d->begin_rp2)(cb, bi, si); return; }
    struct pass_desc p;
    memset(&p, 0, sizeof(p));
    renderpass_into(d, &p, bi);
    p.outer = si && si->contents == VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS;
    begin_pass_common(d, cb, &p);
    (khr ? d->begin_rp2_khr : d->begin_rp2)(cb, bi, si);
}
static void VKAPI_CALL jt_CmdBeginRenderPass2(VkCommandBuffer cb, const VkRenderPassBeginInfo *bi, const VkSubpassBeginInfo *si) { begin_rp2_any(cb, bi, si, 0); }
static void VKAPI_CALL jt_CmdBeginRenderPass2KHR(VkCommandBuffer cb, const VkRenderPassBeginInfo *bi, const VkSubpassBeginInfo *si) { begin_rp2_any(cb, bi, si, 1); }

static void VKAPI_CALL jt_CmdEndRenderPass(VkCommandBuffer cb) {
    struct dev *d = dev_of(cb);
    d->end_rp(cb);
    end_pass_common(d, cb);
}
static void end_rp2_any(VkCommandBuffer cb, const VkSubpassEndInfo *ei, int khr) {
    struct dev *d = dev_of(cb);
    (khr ? d->end_rp2_khr : d->end_rp2)(cb, ei);
    end_pass_common(d, cb);
}
static void VKAPI_CALL jt_CmdEndRenderPass2(VkCommandBuffer cb, const VkSubpassEndInfo *ei) { end_rp2_any(cb, ei, 0); }
static void VKAPI_CALL jt_CmdEndRenderPass2KHR(VkCommandBuffer cb, const VkSubpassEndInfo *ei) { end_rp2_any(cb, ei, 1); }

static VkResult VKAPI_CALL jt_AllocateCommandBuffers(VkDevice device, const VkCommandBufferAllocateInfo *info,
                                                     VkCommandBuffer *cbs) {
    struct dev *d = dev_of(device);
    VkResult r = d->alloc_cbs(device, info, cbs);
    if (r == VK_SUCCESS && d->active_mode != MODE_OFF) {
        for (uint32_t i = 0; i < info->commandBufferCount; ++i) {
            struct cb_state *st = cb_get(d, cbs[i], 1);
            if (st) {
                lock_take(&d->cbs.lock);
                st->pool = info->commandPool;
                lock_give(&d->cbs.lock);
            }
        }
    }
    return r;
}

static VkResult VKAPI_CALL jt_BeginCommandBuffer(VkCommandBuffer cb, const VkCommandBufferBeginInfo *bi) {
    struct dev *d = dev_of(cb);
    VkResult r = d->begin_cb(cb, bi);
    if (r != VK_SUCCESS || d->active_mode == MODE_OFF) return r;
    struct cb_state *st = cb_get(d, cb, 1);
    if (st) memset(st, 0, offsetof(struct cb_state, pool));
    if ((bi->flags & VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT) && bi->pInheritanceInfo) {
        const VkCommandBufferInheritanceInfo *ii = bi->pInheritanceInfo;
        struct pass_desc p;
        memset(&p, 0, sizeof(p));
        p.is_secondary = 1;
        p.all_ldr = 1;
        const VkCommandBufferInheritanceRenderingInfo *dyn = NULL;
        for (const VkBaseInStructure *s = (const VkBaseInStructure *)ii->pNext; s; s = s->pNext)
            if (s->sType == VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_RENDERING_INFO)
                dyn = (const VkCommandBufferInheritanceRenderingInfo *)s;
        if (ii->renderPass) {
            uint64_t v = 0, f = 0;
            if (map_get(&d->rps, H(ii->renderPass), &v)) {
                p.colours = (int)(v & 0xff);
                p.all_ldr = (int)((v >> 8) & 1);
                p.has_depth = (int)((v >> 9) & 1);
                if (p.colours) p.first_colour = (VkFormat)(v >> 32);
            }
            if (ii->framebuffer && map_get(&d->fbs, H(ii->framebuffer), &f)) {
                if (f & 1) p.swapchain = 1;
                p.w = (uint32_t)((f >> 16) & 0xffffu);
                p.h = (uint32_t)((f >> 32) & 0xffffu);
            }
        } else if (dyn) {
            for (uint32_t i = 0; i < dyn->colorAttachmentCount; i++) {
                VkFormat f = dyn->pColorAttachmentFormats[i];
                if (f == VK_FORMAT_UNDEFINED) continue;
                if (!p.colours) p.first_colour = f;
                p.colours++;
                if (!is_ldr(f)) p.all_ldr = 0;
            }
            p.has_depth = is_depth_fmt(dyn->depthAttachmentFormat);
        } else {
            p.colours = 1; p.all_ldr = 0; p.has_depth = 1;
        }
        begin_pass_common(d, cb, &p);
    }
    return r;
}

static void VKAPI_CALL jt_FreeCommandBuffers(VkDevice device, VkCommandPool pool, uint32_t count, const VkCommandBuffer *cbs) {
    struct dev *d = dev_of(device);
    for (uint32_t i = 0; i < count; i++) {
        uint64_t v = 0;
        if (map_get(&d->cbs, H(cbs[i]), &v) && v) {
            lock_take(&d->cbs.lock);
            forget_recording(d, cbs[i]);
            lock_give(&d->cbs.lock);
            map_del(&d->cbs, H(cbs[i]));
            free((void *)(uintptr_t)v);
        }
    }
    d->free_cbs(device, pool, count, cbs);
}

static void VKAPI_CALL jt_DestroyCommandPool(VkDevice device, VkCommandPool pool, const VkAllocationCallbacks *alloc) {
    struct dev *d = dev_of(device);
    /* Destroying a pool implicitly frees its buffers. Applications need not
     * issue vkFreeCommandBuffers first. Other pools can be recording. */
    if (pool) {
        struct map *m = &d->cbs;
        lock_take(&m->lock);
        for (uint32_t i = 0; i < m->cap; ++i) {
            if (!m->keys[i] || m->keys[i] == TOMB) continue;
            struct cb_state *st = (struct cb_state *)(uintptr_t)m->vals[i];
            if (st->pool != pool) continue;
            forget_recording(d, (VkCommandBuffer)(uintptr_t)m->keys[i]);
            m->keys[i] = TOMB;
            m->live--;
            free(st);
        }
        lock_give(&m->lock);
    }
    d->destroy_pool(device, pool, alloc);
}

static void VKAPI_CALL jt_CmdExecuteCommands(VkCommandBuffer cb, uint32_t count, const VkCommandBuffer *cbs) {
    struct dev *d = dev_of(cb);
    struct cb_state *st = cb_get(d, cb, 0);
    if (st) {
        for (uint32_t i = 0; i < count; ++i) {
            const struct cb_state *child = cb_get(d, cbs[i], 0);
            if (!child) continue;
            if (child->pass_is_secondary && st->in_pass) {
                if (st->votes_here) {
                    st->solid.draws += child->solid.draws;
                    if ((uint64_t)child->solid.vw * child->solid.vh > (uint64_t)st->solid.vw * st->solid.vh) {
                        st->solid.vw = child->solid.vw;
                        st->solid.vh = child->solid.vh;
                    }
                }
                if (st->current.mode == MODE_SPIRV && !st->pass_is_secondary) {
                    if (st->pass_flat) st->recorded.flat_draws += child->inherited_draws;
                    if (st->pass_rule) st->recorded.lost[st->pass_rule] += child->inherited_draws;
                }
                if (st->pass_is_secondary) st->inherited_draws += child->inherited_draws;
                else if (st->current.mode == MODE_SPIRV && st->pass_eligible && child->inherited_draws)
                    credit_draws(st, child->inherited_draws);
                /* A viewport or sample location is baked into the secondary.
                 * Use its actual phase and the enclosing render extent. */
                struct rendered nested = child->recorded;
                if (nested.draws_jit) {
                    nested.phase.w = st->current.w;
                    nested.phase.h = st->current.h;
                    nested.passes_jit = st->pass_counted ? 0u : 1u;
                    st->pass_counted = 1;
                    if (!st->pass_eligible) nested.mixed = 1;
                }
                merge_recording(&st->recorded, &nested);
            } else merge_recording(&st->recorded, &child->recorded);
        }
        /* A standalone secondary can record its own render passes. */
        if (!st->in_pass) st->bda_valid = 0;
        st->has_pipe = st->dyn_depth_test_set = st->dyn_depth_write_set = 0;
        st->orig_vp_count = st->orig_vp_mask = 0;
        st->vp_jittered = st->vp_checked = 0;
    }
    d->execute(cb, count, cbs);
}

/* ---------------------------------------------------------------- viewport, pipeline, draw hooks */

static void record_viewports(struct dev *d, VkCommandBuffer cb, struct cb_state *st, enum viewport_command command,
                             uint32_t first, uint32_t count, const VkViewport *vps) {
    if (!st) return;
    st->solid_vp_old = 0;
    /* A range update may leave previously shifted slots untouched. Restore
     * them first, then track only slots that the application initialized. */
    if (st->vp_jittered && command == VP_RANGE && (first || count < st->orig_vp_count))
        emit_viewports(d, cb, st, 0);
    st->vp_jittered = st->vp_checked = 0;
    if (command != VP_RANGE || command != st->vp_command)
        st->orig_vp_count = st->orig_vp_mask = 0;
    st->vp_command = command;
    if (first >= MAX_VPS || count > MAX_VPS - first) {
        st->orig_vp_count = st->orig_vp_mask = 0;
        return;
    }
    if (first + count > st->orig_vp_count) st->orig_vp_count = first + count;
    st->orig_vp_mask |= ((1u << count) - 1) << first;
    memcpy(&st->orig_vps[first], vps, count * sizeof(VkViewport));
}

static void VKAPI_CALL jt_CmdSetViewport(VkCommandBuffer cb, uint32_t first, uint32_t count, const VkViewport *vps) {
    struct dev *d = dev_of(cb);
    if (d->active_mode != MODE_OFF) record_viewports(d, cb, cb_get(d, cb, 1), VP_RANGE, first, count, vps);
    d->set_vp(cb, first, count, vps);
}

static void set_vp_cnt_any(VkCommandBuffer cb, uint32_t count, const VkViewport *vps, int ext) {
    struct dev *d = dev_of(cb);
    if (d->active_mode != MODE_OFF)
        record_viewports(d, cb, cb_get(d, cb, 1), ext ? VP_COUNT_EXT : VP_COUNT, 0, count, vps);
    (ext ? d->set_vp_cnt_ext : d->set_vp_cnt)(cb, count, vps);
}
static void VKAPI_CALL jt_CmdSetViewportWithCount(VkCommandBuffer cb, uint32_t count, const VkViewport *vps) { set_vp_cnt_any(cb, count, vps, 0); }
static void VKAPI_CALL jt_CmdSetViewportWithCountEXT(VkCommandBuffer cb, uint32_t count, const VkViewport *vps) { set_vp_cnt_any(cb, count, vps, 1); }

static void set_dt_any(VkCommandBuffer cb, VkBool32 en, int ext) {
    struct dev *d = dev_of(cb);
    if (d->active_mode != MODE_OFF) {
        struct cb_state *st = cb_get(d, cb, 1);
        if (st) { st->dyn_depth_test = en != VK_FALSE; st->dyn_depth_test_set = 1; }
    }
    (ext ? d->set_depth_test_ext : d->set_depth_test)(cb, en);
}
static void VKAPI_CALL jt_CmdSetDepthTestEnable(VkCommandBuffer cb, VkBool32 en) { set_dt_any(cb, en, 0); }
static void VKAPI_CALL jt_CmdSetDepthTestEnableEXT(VkCommandBuffer cb, VkBool32 en) { set_dt_any(cb, en, 1); }

static void set_dw_any(VkCommandBuffer cb, VkBool32 en, int ext) {
    struct dev *d = dev_of(cb);
    if (d->active_mode != MODE_OFF) {
        struct cb_state *st = cb_get(d, cb, 1);
        if (st) { st->dyn_depth_write = en != VK_FALSE; st->dyn_depth_write_set = 1; }
    }
    (ext ? d->set_depth_write_ext : d->set_depth_write)(cb, en);
}
static void VKAPI_CALL jt_CmdSetDepthWriteEnable(VkCommandBuffer cb, VkBool32 en) { set_dw_any(cb, en, 0); }
static void VKAPI_CALL jt_CmdSetDepthWriteEnableEXT(VkCommandBuffer cb, VkBool32 en) { set_dw_any(cb, en, 1); }

static void VKAPI_CALL jt_CmdBindPipeline(VkCommandBuffer cb, VkPipelineBindPoint bp, VkPipeline pipe) {
    struct dev *d = dev_of(cb);
    if (bp != VK_PIPELINE_BIND_POINT_GRAPHICS || d->active_mode == MODE_OFF) {
        d->bind_pipe(cb, bp, pipe);
        return;
    }
    struct cb_state *st = cb_get(d, cb, 1);
    uint64_t v = 0;
    map_get(&d->pipes, H(pipe), &v);
    const struct pipe_info *info = (const struct pipe_info *)(uintptr_t)v;
    if (st && st->vp_jittered && (!info ||
        (st->vp_command == VP_RANGE ? !info->dynamic_vp : !info->dynamic_vp_count)))
        emit_viewports(d, cb, st, 0);
    d->bind_pipe(cb, bp, pipe);
    if (st) {
        st->vp_checked = 0;
        st->has_pipe = info != NULL;
        if (!info || !info->has_dyn_depth_test) st->dyn_depth_test_set = 0;
        if (!info || !info->has_dyn_depth_write) st->dyn_depth_write_set = 0;
        if (!info || (!info->dynamic_vp && !info->dynamic_vp_count))
            st->orig_vp_count = st->orig_vp_mask = 0;
        if (info) st->pipe = *info;
    }
    if (info && info->static_vp_count) {
        const VkViewport *vps = stored_viewports(info);
        record_viewports(d, cb, st, VP_RANGE, 0, info->static_vp_count, vps);
        d->set_vp(cb, 0, info->static_vp_count, vps);
    }
}

#ifdef VK_EXT_shader_object
static void VKAPI_CALL jt_CmdBindShadersEXT(VkCommandBuffer cb, uint32_t count,
                                            const VkShaderStageFlagBits *stages, const VkShaderEXT *shaders) {
    struct dev *d = dev_of(cb);
    /* Binding or unbinding an individual graphics stage disturbs the
     * graphics pipeline. These shader objects are unmodified. A compute
     * bind does not invalidate graphics state. */
    for (uint32_t i = 0; i < count && d->active_mode != MODE_OFF; ++i) {
        if (!(stages[i] & (VK_SHADER_STAGE_ALL_GRAPHICS | VK_SHADER_STAGE_TASK_BIT_EXT |
                            VK_SHADER_STAGE_MESH_BIT_EXT))) continue;
        struct cb_state *st = cb_get(d, cb, 0);
        if (st && st->has_pipe) {
            if (st->vp_jittered) emit_viewports(d, cb, st, 0);
            if (st->pipe.static_vp_count) st->orig_vp_count = st->orig_vp_mask = 0;
            st->has_pipe = st->vp_checked = 0;
        }
        break;
    }
    d->bind_shaders(cb, count, stages, shaders);
}
#endif

static void VKAPI_CALL jt_CmdDraw(VkCommandBuffer cb, uint32_t vc, uint32_t ic, uint32_t fv, uint32_t fi) {
    struct dev *d = dev_of(cb);
    if (vc && ic) prepare_draw(d, cb, vc, 0);
    d->draw(cb, vc, ic, fv, fi);
}
static void VKAPI_CALL jt_CmdDrawIndexed(VkCommandBuffer cb, uint32_t idx_c, uint32_t ic, uint32_t fi, int32_t vo, uint32_t finst) {
    struct dev *d = dev_of(cb);
    if (idx_c && ic) prepare_draw(d, cb, idx_c, 1);
    d->draw_idx(cb, idx_c, ic, fi, vo, finst);
}
static void VKAPI_CALL jt_CmdDrawIndirect(VkCommandBuffer cb, VkBuffer buf, VkDeviceSize off, uint32_t dc, uint32_t stride) {
    struct dev *d = dev_of(cb);
    if (dc) prepare_draw(d, cb, 1000, 1);
    d->draw_ind(cb, buf, off, dc, stride);
}
static void VKAPI_CALL jt_CmdDrawIndexedIndirect(VkCommandBuffer cb, VkBuffer buf, VkDeviceSize off, uint32_t dc, uint32_t stride) {
    struct dev *d = dev_of(cb);
    if (dc) prepare_draw(d, cb, 1000, 1);
    d->draw_idx_ind(cb, buf, off, dc, stride);
}
static void draw_ind_cnt_any(VkCommandBuffer cb, VkBuffer buf, VkDeviceSize off, VkBuffer cbuf, VkDeviceSize coff, uint32_t maxc, uint32_t stride, int khr) {
    struct dev *d = dev_of(cb);
    if (maxc) prepare_draw(d, cb, 1000, 1);
    (khr ? d->draw_ind_cnt_khr : d->draw_ind_cnt)(cb, buf, off, cbuf, coff, maxc, stride);
}
static void VKAPI_CALL jt_CmdDrawIndirectCount(VkCommandBuffer cb, VkBuffer b, VkDeviceSize o, VkBuffer c, VkDeviceSize co, uint32_t m, uint32_t s) { draw_ind_cnt_any(cb, b, o, c, co, m, s, 0); }
static void VKAPI_CALL jt_CmdDrawIndirectCountKHR(VkCommandBuffer cb, VkBuffer b, VkDeviceSize o, VkBuffer c, VkDeviceSize co, uint32_t m, uint32_t s) { draw_ind_cnt_any(cb, b, o, c, co, m, s, 1); }
static void draw_idx_ind_cnt_any(VkCommandBuffer cb, VkBuffer buf, VkDeviceSize off, VkBuffer cbuf, VkDeviceSize coff, uint32_t maxc, uint32_t stride, int khr) {
    struct dev *d = dev_of(cb);
    if (maxc) prepare_draw(d, cb, 1000, 1);
    (khr ? d->draw_idx_ind_cnt_khr : d->draw_idx_ind_cnt)(cb, buf, off, cbuf, coff, maxc, stride);
}
static void VKAPI_CALL jt_CmdDrawIndexedIndirectCount(VkCommandBuffer cb, VkBuffer b, VkDeviceSize o, VkBuffer c, VkDeviceSize co, uint32_t m, uint32_t s) { draw_idx_ind_cnt_any(cb, b, o, c, co, m, s, 0); }
static void VKAPI_CALL jt_CmdDrawIndexedIndirectCountKHR(VkCommandBuffer cb, VkBuffer b, VkDeviceSize o, VkBuffer c, VkDeviceSize co, uint32_t m, uint32_t s) { draw_idx_ind_cnt_any(cb, b, o, c, co, m, s, 1); }

/* ---------------------------------------------------------------- shader & pipeline creation */

/* Keep the application's module as the public handle. The correct final
 * stage is only known once the graphics pipeline is assembled. A VS can
 * feed TES or geometry in one pipeline and reach rasterization in another. */
struct shader_variant {
    VkShaderModule module;
    uint32_t refs;
};

static struct spv_patch_result patch_module(const struct dev *d, const VkShaderModuleCreateInfo *ci) {
    struct spv_patch_result none = {0};
    if (!d->has_bda || !ci || !ci->pCode || ci->codeSize < 20 || ci->codeSize % 4) return none;
    return spv_patch_jitter(ci->pCode, ci->codeSize / 4, d->bda_addr,
                            (d->bda_stages & VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT ? SPV_PATCH_TES : 0) |
                            (d->bda_stages & VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT ? SPV_PATCH_GEOMETRY : 0));
}

static VkResult VKAPI_CALL jt_CreateShaderModule(VkDevice device, const VkShaderModuleCreateInfo *ci,
                                                 const VkAllocationCallbacks *alloc, VkShaderModule *out) {
    struct dev *d = dev_of(device);
    VkResult r = d->create_sm(device, ci, alloc, out);
    if (r != VK_SUCCESS || !d->destroy_sm) return r;
    if (ci && ci->pCode && ci->codeSize >= 20 && !(ci->codeSize % 4) &&
        spv_frag_has_discard(ci->pCode, ci->codeSize / 4)) {
        uint64_t refs = 0;
        lock_take(&d->variant_lock);
        map_get(&d->frag_discard, H(*out), &refs);
        map_put(&d->frag_discard, H(*out), refs + 1u);
        lock_give(&d->variant_lock);
    }
    if (!d->has_bda) return r;
    struct spv_patch_result pr = patch_module(d, ci);
    if (pr.has_vertex) at_add(&counts.shaders_seen, 1); /* not the pixel and compute shaders */
    if (!pr.code) return r;

    VkShaderModuleCreateInfo mine = *ci;
    mine.pCode = pr.code;
    mine.codeSize = pr.word_count * 4;
    VkShaderModule handle = VK_NULL_HANDLE;
    VkResult vr = d->create_sm(device, &mine, NULL, &handle);
    free(pr.code);
    if (vr != VK_SUCCESS) return r;

    /* Non-dispatchable handles need not be unique. Never call the driver
     * under a layer lock, including when disposing of a redundant variant. */
    uint64_t prior = 0;
    lock_take(&d->variant_lock);
    if (map_get(&d->variants, H(*out), &prior)) {
        ((struct shader_variant *)(uintptr_t)prior)->refs++;
    } else {
        struct shader_variant *variant = (struct shader_variant *)malloc(sizeof(*variant));
        if (variant) {
            variant->module = handle;
            variant->refs = 1;
            if (map_put(&d->variants, H(*out), H(variant))) {
                at_add(&counts.shaders_patched, 1);
                handle = VK_NULL_HANDLE;
            } else free(variant);
        }
    }
    lock_give(&d->variant_lock);
    if (handle) d->destroy_sm(device, handle, NULL);
    return r;
}

static void VKAPI_CALL jt_DestroyShaderModule(VkDevice device, VkShaderModule module,
                                              const VkAllocationCallbacks *alloc) {
    struct dev *d = dev_of(device);
    if (module) {
        struct shader_variant *release = NULL;
        uint64_t v = 0;
        lock_take(&d->variant_lock);
        if (map_get(&d->frag_discard, H(module), &v)) {
            if (v > 1u) map_put(&d->frag_discard, H(module), v - 1u);
            else map_del(&d->frag_discard, H(module));
        }
        if (d->has_bda && map_get(&d->variants, H(module), &v)) {
            struct shader_variant *variant = (struct shader_variant *)(uintptr_t)v;
            if (!--variant->refs) {
                map_del(&d->variants, H(module));
                release = variant;
            }
        }
        lock_give(&d->variant_lock);
        if (release) {
            d->destroy_sm(device, release->module, NULL);
            free(release);
        }
    }
    d->destroy_sm(device, module, alloc);
}

struct stage_edit {
    VkPipelineShaderStageCreateInfo *stages;
    VkShaderModuleCreateInfo inline_module;
    uint32_t *code;
    uint8_t only_named; /* the game gave a shader's fingerprint instead of the shader */
};

/* D3D12 games (vkd3d) and DXVK give only a fingerprint of a shader that an
 * earlier run already compiled. There is nothing to patch in it, so such a game
 * would move on its first start and stand still on every later one. A game that
 * does this must be ready to hear that the driver does not know the shader: it
 * then sends the shader itself. */
static int only_named(const VkGraphicsPipelineCreateInfo *gp, const VkPipelineShaderStageCreateInfo *stage) {
    int named = 0;
    uint64_t flags = gp->flags;
#ifdef VK_EXT_shader_module_identifier
    for (const VkBaseInStructure *p = (const VkBaseInStructure *)stage->pNext; p; p = p->pNext)
        if (p->sType == VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_MODULE_IDENTIFIER_CREATE_INFO_EXT)
            named = ((const VkPipelineShaderStageModuleIdentifierCreateInfoEXT *)p)->identifierSize != 0;
#else
    (void)stage;
#endif
#ifdef VK_KHR_maintenance5
    /* These replace the flags in the main structure. */
    for (const VkBaseInStructure *p = (const VkBaseInStructure *)gp->pNext; p; p = p->pNext)
        if (p->sType == VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO_KHR)
            flags = ((const VkPipelineCreateFlags2CreateInfoKHR *)p)->flags;
#endif
    return named && (flags & VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT);
}

static int patch_last_stage(struct dev *d, VkGraphicsPipelineCreateInfo *gp, struct stage_edit *edit) {
    if (!d->has_bda || !gp->stageCount || !gp->pStages) return 0;
    uint32_t last = UINT32_MAX;
    int tes = 0, control = 0, geometry = 0;
    for (uint32_t i = 0; i < gp->stageCount; ++i) {
        switch (gp->pStages[i].stage) {
        case VK_SHADER_STAGE_VERTEX_BIT: if (!tes && !geometry) last = i; break;
        case VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT: if (!geometry) last = i; tes = 1; break;
        case VK_SHADER_STAGE_GEOMETRY_BIT: last = i; geometry = 1; break;
        case VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT: control = 1; break;
        case VK_SHADER_STAGE_FRAGMENT_BIT: break;
        default:
            /* An earlier vertex stage is not a safe substitute for patching
             * the positions a mesh shader emits. */
            return 0;
        }
    }
    if (last == UINT32_MAX || (control && !tes)) return 0;
    VkPipelineShaderStageCreateInfo stage = gp->pStages[last];
    if (stage.module) {
        uint64_t v;
        if (!map_get(&d->variants, H(stage.module), &v)) return 0;
        stage.module = ((const struct shader_variant *)(uintptr_t)v)->module;
    } else {
        /* maintenance5 and GPL support inline SPIR-V. Leave unknown chains,
         * identifiers and binaries untouched. Never splice the game's pNext. */
        const VkBaseInStructure *p = (const VkBaseInStructure *)stage.pNext;
        if (!p || p->sType != VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO) {
            edit->only_named = (uint8_t)only_named(gp, &stage);
            return 0;
        }
        const VkShaderModuleCreateInfo *ci = (const VkShaderModuleCreateInfo *)p;
        at_add(&counts.shaders_seen, 1);
        struct spv_patch_result pr = patch_module(d, ci);
        if (!pr.code) return 0;
        edit->code = pr.code;
        edit->inline_module = *ci;
        edit->inline_module.pCode = pr.code;
        edit->inline_module.codeSize = pr.word_count * 4;
        stage.pNext = &edit->inline_module;
        at_add(&counts.shaders_patched, 1);
    }
    size_t bytes = gp->stageCount * sizeof(*gp->pStages);
    edit->stages = (VkPipelineShaderStageCreateInfo *)malloc(bytes);
    if (!edit->stages) return 0;
    memcpy(edit->stages, gp->pStages, bytes);
    edit->stages[last] = stage;
    gp->pStages = edit->stages;
    return 1;
}

struct pipeline_edit {
    struct pipe_info info;
    const VkViewport *viewports; /* borrowed only during this create call */
    struct stage_edit shader;
    VkPipelineDynamicStateCreateInfo dyn;
    VkPipelineMultisampleStateCreateInfo ms;
    VkPipelineSampleLocationsStateCreateInfoEXT sl;
    VkDynamicState *states;
    uint8_t want_unpatched_lib;
    uint8_t is_linking;
    uint8_t has_swappable_lib;
    VkPipeline *swapped_libs;
    void *pnext_copy;
};

static int stage_has_frag_discard(struct dev *d, const VkGraphicsPipelineCreateInfo *gp) {
    if (!gp->stageCount || !gp->pStages) return 0;
    for (uint32_t i = 0; i < gp->stageCount; ++i) {
        if (gp->pStages[i].stage != VK_SHADER_STAGE_FRAGMENT_BIT) continue;
        if (gp->pStages[i].module) {
            uint64_t v = 0;
            if (map_get(&d->frag_discard, H(gp->pStages[i].module), &v) && v) return 1;
        } else {
            for (const VkBaseInStructure *p = (const VkBaseInStructure *)gp->pStages[i].pNext; p; p = p->pNext) {
                if (p->sType == VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO) {
                    const VkShaderModuleCreateInfo *ci = (const VkShaderModuleCreateInfo *)p;
                    if (ci->pCode && ci->codeSize >= 20 && !(ci->codeSize % 4) &&
                        spv_frag_has_discard(ci->pCode, ci->codeSize / 4))
                        return 1;
                }
            }
        }
    }
    return 0;
}

static size_t known_gp_pnext_size(VkStructureType st) {
    switch (st) {
    case VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR:
        return sizeof(VkPipelineLibraryCreateInfoKHR);
    case VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT:
        return sizeof(VkGraphicsPipelineLibraryCreateInfoEXT);
    case VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO:
        return sizeof(VkPipelineRenderingCreateInfo);
    case VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO:
        return sizeof(VkPipelineCreationFeedbackCreateInfo);
#ifdef VK_KHR_maintenance5
    case VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO_KHR:
        return sizeof(VkPipelineCreateFlags2CreateInfoKHR);
#endif
#ifdef VK_EXT_pipeline_robustness
    case VK_STRUCTURE_TYPE_PIPELINE_ROBUSTNESS_CREATE_INFO_EXT:
        return sizeof(VkPipelineRobustnessCreateInfoEXT);
#endif
    default: return 0;
    }
}

static int swap_linked_pre_libs(struct dev *d, VkGraphicsPipelineCreateInfo *gp, struct pipeline_edit *e) {
    /* Clone the pNext prefix up to VkPipelineLibraryCreateInfoKHR so we can swap
     * any patched PRE_RASTERIZATION library for its companion unpatched_lib. */
    size_t prefix_bytes = 0;
    int found = 0;
    const VkPipelineLibraryCreateInfoKHR *target = NULL;
    for (const VkBaseInStructure *s = (const VkBaseInStructure *)gp->pNext; s; s = s->pNext) {
        size_t sz = known_gp_pnext_size(s->sType);
        if (!sz) return 0; /* unknown struct before library info: leave chain untouched */
        prefix_bytes += (sz + 15u) & ~(size_t)15u;
        if (s->sType == VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR) {
            target = (const VkPipelineLibraryCreateInfoKHR *)s;
            found = 1;
            break;
        }
    }
    if (!found || !target || !target->libraryCount || !target->pLibraries) return 0;
    VkPipeline *libs = (VkPipeline *)malloc(target->libraryCount * sizeof(VkPipeline));
    uint8_t *buf = (uint8_t *)malloc(prefix_bytes);
    if (!libs || !buf) { free(libs); free(buf); return 0; }
    int swapped = 0;
    for (uint32_t k = 0; k < target->libraryCount; ++k) {
        VkPipeline h = target->pLibraries[k];
        uint64_t u = 0;
        if (map_get(&d->unpatched_libs, H(h), &u) && u) {
            h = (VkPipeline)(uintptr_t)u;
            swapped = 1;
        }
        libs[k] = h;
    }
    if (!swapped) { free(libs); free(buf); return 0; }
    size_t off = 0;
    VkBaseOutStructure *prev = NULL;
    for (const VkBaseInStructure *s = (const VkBaseInStructure *)gp->pNext; s; s = s->pNext) {
        size_t sz = known_gp_pnext_size(s->sType);
        VkBaseOutStructure *node = (VkBaseOutStructure *)(buf + off);
        memcpy(node, s, sz);
        if (prev) prev->pNext = node;
        prev = node;
        off += (sz + 15u) & ~(size_t)15u;
        if (s->sType == VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR) {
            VkPipelineLibraryCreateInfoKHR *pl = (VkPipelineLibraryCreateInfoKHR *)node;
            pl->pLibraries = libs;
            pl->pNext = target->pNext;
            break;
        }
    }
    e->swapped_libs = libs;
    e->pnext_copy = buf;
    gp->pNext = buf;
    return 1;
}

static void inherit_library(struct pipeline_edit *e, const struct pipe_info *lib) {
    struct pipe_info *pi = &e->info;
    pi->patched |= lib->patched;
    pi->sampled |= lib->sampled;
    pi->alpha_test |= lib->alpha_test;
    pi->depth_test |= lib->depth_test;
    pi->depth_write |= lib->depth_write;
    pi->has_dyn_depth_test |= lib->has_dyn_depth_test;
    pi->has_dyn_depth_write |= lib->has_dyn_depth_write;
    pi->dynamic_vp |= lib->dynamic_vp;
    pi->dynamic_vp_count |= lib->dynamic_vp_count;
    if (lib->static_vp_count) {
        pi->static_vp_count = lib->static_vp_count;
        e->viewports = stored_viewports(lib);
    }
}

static VkGraphicsPipelineLibraryFlagsEXT own_parts(struct dev *d, const VkGraphicsPipelineCreateInfo *gp,
                                                    struct pipeline_edit *e) {
    const VkGraphicsPipelineLibraryCreateInfoEXT *parts = NULL;
    int library = (gp->flags & VK_PIPELINE_CREATE_LIBRARY_BIT_KHR) != 0, linking = 0;
    for (const VkBaseInStructure *s = (const VkBaseInStructure *)gp->pNext; s; s = s->pNext) {
        if (s->sType == VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT) {
            parts = (const VkGraphicsPipelineLibraryCreateInfoEXT *)s;
        } else if (s->sType == VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR) {
            const VkPipelineLibraryCreateInfoKHR *pl = (const VkPipelineLibraryCreateInfoKHR *)s;
            linking = pl->libraryCount > 0;
            for (uint32_t k = 0; k < pl->libraryCount; ++k) {
                uint64_t v = 0, u = 0;
                if (map_get(&d->pipes, H(pl->pLibraries[k]), &v) && v)
                    inherit_library(e, (const struct pipe_info *)(uintptr_t)v);
                if (map_get(&d->unpatched_libs, H(pl->pLibraries[k]), &u) && u)
                    e->has_swappable_lib = 1;
            }
#ifdef VK_KHR_maintenance5
        } else if (s->sType == VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO_KHR) {
            library = (((const VkPipelineCreateFlags2CreateInfoKHR *)s)->flags & VK_PIPELINE_CREATE_LIBRARY_BIT_KHR) != 0;
#endif
        }
    }
    e->is_linking = (uint8_t)linking;
    if (parts) return parts->flags;
    if (library || linking) return 0;
    return VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT |
           VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT |
           VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_OUTPUT_INTERFACE_BIT_EXT |
           VK_GRAPHICS_PIPELINE_LIBRARY_VERTEX_INPUT_INTERFACE_BIT_EXT;
}

static void edit_pipeline(struct dev *d, VkGraphicsPipelineCreateInfo *gp, struct pipeline_edit *e) {
    struct pipe_info *pi = &e->info;
    const VkGraphicsPipelineLibraryFlagsEXT parts = own_parts(d, gp, e);
    const int pre = (parts & VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT) != 0;
    const int frag = (parts & VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT) != 0;
    const int output = (parts & VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_OUTPUT_INTERFACE_BIT_EXT) != 0;
    if (frag && stage_has_frag_discard(d, gp)) pi->alpha_test = 1;
    if (output && gp->pMultisampleState && gp->pMultisampleState->alphaToCoverageEnable != VK_FALSE)
        pi->alpha_test = 1;
    const int skip_alpha = at_get(&cfg.skip_alpha_test) != 0;
    if (e->is_linking && e->has_swappable_lib && pi->alpha_test && skip_alpha) {
        if (swap_linked_pre_libs(d, gp, e)) pi->patched = 0;
    }
    if (!pre && !frag && !output) return;
    if (pre) {
        if (skip_alpha && pi->alpha_test) {
            pi->patched = 0;
        } else {
            pi->patched = (uint8_t)patch_last_stage(d, gp, &e->shader);
            /* If this is a standalone PRE_RASTERIZATION GPL library (fragment stage
             * is not known yet), also prepare an unpatched companion so later linking
             * with an alpha-tested fragment library can fast-link without jitter. */
            if (pi->patched && !frag && skip_alpha &&
                (gp->flags & VK_PIPELINE_CREATE_LIBRARY_BIT_KHR))
                e->want_unpatched_lib = 1;
        }
    }

    const VkPipelineDynamicStateCreateInfo *own = gp->pDynamicState;
    uint32_t n = own ? own->dynamicStateCount : 0;
    int dyn_samples = 0, dyn_discard = 0;
    for (uint32_t j = 0; j < n; j++) {
        switch (own->pDynamicStates[j]) {
        case VK_DYNAMIC_STATE_VIEWPORT: if (pre) pi->dynamic_vp = 1; break;
        case VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT: if (pre) pi->dynamic_vp_count = 1; break;
        case VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE: if (frag) pi->has_dyn_depth_test = 1; break;
        case VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE: if (frag) pi->has_dyn_depth_write = 1; break;
        case VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE: dyn_discard = 1; break;
        case VK_DYNAMIC_STATE_SAMPLE_LOCATIONS_EXT:
        case VK_DYNAMIC_STATE_SAMPLE_LOCATIONS_ENABLE_EXT:
        case VK_DYNAMIC_STATE_RASTERIZATION_SAMPLES_EXT: dyn_samples = 1; break;
        default: break;
        }
    }

    /* Unowned library state and state ignored because rasterization is
     * disabled can have completely unspecified pointers. */
    if (pre && !dyn_discard && gp->pRasterizationState && gp->pRasterizationState->rasterizerDiscardEnable) return;
    if (frag && gp->pDepthStencilState) {
        if (!pi->has_dyn_depth_test) pi->depth_test = gp->pDepthStencilState->depthTestEnable != VK_FALSE;
        if (!pi->has_dyn_depth_write) pi->depth_write = gp->pDepthStencilState->depthWriteEnable != VK_FALSE;
    }
    const VkPipelineViewportStateCreateInfo *vp = gp->pViewportState;
    int promote = pre && !pi->dynamic_vp && !pi->dynamic_vp_count && d->set_vp &&
        (d->active_mode == MODE_VIEWPORT || d->armed) && vp && vp->viewportCount &&
        vp->viewportCount <= MAX_VPS && vp->pViewports;

    /* Leave applications that already manage sample locations alone. */
    int sample = output && !dyn_samples && d->active_mode == MODE_SAMPLELOC && d->has_sampleloc_1x &&
        gp->pMultisampleState && gp->pMultisampleState->rasterizationSamples == VK_SAMPLE_COUNT_1_BIT;
    if (sample) {
        for (const VkBaseInStructure *p = (const VkBaseInStructure *)gp->pMultisampleState->pNext; p; p = p->pNext)
            if (p->sType == VK_STRUCTURE_TYPE_PIPELINE_SAMPLE_LOCATIONS_STATE_CREATE_INFO_EXT) sample = 0;
    }
    if (!promote && !sample) return;
    e->states = (VkDynamicState *)malloc(((size_t)n + 2) * sizeof(*e->states));
    if (!e->states) return;
    if (n) memcpy(e->states, own->pDynamicStates, n * sizeof(*e->states));
    if (promote) {
        e->states[n++] = VK_DYNAMIC_STATE_VIEWPORT;
        pi->static_vp_count = vp->viewportCount;
        e->viewports = vp->pViewports;
        at_add(&counts.pipes_static_vp, 1);
    }
    if (sample) {
        e->states[n++] = VK_DYNAMIC_STATE_SAMPLE_LOCATIONS_EXT;
        e->ms = *gp->pMultisampleState;
        e->sl.sType = VK_STRUCTURE_TYPE_PIPELINE_SAMPLE_LOCATIONS_STATE_CREATE_INFO_EXT;
        e->sl.pNext = (void *)e->ms.pNext;
        e->sl.sampleLocationsEnable = VK_TRUE;
        e->sl.sampleLocationsInfo.sType = VK_STRUCTURE_TYPE_SAMPLE_LOCATIONS_INFO_EXT;
        e->sl.sampleLocationsInfo.sampleLocationsPerPixel = VK_SAMPLE_COUNT_1_BIT;
        e->sl.sampleLocationsInfo.sampleLocationGridSize.width = 1;
        e->sl.sampleLocationsInfo.sampleLocationGridSize.height = 1;
        e->ms.pNext = &e->sl;
        gp->pMultisampleState = &e->ms;
        pi->sampled = 1;
        at_add(&counts.pipes_sl, 1);
    }
    if (own) e->dyn = *own;
    e->dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    e->dyn.dynamicStateCount = n;
    e->dyn.pDynamicStates = e->states;
    gp->pDynamicState = &e->dyn;
}

static void VKAPI_CALL jt_DestroyPipeline(VkDevice device, VkPipeline pipe, const VkAllocationCallbacks *alloc);

static VkResult VKAPI_CALL jt_CreateGraphicsPipelines(VkDevice device, VkPipelineCache cache, uint32_t count,
                                                      const VkGraphicsPipelineCreateInfo *infos,
                                                      const VkAllocationCallbacks *alloc, VkPipeline *out) {
    struct dev *d = dev_of(device);
    if (d->active_mode == MODE_OFF) return d->create_gp(device, cache, count, infos, alloc, out);
    at_add(&counts.pipelines, (long)count);

    VkGraphicsPipelineCreateInfo *copy = (VkGraphicsPipelineCreateInfo *)calloc(count, sizeof(*copy));
    struct pipeline_edit *edits = (struct pipeline_edit *)calloc(count, sizeof(*edits));
    if (!copy || !edits) {
        free(copy); free(edits);
        return d->create_gp(device, cache, count, infos, alloc, out);
    }
    for (uint32_t i = 0; i < count; ++i) {
        copy[i] = infos[i];
        edit_pipeline(d, &copy[i], &edits[i]);
    }

    /* Both translators create one pipeline at a time. Leave a batch alone. */
    const int refuse = count == 1 && edits[0].shader.only_named;
    if (refuse) {
        at_add(&counts.asked, 1);
        out[0] = VK_NULL_HANDLE;
    }
    VkResult r = refuse ? VK_PIPELINE_COMPILE_REQUIRED : d->create_gp(device, cache, count, copy, alloc, out);
    if (count == 1 && edits[0].shader.stages && !out[0] &&
        (r == VK_ERROR_UNKNOWN || r == VK_ERROR_INVALID_SHADER_NV)) {
        /* Retry a rejected shader with the app's unmodified stage. Never
         * swallow compile-required, memory failures or device loss. */
        copy[0].pStages = infos[0].pStages;
        edits[0].info.patched = 0;
        r = d->create_gp(device, cache, count, copy, alloc, out);
    }

    int lost_state = 0;
    for (uint32_t i = 0; i < count; ++i) {
        /* Even an unsuccessful batch can return valid pipeline handles. */
        if (out[i]) {
            VkPipeline orig_lib = VK_NULL_HANDLE;
            if (edits[i].want_unpatched_lib && edits[i].info.patched) {
                VkGraphicsPipelineCreateInfo orig_ci = copy[i];
                orig_ci.pStages = infos[i].pStages;
                orig_ci.flags &= ~VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
                if (d->create_gp(device, cache, 1, &orig_ci, NULL, &orig_lib) != VK_SUCCESS)
                    orig_lib = VK_NULL_HANDLE;
            }
            size_t bytes = edits[i].info.static_vp_count * sizeof(VkViewport);
            struct pipe_info *pi = (struct pipe_info *)malloc(sizeof(*pi) + bytes);
            if (pi) {
                *pi = edits[i].info;
                if (bytes) memcpy(pi + 1, edits[i].viewports, bytes);
            }
            if (!pi || !map_put(&d->pipes, H(out[i]), H(pi))) {
                if (orig_lib) d->destroy_pipe(device, orig_lib, NULL);
                free(pi);
                lost_state |= edits[i].info.static_vp_count || edits[i].info.sampled;
            } else if (orig_lib && !map_put(&d->unpatched_libs, H(out[i]), H(orig_lib))) {
                d->destroy_pipe(device, orig_lib, NULL);
            }
        }
        free(edits[i].states);
        free(edits[i].shader.stages);
        free(edits[i].shader.code);
        free(edits[i].swapped_libs);
        free(edits[i].pnext_copy);
    }
    free(edits); free(copy);
    if (lost_state) {
        /* Returning a promoted pipeline with no way to restore its original
         * state at bind time would make previously valid draws invalid. */
        for (uint32_t i = 0; i < count; ++i) {
            if (out[i]) jt_DestroyPipeline(device, out[i], alloc);
            out[i] = VK_NULL_HANDLE;
        }
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    return r;
}

static void VKAPI_CALL jt_DestroyPipeline(VkDevice device, VkPipeline pipe, const VkAllocationCallbacks *alloc) {
    struct dev *d = dev_of(device);
    uint64_t v = 0, u = 0;
    if (map_get(&d->unpatched_libs, H(pipe), &u) && u) {
        d->destroy_pipe(device, (VkPipeline)(uintptr_t)u, NULL);
        map_del(&d->unpatched_libs, H(pipe));
    }
    if (map_get(&d->pipes, H(pipe), &v) && v) {
        free((void *)(uintptr_t)v);
        map_del(&d->pipes, H(pipe));
    }
    d->destroy_pipe(device, pipe, alloc);
}

/* ---------------------------------------------------------------- resource tracking hooks */

static VkResult VKAPI_CALL jt_CreateImage(VkDevice device, const VkImageCreateInfo *ci, const VkAllocationCallbacks *alloc, VkImage *out) {
    struct dev *d = dev_of(device);
    if (d->active_mode == MODE_SAMPLELOC && d->has_sampleloc_1x && ci && is_depth_fmt(ci->format) &&
        !(ci->flags & VK_IMAGE_CREATE_SAMPLE_LOCATIONS_COMPATIBLE_DEPTH_BIT_EXT)) {
        VkImageCreateInfo mine = *ci;
        mine.flags |= VK_IMAGE_CREATE_SAMPLE_LOCATIONS_COMPATIBLE_DEPTH_BIT_EXT;
        return d->create_img(device, &mine, alloc, out);
    }
    return d->create_img(device, ci, alloc, out);
}

static VkResult VKAPI_CALL jt_CreateImageView(VkDevice device, const VkImageViewCreateInfo *ci, const VkAllocationCallbacks *alloc, VkImageView *out) {
    struct dev *d = dev_of(device);
    VkResult r = d->create_view(device, ci, alloc, out);
    if (r == VK_SUCCESS) {
        uint64_t sc = 0;
        int swap = map_get(&d->images, H(ci->image), &sc);
        map_put(&d->views, H(*out), (uint64_t)(uint32_t)ci->format << 8 | (swap ? 1u : 0u));
    }
    return r;
}
static void VKAPI_CALL jt_DestroyImageView(VkDevice device, VkImageView view, const VkAllocationCallbacks *alloc) {
    struct dev *d = dev_of(device);
    map_del(&d->views, H(view));
    d->destroy_view(device, view, alloc);
}

static VkResult VKAPI_CALL jt_CreateSwapchainKHR(VkDevice device, const VkSwapchainCreateInfoKHR *ci, const VkAllocationCallbacks *alloc, VkSwapchainKHR *out) {
    struct dev *d = dev_of(device);
    VkResult r = d->create_sc(device, ci, alloc, out);
    if (r == VK_SUCCESS) {
        if (ci->imageExtent.width >= 64 && ci->imageExtent.height >= 64) {
            long prev_w = at_get(&d->swap_w), prev_h = at_get(&d->swap_h);
            at_set(&d->swap_w, (long)ci->imageExtent.width);
            at_set(&d->swap_h, (long)ci->imageExtent.height);
            if (prev_w != (long)ci->imageExtent.width || prev_h != (long)ci->imageExtent.height) {
                lock_take(&d->submit_lock);
                memset(&d->submitted, 0, sizeof(d->submitted));
                lock_give(&d->submit_lock);
                at_set(&d->inferred_flip_y, 0);
                at_set(&d->latched_flip_y, 0);
                at_set(&d->scene_w, 0); at_set(&d->scene_h, 0);
                at_set(&d->view_w, 0); at_set(&d->view_h, 0);
            }
        }
        jlog("swapchain %ux%u fmt=%u", ci->imageExtent.width, ci->imageExtent.height, (unsigned)ci->imageFormat);
    }
    return r;
}
static VkResult VKAPI_CALL jt_GetSwapchainImagesKHR(VkDevice device, VkSwapchainKHR sc, uint32_t *count, VkImage *images) {
    struct dev *d = dev_of(device);
    VkResult r = d->get_sc_images(device, sc, count, images);
    if (images && (r == VK_SUCCESS || r == VK_INCOMPLETE))
        for (uint32_t i = 0; i < *count; i++) map_put(&d->images, H(images[i]), H(sc));
    return r;
}
static void VKAPI_CALL jt_DestroySwapchainKHR(VkDevice device, VkSwapchainKHR sc, const VkAllocationCallbacks *alloc) {
    struct dev *d = dev_of(device);
#ifndef _WIN32
    lock_take(&cfg.lock);
    if (d->next_sc == sc) d->next_ack.seq = 0;
    if (d->tagged_sc == sc) d->tagged_sc = VK_NULL_HANDLE;
    if (d->prime_sc == sc) d->prime_sc = VK_NULL_HANDLE;
    lock_give(&cfg.lock);
#endif
    if (sc) map_del_value(&d->images, H(sc));
    d->destroy_sc(device, sc, alloc);
}

static VkResult VKAPI_CALL jt_CreateFramebuffer(VkDevice device, const VkFramebufferCreateInfo *ci, const VkAllocationCallbacks *alloc, VkFramebuffer *out) {
    struct dev *d = dev_of(device);
    VkResult r = d->create_fb(device, ci, alloc, out);
    if (r == VK_SUCCESS) {
        uint64_t flags = 4, v;
        if (ci->flags & VK_FRAMEBUFFER_CREATE_IMAGELESS_BIT) flags |= 2;
        else for (uint32_t i = 0; i < ci->attachmentCount; i++)
            if (map_get(&d->views, H(ci->pAttachments[i]), &v) && (v & 1)) flags |= 1;
        flags |= ((uint64_t)(ci->width & 0xffffu) << 16) | ((uint64_t)(ci->height & 0xffffu) << 32);
        map_put(&d->fbs, H(*out), flags);
    }
    return r;
}
static void VKAPI_CALL jt_DestroyFramebuffer(VkDevice device, VkFramebuffer fb, const VkAllocationCallbacks *alloc) {
    struct dev *d = dev_of(device);
    map_del(&d->fbs, H(fb));
    d->destroy_fb(device, fb, alloc);
}

static uint64_t rp_word(uint32_t colours, int all_ldr, int has_depth, VkFormat first) {
    return (uint64_t)(colours > 255 ? 255 : colours) | (uint64_t)(all_ldr ? 1 : 0) << 8 |
           (uint64_t)(has_depth ? 1 : 0) << 9 | (uint64_t)(uint32_t)first << 32 | 1ull << 16;
}

static VkResult VKAPI_CALL jt_CreateRenderPass(VkDevice device, const VkRenderPassCreateInfo *ci, const VkAllocationCallbacks *alloc, VkRenderPass *out) {
    struct dev *d = dev_of(device);
    VkResult r = d->create_rp(device, ci, alloc, out);
    if (r == VK_SUCCESS) {
        uint32_t colours = 0; int ldr = 1, has_depth = 0; VkFormat first = VK_FORMAT_UNDEFINED;
        for (uint32_t s = 0; s < ci->subpassCount; s++) {
            for (uint32_t i = 0; i < ci->pSubpasses[s].colorAttachmentCount; i++) {
                uint32_t a = ci->pSubpasses[s].pColorAttachments[i].attachment;
                if (a == VK_ATTACHMENT_UNUSED || a >= ci->attachmentCount) continue;
                VkFormat f = ci->pAttachments[a].format;
                if (!colours) first = f;
                colours++;
                if (!is_ldr(f)) ldr = 0;
            }
            const VkAttachmentReference *ds = ci->pSubpasses[s].pDepthStencilAttachment;
            if (ds && ds->attachment < ci->attachmentCount &&
                is_depth_fmt(ci->pAttachments[ds->attachment].format)) has_depth = 1;
        }
        map_put(&d->rps, H(*out), rp_word(colours, ldr, has_depth, first));
    }
    return r;
}

static VkResult rp2_any(VkDevice device, const VkRenderPassCreateInfo2 *ci, const VkAllocationCallbacks *alloc, VkRenderPass *out, int khr) {
    struct dev *d = dev_of(device);
    VkResult r = (khr ? d->create_rp2_khr : d->create_rp2)(device, ci, alloc, out);
    if (r == VK_SUCCESS) {
        uint32_t colours = 0; int ldr = 1, has_depth = 0; VkFormat first = VK_FORMAT_UNDEFINED;
        for (uint32_t s = 0; s < ci->subpassCount; s++) {
            for (uint32_t i = 0; i < ci->pSubpasses[s].colorAttachmentCount; i++) {
                uint32_t a = ci->pSubpasses[s].pColorAttachments[i].attachment;
                if (a == VK_ATTACHMENT_UNUSED || a >= ci->attachmentCount) continue;
                VkFormat f = ci->pAttachments[a].format;
                if (!colours) first = f;
                colours++;
                if (!is_ldr(f)) ldr = 0;
            }
            const VkAttachmentReference2 *ds = ci->pSubpasses[s].pDepthStencilAttachment;
            if (ds && ds->attachment < ci->attachmentCount &&
                is_depth_fmt(ci->pAttachments[ds->attachment].format)) has_depth = 1;
        }
        map_put(&d->rps, H(*out), rp_word(colours, ldr, has_depth, first));
    }
    return r;
}
static VkResult VKAPI_CALL jt_CreateRenderPass2(VkDevice device, const VkRenderPassCreateInfo2 *ci, const VkAllocationCallbacks *alloc, VkRenderPass *out) { return rp2_any(device, ci, alloc, out, 0); }
static VkResult VKAPI_CALL jt_CreateRenderPass2KHR(VkDevice device, const VkRenderPassCreateInfo2 *ci, const VkAllocationCallbacks *alloc, VkRenderPass *out) { return rp2_any(device, ci, alloc, out, 1); }
static void VKAPI_CALL jt_DestroyRenderPass(VkDevice device, VkRenderPass rp, const VkAllocationCallbacks *alloc) {
    struct dev *d = dev_of(device);
    map_del(&d->rps, H(rp));
    d->destroy_rp(device, rp, alloc);
}

/* ---------------------------------------------------------------- frame boundary */

#ifndef _WIN32
/* Publish the Vulkan image index, never an address or an OS handle.
 * One writer at a time under cfg.lock. Starting a chain or returning
 * from another producer invalidates the entire old index map. */
static unsigned image_epoch;
static uint64_t image_owner;
static uint32_t present_images(struct dev *d, const VkPresentInfoKHR *pi,
                               const struct jitter_shm_state *s, uint64_t frame) {
    if (!pi || pi->swapchainCount != 1 || !pi->pSwapchains || !pi->pSwapchains[0] ||
        !pi->pImageIndices || pi->pImageIndices[0] >= 7) return 0;
    uint32_t tag = s->pad1 & (JITTER_CHAIN_MASK | JITTER_IMAGES_MASK);
    if (!tag || !d->tagged_owner || d->tagged_owner != image_owner ||
        d->tagged_sc != pi->pSwapchains[0] || s->head_frame_idx + 1 != frame ||
        (tag >> 24) != image_epoch) {
        d->tagged_sc = pi->pSwapchains[0];
        d->tagged_owner = ++image_owner;
        image_epoch = image_epoch % 63 + 1;
        tag = image_epoch << 24;
    } else if (s->seq_begin && s->seq_begin == (uint32_t)at_get(&d->tagged_ack)) {
        tag |= JITTER_PREVIOUS_ACK;
    }
    const unsigned shift = 3u * (frame % JITTER_SHM_RING);
    return JITTER_IMAGES_PRESENT | (tag & ~(7u << shift)) | ((pi->pImageIndices[0] + 1u) << shift);
}
#endif

/* cfg.lock serializes the ring, runtime reloads and publication. */
static void publish_shm(struct dev *d, long completed, const struct phase *phase, uint32_t pj, uint32_t dj,
                        struct jitter_queue_ack *request, const VkPresentInfoKHR *pi) {
    if (!cfg.shm_path[0]) return;
    int active = pj && dj;
    cfg.shm_seq += 2;
    if (cfg.shm_seq == 0) cfg.shm_seq = 2;
    struct jitter_shm_state *s = &cfg.shm_buf;
    /* Slot metadata is shared. Never assign the new target's geometry or
     * shader convention to an earlier active entry in the same ring. */
    if (active && (s->target_w != phase->w || s->target_h != phase->h ||
                   s->mode != (uint32_t)phase->mode || s->pattern != (uint32_t)phase->pattern ||
                   s->flags != (phase->flags | JITTER_SHM_FLAG_ACTIVE))) {
        for (unsigned i = 0; i < JITTER_SHM_RING; ++i)
            if (s->slots[i].applied_draws) memset(&s->slots[i], 0, sizeof(s->slots[i]));
    }
#ifndef _WIN32
    s->pad1 = active && request && (phase->flags & JITTER_SHM_FLAG_FEEDBACK)
                  ? present_images(d, pi, s, (uint64_t)completed) : 0;
#endif
    s->seq_begin = cfg.shm_seq;
    s->magic = JITTER_SHM_MAGIC;
    s->version = JITTER_SHM_VERSION;
    s->flags = phase->flags | (active ? JITTER_SHM_FLAG_ACTIVE : 0u);
    s->mode = (uint32_t)phase->mode;
    s->pattern = (uint32_t)phase->pattern;
    s->target_w = phase->w;
    s->target_h = phase->h;
    s->swap_w = (uint32_t)at_get(&d->swap_w);
    s->swap_h = (uint32_t)at_get(&d->swap_h);
    s->game_pid = (uint32_t)proc_id();
    s->head_frame_idx = (uint64_t)completed;
    struct jitter_shm_slot *sl = &s->slots[(uint64_t)completed % JITTER_SHM_RING];
    sl->frame_idx = (uint64_t)completed;
    sl->timestamp_ns = now_ns();
    sl->pid = (uint32_t)phase->pid;
    sl->period = phase->period;
    sl->jx_q16 = active ? phase->ix : 0;
    sl->jy_q16 = active ? phase->iy : 0;
    sl->applied_passes = pj;
    sl->applied_draws = dj;
    s->seq_end = cfg.shm_seq;
    s->pad0 = 0;
#ifndef _WIN32
    /* TAA auto-skip stops phase injection. Paired SR still needs GPU time
     * to prepare input even when its source has no temporal phase. */
    if (request && (active || at_get(&cfg.pid_autoskipped)) && at_get(&cfg.queue_us)) {
        s->pad0 = JITTER_QUEUE_REQUEST;
        *request = (struct jitter_queue_ack){sl->timestamp_ns, sl->frame_idx, s->game_pid, s->seq_begin, 0, s->seq_end};
    }
#else
    (void)request;
#endif
    write_shm_file(cfg.shm_path, &cfg.shm_fd, s, sizeof(*s));
    if (request && cfg.shm_fd < 0) request->seq = 0;
}

/* A frame closes when its present (or submit) arrives: its submitted work is
 * taken and frame_seq names the next frame, so a pass begun or a command
 * buffer submitted from then on belongs to the next frame. The deferred
 * present publishes the closed frame later, after its wait; every other
 * boundary closes and publishes under one hold of cfg.lock. Both halves run
 * with cfg.lock held. */
/* The ledger is shared by all queues and devices. A presenter that
 * resumes late must never overwrite a newer boundary. Guarded by cfg.lock. */
static unsigned long boundary_serial;
struct closed_frame {
    unsigned long serial;
    struct rendered frame;
    struct phase expected;
    const VkPresentInfoKHR *present;
    long completed, inf;
    int wide, flat, ortho, offer;
};

static void close_frame_held(struct dev *d, const struct rendered *batch, struct closed_frame *c) {
    lock_take(&d->submit_lock);
    c->serial = ++boundary_serial;
    c->present = NULL;
    c->frame = d->submitted;
    memset(&d->submitted, 0, sizeof(d->submitted));
    if (batch) merge_recording(&c->frame, batch);
    c->completed = at_get(&d->frame_seq);
    c->expected = phase_at(d, c->completed, 0, 0);
    c->inf = at_get(&d->inferred_flip_y);
    /* A game can draw both ways up in one frame, into a texture and into the
     * window under OpenGL. Under the wide rules, which accept both, the first
     * direction stays while it is still seen. */
    const int wide = wide_rules(d, c->expected.mode);
    if (c->inf != 0 && (!wide || !at_get(&d->latched_flip_y) || !at_get(&d->flip_kept))) at_set(&d->latched_flip_y, c->inf);
    at_set(&d->flip_kept, 0);
    c->flat = (int)at_get(&d->flat);
    latch_scene(d, &c->frame);
    if (at_get(&cfg.classic) || !at_get(&cfg.reach)) d->wide_used = 0;
    else d->wide_used |= c->frame.wide;
    c->wide = d->wide_used;
    c->ortho = ortho_scene(d);
    c->offer = wide && !c->ortho && at_get(&d->scene_w);
    at_set(&d->frame_seq, (long)((unsigned long)c->completed + 1u));
    lock_give(&d->submit_lock);
}

static void publish_frame_held(struct dev *d, const struct closed_frame *c, struct jitter_queue_ack *request) {
    if (c->serial != boundary_serial) return;
    struct rendered frame = c->frame;
    const long completed = c->completed, inf = c->inf;
    const struct phase expected = c->expected;

    /* The consumer requires phase == frame % period. A stale replay, a
     * mixed target, or a generation transition gets no temporal history. */
    int active = !frame.mixed && frame.passes_jit && frame.draws_jit &&
                 frame.phase.w && frame.phase.h && supports_mode(d, expected.mode) &&
                 same_offset(&frame.phase, &expected);
    /* Viewport and sample-location offsets are already in framebuffer
     * coordinates. The inferred convention describes them on frame zero. */
    if (active && frame.phase.mode != MODE_SPIRV && !frame.phase.flip_known && inf == 2)
        frame.phase.flags |= JITTER_SHM_FLAG_FLIP_Y;
    if (active && c->wide) frame.phase.flags |= JITTER_SHM_FLAG_WIDE;
    if (active && c->wide && c->flat) frame.phase.flags |= JITTER_SHM_FLAG_FLAT;
    if (active && c->wide && c->ortho) frame.phase.flags |= JITTER_SHM_FLAG_ORTHO;
    if (active && c->offer) frame.phase.flags |= JITTER_SHM_FLAG_ORTHO_OFFER;
    const struct phase *phase = active ? &frame.phase : &expected;
    uint32_t pj = active ? frame.passes_jit : 0;
    uint32_t dj = active ? frame.draws_jit : 0;
    publish_shm(d, completed, phase, pj, dj, request, c->present);
    log_phase_entry(completed, phase->pid, active ? (float)phase->ix / 16.0f : 0.0f,
                    active ? (float)phase->iy / 16.0f : 0.0f, phase->mode, (int)pj, (int)dj);

    /* Count submitted work once per frame, avoiding global atomics in
     * parallel draw recording and excluding unused command buffers. */
    at_add(&counts.frames, 1);
    at_add(&counts.passes, (long)frame.passes);
    at_add(&counts.draws, (long)frame.draws);
    at_add(&counts.passes_jit, (long)pj);
    at_add(&counts.draws_jit, (long)dj);
    at_add(&counts.draws_skipped_fs, (long)frame.skip_fs);
    at_add(&counts.draws_skipped_dstate, (long)frame.skip_depth);
    at_add(&counts.draws_skipped_alpha, (long)frame.skip_alpha);
    at_add(&counts.unpatched, (long)frame.unpatched);
    for (int i = 1; i < RULES; ++i) if (frame.lost[i]) at_add(&counts.lost[i], (long)frame.lost[i]);
    uint64_t t = now_ms();
    long dump = at_get(&cfg.dump);
    if (dump == 2) { at_set(&cfg.dump, 0); jlog("dump: end of frame %ld", completed); }
    else if (dump == 1) { at_set(&cfg.dump, 2); jlog("dump: frame %ld", completed + 1); }
    if (t - cfg.last_reload >= 500) {
        cfg.last_reload = t;
        reload(0);
#ifndef _WIN32
        state_note(d);
#endif
    }
    long every = at_get(&cfg.log_every);
    if (every > 0 && t - cfg.last_log >= (uint64_t)every * 1000u) {
        double s = (double)(t - cfg.last_log) / 1000.0;
        jlog("%.1f s: %ld frames (%.1f/s), mode=%s pat=%s, passes %ld (%ld jit), draws %ld (%ld jit, skip fs=%ld dstate=%ld alpha=%ld), "
             "shaders %ld (%ld patched), pipes %ld (static_vp=%ld sl=%ld)",
             s, at_get(&counts.frames), (double)at_get(&counts.frames) / s,
             mode_name((int)at_get(&cfg.mode)), pat_name((int)at_get(&cfg.pattern)),
             at_get(&counts.passes), at_get(&counts.passes_jit),
             at_get(&counts.draws), at_get(&counts.draws_jit),
             at_get(&counts.draws_skipped_fs), at_get(&counts.draws_skipped_dstate), at_get(&counts.draws_skipped_alpha),
             at_get(&counts.shaders_seen), at_get(&counts.shaders_patched),
             at_get(&counts.pipelines), at_get(&counts.pipes_static_vp), at_get(&counts.pipes_sl));
        jlog("scene %ldx%ld view %ldx%ld%s%s, draws refused: untracked=%ld swapchain=%ld depthonly=%ld ldr=%ld no_depth=%ld size=%ld, not patched=%ld, shaders asked for=%ld",
             at_get(&d->scene_w), at_get(&d->scene_h), at_get(&d->view_w), at_get(&d->view_h),
             at_get(&d->flat) ? " flat" : "", at_get(&cfg.classic) ? " classic" : at_get(&cfg.ortho) ? " ortho" : "",
             at_get(&counts.lost[RULE_UNTRACKED]), at_get(&counts.lost[RULE_SWAPCHAIN]), at_get(&counts.lost[RULE_DEPTHONLY]),
             at_get(&counts.lost[RULE_LDR]), at_get(&counts.lost[RULE_NO_DEPTH]), at_get(&counts.lost[RULE_SIZE]), at_get(&counts.unpatched), at_get(&counts.asked));
        for (int i = 1; i < RULES; ++i) at_set(&counts.lost[i], 0);
        at_set(&counts.unpatched, 0);
        at_set(&counts.frames, 0); at_set(&counts.passes, 0); at_set(&counts.passes_jit, 0);
        at_set(&counts.draws, 0); at_set(&counts.draws_jit, 0);
        at_set(&counts.draws_skipped_fs, 0); at_set(&counts.draws_skipped_dstate, 0); at_set(&counts.draws_skipped_alpha, 0);
        if (at_get(&cfg.queue_us))
            jlog("queue cap=%ld hits=%ld timeout=%ld wait_us=%ld", at_get(&cfg.queue_us),
                 at_get(&cfg.queue_hits), at_get(&cfg.queue_late), at_get(&cfg.queue_time));
        at_set(&cfg.queue_hits, 0); at_set(&cfg.queue_late, 0); at_set(&cfg.queue_time, 0);
        cfg.last_log = t;
    }
}

static void on_frame_boundary(struct dev *d, struct jitter_queue_ack *request,
                              const struct rendered *batch, const VkPresentInfoKHR *pi) {
    struct closed_frame c;
    lock_take(&cfg.lock);
    close_frame_held(d, batch, &c);
    c.present = pi;
    publish_frame_held(d, &c, request);
    lock_give(&cfg.lock);
}

#ifndef _WIN32
enum { JT_RECEIPT_TIMEOUT = -1 };

/* Bound the producer's lead without holding the ledger lock, draining the
 * GPU, or waiting for inference. The deadline includes the present call.
 * Positive values are matched periods. Zero means no usable consumer. */
static long wait_for_fold(struct jitter_queue_ack want) {
    long budget = at_get(&cfg.queue_us);
    if (!want.seq || !budget) return 0;
    uint64_t start = now_ns(), end = want.timestamp_ns + (uint64_t)budget * 1000;
    if (start < want.timestamp_ns || end < want.timestamp_ns) return 0;
    uint64_t last_poll = 0;
    int fd = open(cfg.shm_path, JT_O_RDONLY | JT_O_CLOEXEC);
    if (fd < 0) return 0;
    long interval = 0;
    for (;;) {
        struct jitter_queue_ack got;
        if (pread(fd, &got, sizeof(got), sizeof(struct jitter_shm_state)) != (long)sizeof(got)) break;
        /* Validate identity and freshness exactly as for a normal receipt.
         * The extended period applies once and never extends the wait budget. */
        uint32_t period = got.interval_us;
        if (at_get(&cfg.queue_feedback) && period > 25000 && period <= JITTER_FEEDBACK_MAX_US)
            got.interval_us = 25000;
        int state = jitter_queue_state(want, got);
        if (state < 0) break;
        if (state > 0) { at_add(&cfg.queue_hits, 1); interval = period; break; }
        uint64_t t = now_ns();
        if (t < start || t <= last_poll) break; /* Clock stalled or regressed. */
        last_poll = t;
        if (t >= end) {
            at_add(&cfg.queue_late, 1);
            interval = JT_RECEIPT_TIMEOUT;
            break;
        }
        struct jt_timespec delay = {0, (long)(end - t > 200000 ? 200000 : end - t)};
        if (nanosleep(&delay, NULL)) break;
    }
    close(fd);
    uint64_t stopped = now_ns();
    if (stopped >= start) at_add(&cfg.queue_time, (long)((stopped - start) / 1000));
    return interval;
}

static void jt_pace(struct dev *d, long fps, long advised) {
    if (fps || advised > 0) {
        uint64_t period = fps ? 1000000000ull / fps : (uint64_t)advised * 1000;
        uint64_t last = (uint64_t)at_get(&d->pace_last_ns), t = now_ns();
        uint64_t end = last + period;
        if (t >= last && t < end && end - t < 34000000ull) {
            struct jt_timespec delay = {0, (long)(end - t)};
            nanosleep(&delay, NULL);
        }
        /* Carry small wakeup errors. Never catch up a multi-ms stall. */
        t = now_ns();
        at_set(&d->pace_last_ns, (long)(t >= end && t - end <= 250000 ? end : t));
    } else if (advised == JT_RECEIPT_TIMEOUT) {
        /* Return immediately. Measure the next matched period from this
         * release so a late receipt cannot bunch two presents together. */
        at_set(&d->pace_last_ns, (long)now_ns());
    }
}

/* Schedule exactly four 25 ms periods on entry into capped non-paired
 * SPIR-V presentation. Drain accumulated work by extending the existing
 * limiter. No extra blocking operation or change to receipt ownership.
 * A later multi-period hole can rearm only after a stable run and a
 * cooldown. A consistently slow game must not receive continuous pulses.
 *
 * Only the measured envelope arms it: deferred mode, a 60 fps cap and a
 * 25 ms receipt deadline. Times are publication timestamps of the matched
 * previous present. Called with cfg.lock held. Returns 1 when this
 * present's cap period is the 40 fps (25 ms) drain period. */
enum { JT_PRIME_FPS = 40, JT_PRIME_PERIODS = 4, JT_PRIME_STABLE = 120 };
static int jt_prime_step(struct dev *d, int enabled, VkSwapchainKHR sc,
                         struct jitter_queue_ack prior) {
    if (!enabled || !prior.seq || !prior.timestamp_ns || !sc ||
        at_get(&cfg.pace_fps) != 60 || at_get(&cfg.queue_us) != 25000 ||
        at_get(&cfg.mode) != MODE_SPIRV || !d->has_bda || d->active_mode == MODE_OFF) return 0;
    uint64_t ts = prior.timestamp_ns;
    uint64_t elapsed = ts >= d->prime_last ? ts - d->prime_last : 0;
    int entered = d->prime_config != cfg.prime_config || !d->prime_last;
    int changed = d->prime_sc != sc;
    int gap = elapsed >= 33333333ull;                     /* Two 60 fps periods. */
    int cooled = ts >= d->prime_started && ts - d->prime_started >= 5000000000ull;
    if (ts < d->prime_last) {
        d->prime_remaining = 0;
        d->prime_started = ts;
        d->prime_stable = 0;
    } else if (entered || (cooled && (changed || (gap && d->prime_stable >= JT_PRIME_STABLE)))) {
        d->prime_remaining = JT_PRIME_PERIODS;
        d->prime_started = ts;
        d->prime_stable = 0;
    }
    d->prime_last = ts;
    d->prime_config = cfg.prime_config;
    d->prime_sc = sc;
    if (d->prime_remaining) {
        --d->prime_remaining;
        return 1;
    }
    /* Only periods near 60 fps (12.5 to 22 ms) count towards a stable run. */
    if (elapsed < 12500000ull || elapsed > 22000000ull) d->prime_stable = 0;
    else if (d->prime_stable < JT_PRIME_STABLE) ++d->prime_stable;
    return 0;
}

/* Bounded producer pacing for explicitly capped, non-paired sources.
 * Complete the preceding receipt before publishing a newer slot. The
 * host can work on the next frame while the previous one is consumed.
 * This is a scheduling hint, never evidence of buffer identity. */
static int jt_before_publish(struct dev *d, VkQueue queue, const VkPresentInfoKHR *pi) {
    if (!at_get(&cfg.queue_next) || !pi || pi->swapchainCount != 1 ||
        !pi->pSwapchains || !pi->pSwapchains[0] || !pi->pImageIndices) return 0;
    struct jitter_queue_ack prior = {0};
    lock_take(&cfg.lock);
    long fps = at_get(&cfg.pace_fps), budget = at_get(&cfg.queue_us);
    int enabled = fps && budget && at_get(&cfg.queue_next) && !at_get(&cfg.pid_autoskipped) &&
                  at_get(&cfg.mode) == MODE_SPIRV && d->has_bda && d->active_mode != MODE_OFF;
    if (enabled && d->next_ack.seq && d->next_queue == queue && d->next_sc == pi->pSwapchains[0] &&
        d->next_fps == fps && d->next_budget == budget &&
        d->next_ack.seq == cfg.shm_seq && d->next_ack.frame == cfg.shm_buf.head_frame_idx &&
        d->next_ack.game_pid == cfg.shm_buf.game_pid && (cfg.shm_buf.flags & JITTER_SHM_FLAG_ACTIVE))
        prior = d->next_ack;
    int prime = jt_prime_step(d, enabled, pi->pSwapchains[0], prior);
    d->next_ack.seq = 0;
    lock_give(&cfg.lock);
    if (prior.seq) (void)wait_for_fold(prior);
    if (enabled) jt_pace(d, prime ? JT_PRIME_FPS : fps, 0);
    return enabled;
}

static void jt_defer(struct dev *d, VkQueue queue, const VkPresentInfoKHR *pi,
                     struct jitter_queue_ack request) {
    if (!request.seq || (pi->pResults && pi->pResults[0] != VK_SUCCESS &&
                         pi->pResults[0] != VK_SUBOPTIMAL_KHR)) return;
    lock_take(&cfg.lock);
    if (at_get(&cfg.queue_next) && cfg.shm_seq == request.seq &&
        cfg.shm_buf.head_frame_idx == request.frame && cfg.shm_buf.game_pid == request.game_pid &&
        (cfg.shm_buf.flags & JITTER_SHM_FLAG_ACTIVE)) {
        d->next_ack = request;
        d->next_queue = queue;
        d->next_sc = pi->pSwapchains[0];
        d->next_fps = at_get(&cfg.pace_fps);
        d->next_budget = at_get(&cfg.queue_us);
    }
    lock_give(&cfg.lock);
}
#endif

static VkResult VKAPI_CALL jt_QueuePresentKHR(VkQueue queue, const VkPresentInfoKHR *pi) {
    struct dev *d = dev_of(queue);
    struct jitter_queue_ack request = {0};
    struct jitter_queue_ack *ack = pi && pi->swapchainCount == 1 ? &request : NULL;
#ifndef _WIN32
    int deferred = 0;
#endif
    if (at_get(&cfg.step_on) == STEP_PRESENT) {
#ifndef _WIN32
        if (at_get(&cfg.queue_next)) {
            /* Work the game records or submits during the wait already
             * belongs to its next frame. Do not hold a lock while pacing. */
            struct closed_frame closed;
            lock_take(&cfg.lock);
            close_frame_held(d, NULL, &closed);
            lock_give(&cfg.lock);
            deferred = jt_before_publish(d, queue, pi);
            lock_take(&cfg.lock);
            publish_frame_held(d, &closed, ack);
            lock_give(&cfg.lock);
        } else
#endif
            on_frame_boundary(d, ack, NULL, pi);
    }
    VkResult r = d->present(queue, pi);
#ifndef _WIN32
    if ((r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) && pi && pi->swapchainCount == 1 &&
        at_get(&cfg.step_on) == STEP_PRESENT) {
        if (deferred) jt_defer(d, queue, pi, request);
        else {
            long advised = wait_for_fold(request);
            if (advised > 0) at_set(&d->tagged_ack, request.seq);
            long fps = at_get(&cfg.pace_fps);
            if (fps == 40 && at_get(&cfg.queue_feedback) &&
                advised > 25000 && advised <= JITTER_FEEDBACK_MAX_US)
                fps = 0; /* Pace just this present at the matched period. */
            jt_pace(d, fps, advised);
        }
    }
#endif
    return r;
}

static void collect_commands(struct dev *d, struct rendered *batch, VkCommandBuffer cb) {
    const struct cb_state *st = cb_get(d, cb, 0);
    if (st) merge_recording(batch, &st->recorded);
}

static void submitted_commands(struct dev *d, const struct rendered *batch) {
    if (at_get(&cfg.step_on) == STEP_SUBMIT) on_frame_boundary(d, NULL, batch, NULL);
    else if (batch->passes || batch->draws) {
        lock_take(&d->submit_lock);
        merge_recording(&d->submitted, batch);
        lock_give(&d->submit_lock);
    }
}

static VkResult VKAPI_CALL jt_QueueSubmit(VkQueue queue, uint32_t cnt, const VkSubmitInfo *submits, VkFence fence) {
    struct dev *d = dev_of(queue);
    /* Snapshot before calling the driver. Another CPU thread can observe
     * the signalled fence and start recycling the command buffers. */
    struct rendered batch = {0};
    for (uint32_t i = 0; i < cnt; ++i)
        for (uint32_t j = 0; j < submits[i].commandBufferCount; ++j)
            collect_commands(d, &batch, submits[i].pCommandBuffers[j]);
    VkResult r = d->queue_submit(queue, cnt, submits, fence);
    if (r == VK_SUCCESS && cnt) submitted_commands(d, &batch);
    return r;
}
static VkResult submit2_any(VkQueue queue, uint32_t cnt, const VkSubmitInfo2 *submits, VkFence fence, int khr) {
    struct dev *d = dev_of(queue);
    struct rendered batch = {0};
    for (uint32_t i = 0; i < cnt; ++i)
        for (uint32_t j = 0; j < submits[i].commandBufferInfoCount; ++j)
            collect_commands(d, &batch, submits[i].pCommandBufferInfos[j].commandBuffer);
    VkResult r = (khr ? d->queue_submit2_khr : d->queue_submit2)(queue, cnt, submits, fence);
    if (r == VK_SUCCESS && cnt) submitted_commands(d, &batch);
    return r;
}
static VkResult VKAPI_CALL jt_QueueSubmit2(VkQueue q, uint32_t c, const VkSubmitInfo2 *s, VkFence f) { return submit2_any(q, c, s, f, 0); }
static VkResult VKAPI_CALL jt_QueueSubmit2KHR(VkQueue q, uint32_t c, const VkSubmitInfo2 *s, VkFence f) { return submit2_any(q, c, s, f, 1); }

/* ---------------------------------------------------------------- device creation */

static int has_name(const char *const *names, uint32_t n, const char *name) {
    for (uint32_t i = 0; i < n; i++) if (names[i] && !strcmp(names[i], name)) return 1;
    return 0;
}

static int init_bda_buffer(struct inst *in, VkPhysicalDevice pd, struct dev *d) {
    if (!d->create_buf || !d->destroy_buf || !d->buf_mem_req || !d->alloc_mem || !d->free_mem ||
        !d->bind_buf_mem || !d->barrier || !d->update_buf || (!d->get_bda && !d->get_bda_khr))
        return 0;
    VkBufferCreateInfo bci;
    memset(&bci, 0, sizeof(bci));
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = 64;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (d->create_buf(d->handle, &bci, NULL, &d->bda_buf) != VK_SUCCESS) return 0;

    VkMemoryRequirements req;
    d->buf_mem_req(d->handle, d->bda_buf, &req);
    VkPhysicalDeviceMemoryProperties mp;
    memset(&mp, 0, sizeof(mp));
    if (in && in->mem_props) in->mem_props(pd, &mp);
    uint32_t mem_idx = UINT32_MAX;
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
        if ((req.memoryTypeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
            mem_idx = i; break;
        }
    }
    if (mem_idx == UINT32_MAX) {
        for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
            if (req.memoryTypeBits & (1u << i)) { mem_idx = i; break; }
    }
    if (mem_idx == UINT32_MAX) { d->destroy_buf(d->handle, d->bda_buf, NULL); d->bda_buf = VK_NULL_HANDLE; return 0; }

    VkMemoryAllocateFlagsInfo afi;
    memset(&afi, 0, sizeof(afi));
    afi.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO;
    afi.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
    VkMemoryAllocateInfo mai;
    memset(&mai, 0, sizeof(mai));
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.pNext = &afi;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = mem_idx;
    if (d->alloc_mem(d->handle, &mai, NULL, &d->bda_mem) != VK_SUCCESS) {
        d->destroy_buf(d->handle, d->bda_buf, NULL); d->bda_buf = VK_NULL_HANDLE; return 0;
    }
    if (d->bind_buf_mem(d->handle, d->bda_buf, d->bda_mem, 0) != VK_SUCCESS) {
        d->free_mem(d->handle, d->bda_mem, NULL); d->destroy_buf(d->handle, d->bda_buf, NULL);
        d->bda_mem = VK_NULL_HANDLE; d->bda_buf = VK_NULL_HANDLE; return 0;
    }
    VkBufferDeviceAddressInfo bai;
    memset(&bai, 0, sizeof(bai));
    bai.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
    bai.buffer = d->bda_buf;
    d->bda_addr = (d->get_bda ? d->get_bda : d->get_bda_khr)(d->handle, &bai);
    return d->bda_addr != 0 && !(d->bda_addr & 15u);
}

struct requested_features {
    VkBool32 tessellation, geometry;
    int bda_declared, bda_enabled, protected_queue;
};

/* ---- private copy of the application's feature list
 *
 * DXVK declares VkPhysicalDeviceVulkan12Features with bufferDeviceAddress
 * off. The caller's chain may be const, read-only or shared with another
 * thread's vkCreateDevice, so it is never written. Instead the chain up to
 * and including the last structure that declares the feature is copied into
 * one private block, the copies declaring the feature get it switched on,
 * and the last copy keeps pointing at the caller's own tail. A second
 * declaring structure cannot simply be prepended: a chain must not hold two
 * structures of one sType, nor VkPhysicalDeviceBufferDeviceAddressFeatures
 * beside VkPhysicalDeviceVulkan12Features (VUID-VkDeviceCreateInfo-pNext-02830).
 *
 * Copying a node needs its size, known only per sType: jitter_dci_sizes.h
 * (generated by gen_dci_sizes.py) lists the structures that may extend
 * VkDeviceCreateInfo: by sizeof where the NDK header defines them, and by
 * number with the registry's 64-bit layout for newer ones a current DXVK may
 * chain (maintenance7, Vulkan 1.4, ...). The loader's own nodes, which come first, are copied
 * too; the link node's copy carries the already advanced pLayerInfo, so
 * layers below advance the copy and the loader's node keeps pointing at the
 * next layer for a pass-through retry. A node of unknown size is never
 * guessed at: the copy is refused and the caller is told which sType. */
#include "jitter_dci_sizes.h"

#define DCI_ALIGN(n) (((n) + 15u) & ~(size_t)15u)

/* Size of a node in a VkDeviceCreateInfo chain, 0 if it is not known. */
static size_t dci_node_size(const VkBaseInStructure *s) {
    if (s->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO) {
        VkLayerFunction fn = ((const VkLayerDeviceCreateInfo *)s)->function;
        return (fn == VK_LAYER_LINK_INFO || fn == VK_LOADER_DATA_CALLBACK) ? sizeof(VkLayerDeviceCreateInfo) : 0;
    }
    for (size_t i = 0; i < sizeof(jt_dci_sizes) / sizeof(jt_dci_sizes[0]); i++)
        if (jt_dci_sizes[i].stype == (uint32_t)s->sType) return jt_dci_sizes[i].size;
    return 0;
}

static int declares_bda(const VkBaseInStructure *s) {
    return s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES ||
           s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES;
}

struct bda_copy_plan {
    const VkBaseInStructure *last; /* last node declaring bufferDeviceAddress */
    size_t bytes;                  /* private block size, 0 if not copyable */
    uint32_t bad_stype;            /* first node of unknown size */
    int bad_function;              /* its loader function, or -1 */
};

/* Returns 1 when every node up to the last declaring one has a known size. */
static int plan_bda_copy(const VkDeviceCreateInfo *ci, struct bda_copy_plan *p) {
    p->last = NULL; p->bytes = 0; p->bad_stype = 0; p->bad_function = -1;
    for (const VkBaseInStructure *s = (const VkBaseInStructure *)ci->pNext; s; s = s->pNext)
        if (declares_bda(s)) p->last = s;
    if (!p->last) return 0;
    size_t bytes = 0;
    for (const VkBaseInStructure *s = (const VkBaseInStructure *)ci->pNext;; s = s->pNext) {
        size_t n = dci_node_size(s);
        if (!n) {
            p->bad_stype = (uint32_t)s->sType;
            if (s->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO)
                p->bad_function = (int)((const VkLayerDeviceCreateInfo *)s)->function;
            return 0;
        }
        bytes += DCI_ALIGN(n);
        if (s == p->last) break;
    }
    p->bytes = bytes;
    return 1;
}

/* One malloc'd block holding the copied prefix; *head receives its first
 * node. Only the block is written. NULL on allocation failure or if the
 * chain no longer matches the plan. The caller frees the block once the
 * downstream vkCreateDevice has returned. */
static void *build_bda_copy(const VkDeviceCreateInfo *ci, const struct bda_copy_plan *p, const void **head) {
    if (!p->last || !p->bytes) return NULL;
    unsigned char *block = (unsigned char *)malloc(p->bytes);
    if (!block) return NULL;
    size_t at = 0;
    VkBaseOutStructure *prev = NULL;
    for (const VkBaseInStructure *s = (const VkBaseInStructure *)ci->pNext;; s = s->pNext) {
        size_t n = s ? dci_node_size(s) : 0;
        if (!n || at + DCI_ALIGN(n) > p->bytes) { free(block); return NULL; }
        VkBaseOutStructure *c = (VkBaseOutStructure *)(void *)(block + at);
        memcpy(c, s, n);
        at += DCI_ALIGN(n);
        if (c->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES)
            ((VkPhysicalDeviceVulkan12Features *)(void *)c)->bufferDeviceAddress = VK_TRUE;
        else if (c->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES)
            ((VkPhysicalDeviceBufferDeviceAddressFeatures *)(void *)c)->bufferDeviceAddress = VK_TRUE;
        if (prev) prev->pNext = c;
        else *head = c;
        prev = c;
        if (s == p->last) break; /* c->pNext still holds the caller's tail */
    }
    return block;
}

static struct requested_features requested_features(const VkDeviceCreateInfo *ci) {
    struct requested_features f = {0};
    if (ci->pEnabledFeatures) {
        f.tessellation = ci->pEnabledFeatures->tessellationShader;
        f.geometry = ci->pEnabledFeatures->geometryShader;
    }
    for (const VkBaseInStructure *s = (const VkBaseInStructure *)ci->pNext; s; s = s->pNext) {
        if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2) {
            f.tessellation = ((const VkPhysicalDeviceFeatures2 *)s)->features.tessellationShader;
            f.geometry = ((const VkPhysicalDeviceFeatures2 *)s)->features.geometryShader;
        } else if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES) {
            f.bda_declared = 1;
            f.bda_enabled = ((const VkPhysicalDeviceVulkan12Features *)s)->bufferDeviceAddress != VK_FALSE;
        } else if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES) {
            f.bda_declared = 1;
            f.bda_enabled = ((const VkPhysicalDeviceBufferDeviceAddressFeatures *)s)->bufferDeviceAddress != VK_FALSE;
        }
    }
    for (uint32_t i = 0; i < ci->queueCreateInfoCount; i++)
        if (ci->pQueueCreateInfos[i].flags & VK_DEVICE_QUEUE_CREATE_PROTECTED_BIT) f.protected_queue = 1;
    return f;
}

static VkResult VKAPI_CALL jt_CreateDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *alloc, VkDevice *out) {
    VkLayerDeviceCreateInfo *link = (VkLayerDeviceCreateInfo *)ci->pNext;
    while (link && !(link->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO && link->function == VK_LAYER_LINK_INFO))
        link = (VkLayerDeviceCreateInfo *)link->pNext;
    if (!link) return VK_ERROR_INITIALIZATION_FAILED;
    PFN_vkGetInstanceProcAddr gipa = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    PFN_vkGetDeviceProcAddr gdpa = link->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    link->u.pLayerInfo = link->u.pLayerInfo->pNext;
    VkLayerDeviceLink *after = link->u.pLayerInfo;
    struct inst *in = inst_of(pd);
    PFN_vkCreateDevice next_create = (PFN_vkCreateDevice)gipa(in ? in->handle : VK_NULL_HANDLE, "vkCreateDevice");
    if (!next_create && in && in->handle) next_create = (PFN_vkCreateDevice)gipa(VK_NULL_HANDLE, "vkCreateDevice");
    if (!next_create) return VK_ERROR_INITIALIZATION_FAILED;
    settings_init();

    VkPhysicalDeviceProperties props;
    memset(&props, 0, sizeof(props));
    if (in && in->props) in->props(pd, &props);
    uint32_t api = in ? (in->api < props.apiVersion ? in->api : props.apiVersion) : VK_API_VERSION_1_0;
    int req_mode = (int)at_get(&cfg.mode);
    struct requested_features app = requested_features(ci);

    /* Query device extensions + features/properties for BDA and sample_locations */
    int dev_has_sl_ext = 0, dev_has_bda_ext = 0, dev_has_sl_1x = 0, dev_has_bda_feat = 0;
    if (in && in->dev_exts) {
        uint32_t n = 0;
        in->dev_exts(pd, NULL, &n, NULL);
        VkExtensionProperties *list = (VkExtensionProperties *)calloc(n ? n : 1, sizeof(*list));
        if (list && in->dev_exts(pd, NULL, &n, list) >= 0) {
            for (uint32_t i = 0; i < n; i++) {
                if (!strcmp(list[i].extensionName, VK_EXT_SAMPLE_LOCATIONS_EXTENSION_NAME)) dev_has_sl_ext = 1;
                if (!strcmp(list[i].extensionName, VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME)) dev_has_bda_ext = 1;
            }
        }
        free(list);
    }
    if (in && in->props2 && dev_has_sl_ext) {
        VkPhysicalDeviceSampleLocationsPropertiesEXT slp;
        memset(&slp, 0, sizeof(slp));
        slp.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLE_LOCATIONS_PROPERTIES_EXT;
        VkPhysicalDeviceProperties2 p2;
        memset(&p2, 0, sizeof(p2));
        p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        p2.pNext = &slp;
        in->props2(pd, &p2);
        if ((slp.sampleLocationSampleCounts & VK_SAMPLE_COUNT_1_BIT) && slp.variableSampleLocations)
            dev_has_sl_1x = 1;
    }
    if (in && in->features2 && (api >= VK_API_VERSION_1_2 || dev_has_bda_ext)) {
        VkPhysicalDeviceBufferDeviceAddressFeatures bdaf;
        memset(&bdaf, 0, sizeof(bdaf));
        bdaf.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES;
        VkPhysicalDeviceFeatures2 f2;
        memset(&f2, 0, sizeof(f2));
        f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        f2.pNext = &bdaf;
        in->features2(pd, &f2);
        if (bdaf.bufferDeviceAddress) dev_has_bda_feat = 1;
    }

    /* The caller's pNext chain can be read-only or shared with another
     * device. Never cast away const: a feature the application declared and
     * left off is switched on only in a private copy of its feature list. */
    const char *bda_skip = NULL;
    char bda_why[160];
    struct bda_copy_plan bda_plan = {0};
    int bda_copy = 0;
    /* Each reason has its number for the state file, beside its log text. */
    int bda_code = 0, why_code = 0, why_mode = MODE_SPIRV;
    if (!dev_has_bda_feat) { bda_skip = "device lacks bufferDeviceAddress"; bda_code = JT_WHY_NO_BDA; }
    else if (app.bda_declared && !app.bda_enabled && !plan_bda_copy(ci, &bda_plan)) {
        if (bda_plan.bad_function >= 0)
            jt_snprintf(bda_why, sizeof(bda_why), "bufferDeviceAddress disabled by application; feature list not copyable "
                        "(structure type %u, loader function %d)", (unsigned)bda_plan.bad_stype, bda_plan.bad_function);
        else
            jt_snprintf(bda_why, sizeof(bda_why), "bufferDeviceAddress disabled by application; feature list not copyable "
                        "(structure type %u)", (unsigned)bda_plan.bad_stype);
        bda_skip = bda_why;
        bda_code = JT_WHY_APP_FEATURES;
    }
    else if (app.protected_queue) { bda_skip = "protected queue requested"; bda_code = JT_WHY_PROTECTED; }
    else if (has_name(ci->ppEnabledExtensionNames, ci->enabledExtensionCount, VK_EXT_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME)) {
        bda_skip = "legacy buffer address extension enabled";
        bda_code = JT_WHY_LEGACY_BDA;
    }
    if (!bda_skip && app.bda_declared && !app.bda_enabled) bda_copy = 1;

    int active_mode = req_mode;
    int armed = (int)at_get(&cfg.arm);
    const char *why = NULL;
    if (req_mode == MODE_OFF && armed) {
        active_mode = bda_skip ? MODE_VIEWPORT : MODE_SPIRV;
    } else if (req_mode == MODE_SAMPLELOC && !dev_has_sl_1x) {
        active_mode = MODE_OFF;
        why = dev_has_sl_ext ? "device sampleLocationSampleCounts omits VK_SAMPLE_COUNT_1_BIT (or variableSampleLocations=false)"
                             : "device lacks VK_EXT_sample_locations";
        why_code = dev_has_sl_ext ? JT_WHY_NO_SL_1X : JT_WHY_NO_SL_EXT;
        why_mode = MODE_SAMPLELOC;
    } else if (req_mode == MODE_SPIRV && bda_skip) {
        active_mode = MODE_OFF;
        why = bda_skip;
        why_code = bda_code;
    }
    if (active_mode == MODE_SPIRV) armed = 1;

    /* Modify VkDeviceCreateInfo if needed for sampleloc or spirv */
    VkResult r = VK_ERROR_INITIALIZATION_FAILED;
    int created = 0, used_copy = 0;
    if (active_mode == MODE_SAMPLELOC || active_mode == MODE_SPIRV) {
        uint32_t n = ci->enabledExtensionCount;
        const char **names = (const char **)malloc((n + 2) * sizeof(char *));
        const void *copy_head = NULL;
        void *chain_copy = NULL;
        int want_copy = active_mode == MODE_SPIRV && bda_copy;
        if (names && want_copy) chain_copy = build_bda_copy(ci, &bda_plan, &copy_head);
        if (names && (!want_copy || chain_copy)) {
            for (uint32_t i = 0; i < n; i++) names[i] = ci->ppEnabledExtensionNames[i];
            uint32_t m = n;
            VkDeviceCreateInfo mine = *ci;
            VkPhysicalDeviceBufferDeviceAddressFeatures add_bda;
            memset(&add_bda, 0, sizeof(add_bda));
            add_bda.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES;
            add_bda.bufferDeviceAddress = VK_TRUE;

            if (active_mode == MODE_SAMPLELOC) {
                if (!has_name(names, m, VK_EXT_SAMPLE_LOCATIONS_EXTENSION_NAME))
                    names[m++] = VK_EXT_SAMPLE_LOCATIONS_EXTENSION_NAME;
            } else if (active_mode == MODE_SPIRV) {
                if (api < VK_API_VERSION_1_2 && !has_name(names, m, VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME))
                    names[m++] = VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME;
                if (!app.bda_declared) { add_bda.pNext = (void *)mine.pNext; mine.pNext = &add_bda; }
                else if (chain_copy) mine.pNext = copy_head;
            }
            mine.enabledExtensionCount = m;
            mine.ppEnabledExtensionNames = names;
            r = next_create(pd, &mine, alloc, out);
            int copied = chain_copy != NULL;
            free(names);
            free(chain_copy);
            if (r == VK_SUCCESS) { created = 1; used_copy = copied; }
            else {
                jlog("%s: vkCreateDevice failed with mode=%s (VkResult %d); passing through", props.deviceName, mode_name(active_mode), (int)r);
                /* Lower layers advanced only the link node they were given:
                 * the private copy's, or the loader's own one. Either way the
                 * loader's node must point at the next layer again. */
                link->u.pLayerInfo = after;
                why_mode = active_mode;
                active_mode = MODE_OFF;
                why = "vkCreateDevice rejected injected features";
                why_code = JT_WHY_REJECTED;
            }
        } else {
            free(names);
            free(chain_copy);
            why_mode = active_mode;
            active_mode = MODE_OFF;
            why = "feature list allocation failed";
            why_code = JT_WHY_NO_MEMORY;
        }
    }
    if (!created) r = next_create(pd, ci, alloc, out);
    if (r != VK_SUCCESS) return r;

    struct dev *d = (struct dev *)calloc(1, sizeof(*d));
    if (!d) {
        PFN_vkDestroyDevice destroy = (PFN_vkDestroyDevice)gdpa(*out, "vkDestroyDevice");
        if (destroy) destroy(*out, alloc);
        *out = VK_NULL_HANDLE;
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    d->key = key_of(*out);
    d->handle = *out;
    d->gdpa = gdpa;
    d->active_mode = active_mode;
    d->armed = armed;
    d->has_sampleloc_1x = (active_mode == MODE_SAMPLELOC && dev_has_sl_1x);
    d->vp_min = props.limits.viewportBoundsRange[0];
    d->vp_max = props.limits.viewportBoundsRange[1];
    d->has_bda = (active_mode == MODE_SPIRV && dev_has_bda_feat);
    d->bda_stages = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
    if (app.tessellation) d->bda_stages |= VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT;
    if (app.geometry) d->bda_stages |= VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT;

#define GET(field, name) do { PFN_vkVoidFunction _fn = d->gdpa(d->handle, name); memcpy(&d->field, &_fn, sizeof(_fn)); } while (0)
    GET(destroy, "vkDestroyDevice");
    GET(create_img, "vkCreateImage");
    GET(create_view, "vkCreateImageView");
    GET(destroy_view, "vkDestroyImageView");
    GET(create_sc, "vkCreateSwapchainKHR");
    GET(get_sc_images, "vkGetSwapchainImagesKHR");
    GET(destroy_sc, "vkDestroySwapchainKHR");
    GET(create_fb, "vkCreateFramebuffer");
    GET(destroy_fb, "vkDestroyFramebuffer");
    GET(create_rp, "vkCreateRenderPass");
    GET(create_rp2, "vkCreateRenderPass2");
    GET(create_rp2_khr, "vkCreateRenderPass2KHR");
    GET(destroy_rp, "vkDestroyRenderPass");
    GET(create_sm, "vkCreateShaderModule");
    GET(destroy_sm, "vkDestroyShaderModule");
    GET(create_gp, "vkCreateGraphicsPipelines");
    GET(destroy_pipe, "vkDestroyPipeline");
    GET(alloc_cbs, "vkAllocateCommandBuffers");
    GET(begin_cb, "vkBeginCommandBuffer");
    GET(free_cbs, "vkFreeCommandBuffers");
    GET(destroy_pool, "vkDestroyCommandPool");
    GET(begin_rendering, "vkCmdBeginRendering");
    GET(begin_rendering_khr, "vkCmdBeginRenderingKHR");
    GET(end_rendering, "vkCmdEndRendering");
    GET(end_rendering_khr, "vkCmdEndRenderingKHR");
    GET(execute, "vkCmdExecuteCommands");
    GET(begin_rp, "vkCmdBeginRenderPass");
    GET(begin_rp2, "vkCmdBeginRenderPass2");
    GET(begin_rp2_khr, "vkCmdBeginRenderPass2KHR");
    GET(end_rp, "vkCmdEndRenderPass");
    GET(end_rp2, "vkCmdEndRenderPass2");
    GET(end_rp2_khr, "vkCmdEndRenderPass2KHR");
    GET(bind_pipe, "vkCmdBindPipeline");
#ifdef VK_EXT_shader_object
    GET(bind_shaders, "vkCmdBindShadersEXT");
#endif
    GET(set_vp, "vkCmdSetViewport");
    GET(set_vp_cnt, "vkCmdSetViewportWithCount");
    GET(set_vp_cnt_ext, "vkCmdSetViewportWithCountEXT");
    GET(set_depth_test, "vkCmdSetDepthTestEnable");
    GET(set_depth_test_ext, "vkCmdSetDepthTestEnableEXT");
    GET(set_depth_write, "vkCmdSetDepthWriteEnable");
    GET(set_depth_write_ext, "vkCmdSetDepthWriteEnableEXT");
    GET(set_sl, "vkCmdSetSampleLocationsEXT");
    GET(update_buf, "vkCmdUpdateBuffer");
    GET(barrier, "vkCmdPipelineBarrier");
    GET(draw, "vkCmdDraw");
    GET(draw_idx, "vkCmdDrawIndexed");
    GET(draw_ind, "vkCmdDrawIndirect");
    GET(draw_idx_ind, "vkCmdDrawIndexedIndirect");
    GET(draw_ind_cnt, "vkCmdDrawIndirectCount");
    GET(draw_ind_cnt_khr, "vkCmdDrawIndirectCountKHR");
    GET(draw_idx_ind_cnt, "vkCmdDrawIndexedIndirectCount");
    GET(draw_idx_ind_cnt_khr, "vkCmdDrawIndexedIndirectCountKHR");
    GET(queue_submit, "vkQueueSubmit");
    GET(queue_submit2, "vkQueueSubmit2");
    GET(queue_submit2_khr, "vkQueueSubmit2KHR");
    GET(present, "vkQueuePresentKHR");
    GET(create_buf, "vkCreateBuffer");
    GET(destroy_buf, "vkDestroyBuffer");
    GET(buf_mem_req, "vkGetBufferMemoryRequirements");
    GET(alloc_mem, "vkAllocateMemory");
    GET(free_mem, "vkFreeMemory");
    GET(bind_buf_mem, "vkBindBufferMemory");
    if (api >= VK_API_VERSION_1_2) GET(get_bda, "vkGetBufferDeviceAddress");
    GET(get_bda_khr, "vkGetBufferDeviceAddressKHR");
#undef GET

    if (d->active_mode == MODE_SPIRV) {
        if (!init_bda_buffer(in, pd, d)) {
            d->has_bda = 0;
            d->active_mode = MODE_OFF;
            why = "failed to allocate BDA uniform buffer";
            why_code = JT_WHY_NO_BUFFER;
        }
    } else if (d->active_mode == MODE_SAMPLELOC && !d->set_sl) {
        d->has_sampleloc_1x = 0;
        d->active_mode = MODE_OFF;
        why = "vkCmdSetSampleLocationsEXT missing";
        why_code = JT_WHY_NO_SL_CALL;
        why_mode = MODE_SAMPLELOC;
    }
    /* A device that came up in the layer's viewport form because SPIR-V was
     * refused keeps that reason for a later mode=spirv. */
    d->why = why_code ? why_code : bda_code;
    d->why_mode = why_mode;

    lock_take(&table_lock);
    int slot = -1;
    for (int i = 0; i < MAX_DEVICES; i++) if (!devices[i].value) { set_device_slot(i, d); slot = i; break; }
    lock_give(&table_lock);
    if (slot < 0) {
        /* Returning a device without dispatch storage would let the loader
         * retrieve hooks that cannot resolve their downstream functions. */
        if (d->bda_buf) d->destroy_buf(*out, d->bda_buf, NULL);
        if (d->bda_mem) d->free_mem(*out, d->bda_mem, NULL);
        d->destroy(*out, alloc);
        free(d);
        *out = VK_NULL_HANDLE;
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }

    if (d->active_mode != MODE_OFF) {
        /* Say which way bufferDeviceAddress was obtained, or why the
         * layer's own automatic form fell back from spirv to viewport. */
        const char *note = "", *reason = "";
        if (d->active_mode == MODE_SPIRV && used_copy) note = " bda-feature=private-copy";
        else if (d->active_mode == MODE_VIEWPORT && req_mode == MODE_OFF && bda_skip) { note = " spirv-skipped: "; reason = bda_skip; }
        jlog("%s: ACTIVE mode=%s pat=%s (Vulkan %u.%u.%u, vpSubPixelBits=%u, sl1x=%d, bda=0x%llx)%s%s",
             props.deviceName, mode_name(d->active_mode), pat_name((int)at_get(&cfg.pattern)),
             VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion), VK_API_VERSION_PATCH(props.apiVersion),
             props.limits.viewportSubPixelBits, d->has_sampleloc_1x, (unsigned long long)d->bda_addr, note, reason);
    } else {
        jlog("%s: OFF (%s)", props.deviceName, why ? why : "mode=off");
    }
#ifndef _WIN32
    lock_take(&cfg.lock);
    state_note(d);
    lock_give(&cfg.lock);
#endif
    return r;
}

static void VKAPI_CALL jt_DestroyDevice(VkDevice device, const VkAllocationCallbacks *alloc) {
    if (!device) return;
    struct dev *d = dev_of(device);
    if (!d) return;
    for (uint32_t i = 0; i < d->variants.cap; ++i) {
        uint64_t key = d->variants.keys[i];
        if (key && key != TOMB) {
            struct shader_variant *v = (struct shader_variant *)(uintptr_t)d->variants.vals[i];
            d->destroy_sm(device, v->module, NULL);
        }
    }
    map_free_ptrs(&d->variants);
    map_free(&d->frag_discard);
    for (uint32_t i = 0; i < d->unpatched_libs.cap; ++i) {
        uint64_t key = d->unpatched_libs.keys[i];
        if (key && key != TOMB) {
            VkPipeline u = (VkPipeline)(uintptr_t)d->unpatched_libs.vals[i];
            if (u && d->destroy_pipe) d->destroy_pipe(device, u, NULL);
        }
    }
    map_free(&d->unpatched_libs);
    if (d->bda_buf && d->destroy_buf) d->destroy_buf(device, d->bda_buf, NULL);
    if (d->bda_mem && d->free_mem) d->free_mem(device, d->bda_mem, NULL);
    PFN_vkDestroyDevice destroy = d->destroy;
    lock_take(&table_lock);
    for (int i = 0; i < MAX_DEVICES; i++) if (devices[i].value == d) set_device_slot(i, NULL);
    lock_give(&table_lock);
    map_free(&d->views); map_free(&d->images); map_free(&d->fbs); map_free(&d->rps);
    map_free_ptrs(&d->pipes); map_free_ptrs(&d->cbs);
    free(d);
    destroy(device, alloc);
}

/* ---------------------------------------------------------------- instance & dispatch */

static VkResult VKAPI_CALL jt_CreateInstance(const VkInstanceCreateInfo *ci, const VkAllocationCallbacks *alloc, VkInstance *out) {
    VkLayerInstanceCreateInfo *link = (VkLayerInstanceCreateInfo *)ci->pNext;
    while (link && !(link->sType == VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO && link->function == VK_LAYER_LINK_INFO))
        link = (VkLayerInstanceCreateInfo *)link->pNext;
    if (!link) return VK_ERROR_INITIALIZATION_FAILED;
    PFN_vkGetInstanceProcAddr gipa = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    link->u.pLayerInfo = link->u.pLayerInfo->pNext;
    PFN_vkCreateInstance next_create = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
    if (!next_create) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = next_create(ci, alloc, out);
    if (r != VK_SUCCESS) return r;
    settings_init();
    struct inst in;
    memset(&in, 0, sizeof(in));
    in.key = key_of(*out);
    in.handle = *out;
    in.api = ci->pApplicationInfo && ci->pApplicationInfo->apiVersion ? ci->pApplicationInfo->apiVersion : VK_API_VERSION_1_0;
    in.gipa = gipa;
    in.destroy = (PFN_vkDestroyInstance)gipa(*out, "vkDestroyInstance");
    int has_gp2 = (in.api >= VK_API_VERSION_1_1) ||
                  has_name(ci->ppEnabledExtensionNames, ci->enabledExtensionCount, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
    in.features2 = has_gp2 ? (PFN_vkGetPhysicalDeviceFeatures2)gipa(*out, in.api >= VK_API_VERSION_1_1 ? "vkGetPhysicalDeviceFeatures2" : "vkGetPhysicalDeviceFeatures2KHR") : NULL;
    in.props = (PFN_vkGetPhysicalDeviceProperties)gipa(*out, "vkGetPhysicalDeviceProperties");
    in.props2 = has_gp2 ? (PFN_vkGetPhysicalDeviceProperties2)gipa(*out, in.api >= VK_API_VERSION_1_1 ? "vkGetPhysicalDeviceProperties2" : "vkGetPhysicalDeviceProperties2KHR") : NULL;
    in.mem_props = (PFN_vkGetPhysicalDeviceMemoryProperties)gipa(*out, "vkGetPhysicalDeviceMemoryProperties");
    in.dev_exts = (PFN_vkEnumerateDeviceExtensionProperties)gipa(*out, "vkEnumerateDeviceExtensionProperties");
    int slot = -1;
    lock_take(&table_lock);
    for (int i = 0; i < MAX_INSTANCES; i++) if (!instances[i].handle) { instances[i] = in; slot = i; break; }
    lock_give(&table_lock);
    if (slot < 0) {
        in.destroy(*out, alloc);
        *out = VK_NULL_HANDLE;
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    return r;
}

static void VKAPI_CALL jt_DestroyInstance(VkInstance instance, const VkAllocationCallbacks *alloc) {
    if (!instance) return;
    struct inst *in = inst_of(instance);
    if (!in) return;
    PFN_vkDestroyInstance destroy = in->destroy;
    lock_take(&table_lock);
    memset(in, 0, sizeof(*in));
    lock_give(&table_lock);
    destroy(instance, alloc);
}

struct hook { const char *name; PFN_vkVoidFunction fn; };
static PFN_vkVoidFunction VKAPI_CALL jt_GetDeviceProcAddr(VkDevice device, const char *name);
static PFN_vkVoidFunction VKAPI_CALL jt_GetInstanceProcAddr(VkInstance instance, const char *name);

static const struct hook device_hooks[] = {
    { "vkCreateImage", (PFN_vkVoidFunction)jt_CreateImage },
    { "vkCreateImageView", (PFN_vkVoidFunction)jt_CreateImageView },
    { "vkDestroyImageView", (PFN_vkVoidFunction)jt_DestroyImageView },
    { "vkCreateSwapchainKHR", (PFN_vkVoidFunction)jt_CreateSwapchainKHR },
    { "vkGetSwapchainImagesKHR", (PFN_vkVoidFunction)jt_GetSwapchainImagesKHR },
    { "vkDestroySwapchainKHR", (PFN_vkVoidFunction)jt_DestroySwapchainKHR },
    { "vkCreateFramebuffer", (PFN_vkVoidFunction)jt_CreateFramebuffer },
    { "vkDestroyFramebuffer", (PFN_vkVoidFunction)jt_DestroyFramebuffer },
    { "vkCreateRenderPass", (PFN_vkVoidFunction)jt_CreateRenderPass },
    { "vkCreateRenderPass2", (PFN_vkVoidFunction)jt_CreateRenderPass2 },
    { "vkCreateRenderPass2KHR", (PFN_vkVoidFunction)jt_CreateRenderPass2KHR },
    { "vkDestroyRenderPass", (PFN_vkVoidFunction)jt_DestroyRenderPass },
    { "vkCreateShaderModule", (PFN_vkVoidFunction)jt_CreateShaderModule },
    { "vkDestroyShaderModule", (PFN_vkVoidFunction)jt_DestroyShaderModule },
    { "vkCreateGraphicsPipelines", (PFN_vkVoidFunction)jt_CreateGraphicsPipelines },
    { "vkDestroyPipeline", (PFN_vkVoidFunction)jt_DestroyPipeline },
    { "vkAllocateCommandBuffers", (PFN_vkVoidFunction)jt_AllocateCommandBuffers },
    { "vkBeginCommandBuffer", (PFN_vkVoidFunction)jt_BeginCommandBuffer },
    { "vkFreeCommandBuffers", (PFN_vkVoidFunction)jt_FreeCommandBuffers },
    { "vkDestroyCommandPool", (PFN_vkVoidFunction)jt_DestroyCommandPool },
    { "vkCmdBeginRendering", (PFN_vkVoidFunction)jt_CmdBeginRendering },
    { "vkCmdBeginRenderingKHR", (PFN_vkVoidFunction)jt_CmdBeginRenderingKHR },
    { "vkCmdEndRendering", (PFN_vkVoidFunction)jt_CmdEndRendering },
    { "vkCmdEndRenderingKHR", (PFN_vkVoidFunction)jt_CmdEndRenderingKHR },
    { "vkCmdExecuteCommands", (PFN_vkVoidFunction)jt_CmdExecuteCommands },
    { "vkCmdBeginRenderPass", (PFN_vkVoidFunction)jt_CmdBeginRenderPass },
    { "vkCmdBeginRenderPass2", (PFN_vkVoidFunction)jt_CmdBeginRenderPass2 },
    { "vkCmdBeginRenderPass2KHR", (PFN_vkVoidFunction)jt_CmdBeginRenderPass2KHR },
    { "vkCmdEndRenderPass", (PFN_vkVoidFunction)jt_CmdEndRenderPass },
    { "vkCmdEndRenderPass2", (PFN_vkVoidFunction)jt_CmdEndRenderPass2 },
    { "vkCmdEndRenderPass2KHR", (PFN_vkVoidFunction)jt_CmdEndRenderPass2KHR },
    { "vkCmdBindPipeline", (PFN_vkVoidFunction)jt_CmdBindPipeline },
#ifdef VK_EXT_shader_object
    { "vkCmdBindShadersEXT", (PFN_vkVoidFunction)jt_CmdBindShadersEXT },
#endif
    { "vkCmdSetViewport", (PFN_vkVoidFunction)jt_CmdSetViewport },
    { "vkCmdSetViewportWithCount", (PFN_vkVoidFunction)jt_CmdSetViewportWithCount },
    { "vkCmdSetViewportWithCountEXT", (PFN_vkVoidFunction)jt_CmdSetViewportWithCountEXT },
    { "vkCmdSetDepthTestEnable", (PFN_vkVoidFunction)jt_CmdSetDepthTestEnable },
    { "vkCmdSetDepthTestEnableEXT", (PFN_vkVoidFunction)jt_CmdSetDepthTestEnableEXT },
    { "vkCmdSetDepthWriteEnable", (PFN_vkVoidFunction)jt_CmdSetDepthWriteEnable },
    { "vkCmdSetDepthWriteEnableEXT", (PFN_vkVoidFunction)jt_CmdSetDepthWriteEnableEXT },
    { "vkCmdDraw", (PFN_vkVoidFunction)jt_CmdDraw },
    { "vkCmdDrawIndexed", (PFN_vkVoidFunction)jt_CmdDrawIndexed },
    { "vkCmdDrawIndirect", (PFN_vkVoidFunction)jt_CmdDrawIndirect },
    { "vkCmdDrawIndexedIndirect", (PFN_vkVoidFunction)jt_CmdDrawIndexedIndirect },
    { "vkCmdDrawIndirectCount", (PFN_vkVoidFunction)jt_CmdDrawIndirectCount },
    { "vkCmdDrawIndirectCountKHR", (PFN_vkVoidFunction)jt_CmdDrawIndirectCountKHR },
    { "vkCmdDrawIndexedIndirectCount", (PFN_vkVoidFunction)jt_CmdDrawIndexedIndirectCount },
    { "vkCmdDrawIndexedIndirectCountKHR", (PFN_vkVoidFunction)jt_CmdDrawIndexedIndirectCountKHR },
    { "vkQueueSubmit", (PFN_vkVoidFunction)jt_QueueSubmit },
    { "vkQueueSubmit2", (PFN_vkVoidFunction)jt_QueueSubmit2 },
    { "vkQueueSubmit2KHR", (PFN_vkVoidFunction)jt_QueueSubmit2KHR },
    { "vkQueuePresentKHR", (PFN_vkVoidFunction)jt_QueuePresentKHR },
};

static PFN_vkVoidFunction find_hook(const struct hook *hooks, size_t n, const char *name) {
    for (size_t i = 0; i < n; i++) if (!strcmp(hooks[i].name, name)) return hooks[i].fn;
    return NULL;
}
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static PFN_vkVoidFunction VKAPI_CALL jt_GetDeviceProcAddr(VkDevice device, const char *name) {
    if (!name) return NULL;
    if (!strcmp(name, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)jt_GetDeviceProcAddr;
    if (!device) return NULL;
    struct dev *d = dev_of(device);
    if (!d) return NULL;
    PFN_vkVoidFunction next = d->gdpa(device, name);
    if (!strcmp(name, "vkDestroyDevice")) return (PFN_vkVoidFunction)jt_DestroyDevice;
    if (!next) return NULL;
    /* A game can use the explicit pacing option even when SPIR-V is
     * unsupported. Preserve the counter for the in-app diagnostic. */
    if (d->active_mode == MODE_OFF && !(d->armed && !strcmp(name, "vkQueuePresentKHR"))) return next;
    PFN_vkVoidFunction mine = find_hook(device_hooks, COUNT(device_hooks), name);
    return mine ? mine : next;
}

static PFN_vkVoidFunction VKAPI_CALL jt_GetInstanceProcAddr(VkInstance instance, const char *name) {
    if (!name) return NULL;
    if (!strcmp(name, "vkGetInstanceProcAddr")) return (PFN_vkVoidFunction)jt_GetInstanceProcAddr;
    if (!strcmp(name, "vkCreateInstance")) return (PFN_vkVoidFunction)jt_CreateInstance;
    if (!strcmp(name, "vkCreateDevice")) return (PFN_vkVoidFunction)jt_CreateDevice;
    if (!strcmp(name, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)jt_GetDeviceProcAddr;
    if (!instance) return NULL;
    struct inst *in = inst_of(instance);
    if (!in) return NULL;
    if (!strcmp(name, "vkDestroyInstance")) return (PFN_vkVoidFunction)jt_DestroyInstance;
    if (!strcmp(name, "vkDestroyDevice")) return (PFN_vkVoidFunction)jt_DestroyDevice;
    PFN_vkVoidFunction next = in->gipa(instance, name);
    PFN_vkVoidFunction mine = next ? find_hook(device_hooks, COUNT(device_hooks), name) : NULL;
    return mine ? mine : next;
}

EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance, const char *name) {
    return jt_GetInstanceProcAddr(instance, name);
}
EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice device, const char *name) {
    return jt_GetDeviceProcAddr(device, name);
}
EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *v) {
    if (!v || v->sType != LAYER_NEGOTIATE_INTERFACE_STRUCT) return VK_ERROR_INITIALIZATION_FAILED;
    if (v->loaderLayerInterfaceVersion > 2) v->loaderLayerInterfaceVersion = 2;
    if (v->loaderLayerInterfaceVersion >= 2) {
        v->pfnGetInstanceProcAddr = jt_GetInstanceProcAddr;
        v->pfnGetDeviceProcAddr = jt_GetDeviceProcAddr;
        v->pfnGetPhysicalDeviceProcAddr = NULL;
    }
    return VK_SUCCESS;
}
