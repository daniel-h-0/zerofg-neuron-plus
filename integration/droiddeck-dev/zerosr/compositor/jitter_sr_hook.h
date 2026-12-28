/*
 * jitter_sr_hook.h — ZeroSR in DroidDeck's effects_chain.c: jitter-aware temporal super-resolution
 * (the accumulator of jsr_acc.h, or the older four-phase resolve), the Grid network on the GPU or the
 * NPU, the probe that checks the jitter labels against the picture, and a raw frame dumper.
 * The patches droiddeck-*-jitter-sr.patch put it into the DroidDeck commits they name; the one for
 * c83d4bc also fits 8283f43.
 *
 * Included as static-only helpers inside effects_chain.c so zero extra dynamic
 * symbols are exported (100% ABI parity with stock libdroiddeckwayland.so).
 *
 * Control file (hot-reloaded every 250 ms via stat mtime):
 *   ZERO_ROOT "compositor.conf" (zero_transport.h); in regular DroidDeck with Zero Lab that is
 *   /data/user/0/com.droiddeck.launcher/files/zero-lab-02/compositor.conf, in the DroidDeck Zero app
 *   and in developer builds files/jitter-trial/compositor.conf
 *
 * Keys: zerosr/SETTINGS.md in the workspace has them, with their defaults. What is not said there:
 *   commit_phase=0|1    (require a tagged, drawn source, see TEMPORAL.md)
 *   pipeline_cache=0|1|fg      (off, all effects, qualified GPU ZeroFG only)
 *   post_motion=0|1     (registered motion trial for continuous RGSS4, default 0)
 *   same_source=0|1      (paired Early only, hold up to 6.2 ms for this source)
 *   fold_priority=0|1|2  (trial, same_source only, yield FG to a submitted or imminent fold)
 *   fold_budget_us=6200|8300|10400|12500|14600 (trial, same_source only)
 *   async_source=0|1     (same_source only, let a timeline release the queued tail)
 *   early_fold=0|1       (paired only, let HTP start after the luma fold, default 0)
 *   temporal_detail=0|1  (thin-edge filter of the four-phase resolve when locked, default 1. Where that
 *                         resolve is in use it also turns off the frame matching of Adaptive Lite pacing)
 *   phase_lag=0..3       (label every picture with the jitter of N frames earlier, default 0; anything else
 *                         turns off the probe's own search for that lag)
 *   sigma_inv=7.0        (radial kernel sharpness in src px^-2)
 *   static_thresh=0.008  (State 1 static/HUD cross-phase threshold)
 *   motion_lo=0.012      (State 2->3 same-phase motion start threshold)
 *   motion_hi=0.032      (State 2->3 full single-frame motion threshold)
 *   cam_lo=0.22 cam_hi=0.38 (whole-screen camera motion: gate start and full; cam_lo=1.5 or more turns it off)
 *   dump_burst=0|1       (1 = keep up to 64 consecutive inputs in memory and write them after the last,
 *                         with their labels, no outputs: a plain dump stalls the queue at every frame,
 *                         and the game then runs ahead of its labels in a way it does not in play)
 */
#ifndef THOR_JITTER_SR_HOOK_H
#define THOR_JITTER_SR_HOOK_H

#include <fcntl.h>
#include <math.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "framegen_neuron.h"
#include "jitter_shm.h"
#include "jitter_sequence.h"
#include "jitter_verify.h"
#include "grid_weights.h"
static VkPipeline jsr_single_pipeline(VkShaderModule, const uint32_t *, size_t,
                                      VkRenderPass, const char *, VkPipelineLayout);
#include "zsr_spatial.h"
#include "grid_first_frag.h"
#include "grid_hidden_frag.h"
#include "grid_head15_comp.h"
#include "grid_head20_comp.h"
#include "grid_continuous.h"
#include "grid_continuous_comp.h"
#include "jitter_motion_frag.h"
#include "jitter_cam_frag.h"
#include "jitter_sr_frag.h"
#include "jitter_detail_frag.h"
#include "jitter_spatial_frag.h"
#include "jitter_scene_frag.h"

/* Eight motion taps plus the incoming HTP fold. */
#define JSR_HIST_N ((int)JITTER_SHM_RING + 1)
#include "zero_transport.h"

enum { JSR_GRID_OFF = 0, JSR_GRID_LITE = 1, JSR_GRID_FULL = 2, JSR_GRID_NPU = 3, JSR_GRID_ANY = 4 };
enum { JSR_ANY_SIDE = 6, JSR_ANY_MODEL = 1000 };   /* grid=any beside the Grid models; as the network last run, plus where its weights were */

struct pc_grid_pass {
    float ndc[4];
    float in_size[2];
    float pad[2];
};

struct pc_grid_head {
    int32_t in_size[2];
    int32_t out_size[2];
};
_Static_assert(sizeof(struct pc_grid_head) == 16, "pc_grid_head size mismatch");

struct pc_cam_pass {
    float ndc[4];
    float cfg[4]; /* mot_w, mot_h, cam_lo, cam_hi */
};

struct pc_jsr {
    float ndc[4];
    float in_size[2];
    float out_size[2];
    float j0[2];
    float j1[2];
    float j2[2];
    float j3[2];
    float params[4];   /* mode, sharp, sigma_inv, sign */
    float gates[4];    /* static_thresh, motion_lo, motion_hi, hist_ready */
    float grid_cfg[4]; /* grid_side (0/3/4/5), grid_strength, 0, 0 */
};
_Static_assert(sizeof(struct pc_jsr) == 112, "pc_jsr push-constant size mismatch");

struct jsr_img {
    VkImage img;
    VkDeviceMemory mem;
    VkImageView view;
    int w, h;
    int initialized;
};

enum { JSR_CACHE_FG = 2 };
static int jsr_pipeline_policy(const char *v) {
    return !strcmp(v, "fg") ? JSR_CACHE_FG : !strcmp(v, "1");
}

struct jsr_conf {
    int enable;
    int temporal;     /* consume the phase ledger and allocate motion history */
    int temporal_detail; /* the four-phase resolve's filter, only while a full phase cycle is available */
    int tsr;          /* 1 (default): the recursive accumulator (jsr_acc.h); 0: the four-phase resolve */
    int mode;         /* 0=stock+dump, 1=Hybrid, 2=split, 3=statemap */
    int grid_mode;    /* 0=off, 1=lite, 2=full, 3=npu, 4=any */
    int npu_knots;   /* request a side-7 reply, including at 1.5x and 2x */
    int npu_sync;     /* 0=async zero-stall, 1=wait up to 12ms */
    int commit_phase; /* strict producer and drawn surface, native opt-in */
    int recenter;     /* optional current-picture placement during the first probe */
    int post_motion;  /* optional registered samples and screen detection on continuous RGSS4 */
    int pipeline_cache;
    int same_source;  /* Experimental, requires a queued paired HTP input */
    int fold_priority, fold_budget_us;
    int async_source; /* Experimental, negotiates a Vulkan 1.2 host signal */
    int early_fold;   /* Optional earlier HTP fence for queued Neuron+ only */
    float grid_str;   /* default 1.0 */
    int auto_skip_taa;/* default 1 */
    int taa_epoch;   /* Android detector run. Absent on legacy configs. */
    int verify;       /* verify_jitter, default 1 */
    int auto_flip_y;  /* direction try, default 1 */
    int phase_lag;    /* 0..3 */
    float sign;       /* +1 or -1 */
    float sharp;      /* 0..1 */
    float sigma_inv;  /* default 7.0 */
    float static_thr; /* default 0.008 */
    float motion_lo;  /* default 0.012 (dark-adaptive scaled in shader) */
    float motion_hi;  /* default 0.032 */
    float cam_lo;     /* default 0.22 (global camera-motion gate start; >=1.5 disables) */
    float cam_hi;     /* default 0.38 (global camera-motion gate full) */
    int dump_frames, dump_burst;
    char shm_path[256];
    char autoskip_path[256];
    char dump_dir[256];
};

#define JSR_CONF_DEFAULTS { \
    .temporal = 1, .tsr = 1, .temporal_detail = 1, \
    .enable = 0, .mode = 1, .grid_mode = JSR_GRID_LITE, .npu_sync = 0, .grid_str = 1.0f, \
    .auto_skip_taa = 1, .verify = 1, .auto_flip_y = 1, .phase_lag = 0, .sign = 1.0f, \
    .sharp = 0.20f, .sigma_inv = 7.0f, \
    .static_thr = 0.008f, .motion_lo = 0.012f, .motion_hi = 0.032f, \
    .cam_lo = 0.22f, .cam_hi = 0.38f, \
    .dump_frames = 0, \
    .shm_path = JSR_SHM_DEFAULT, \
    .autoskip_path = JSR_AUTOSKIP_DEFAULT, \
    .dump_dir = JSR_DUMP_DEFAULT, \
}
static struct jsr_conf g_jsr_cfg = JSR_CONF_DEFAULTS;
static uint64_t g_jsr_last_poll_ns = 0;
static time_t g_jsr_conf_mtime = 0;
static long g_jsr_conf_nsec = 0;
static off_t g_jsr_conf_size = -1;
static int g_jsr_conf_present = 0;
static int g_early_fold_logged;

/* Compute Vulkan entrypoints loaded dynamically via g_vk.GetDeviceProcAddr (no vk_loader.h ABI change) */
static PFN_vkCreateComputePipelines g_vk_create_compute_pipelines = NULL;
static PFN_vkCmdDispatch g_vk_cmd_dispatch = NULL;

/* Private Vulkan state for Jitter-SR + Astra ZeroSR Grid Compute Head + 8-frame Motion & Global Camera Gate */
static VkDescriptorSetLayout g_mot_dsl = VK_NULL_HANDLE;         /* 8 samplers (h0..h7 for motion) */
static VkDescriptorSetLayout g_jsr_dsl = VK_NULL_HANDLE;         /* 7 samplers (h0..h3, u_res, u_motion, u_cam) */
static VkDescriptorSetLayout g_hd_dsl = VK_NULL_HANDLE;          /* 2 samplers (u_f0, u_f1) + 1 r8 storage image (u_res) */
static VkDescriptorSetLayout g_grid_ubo_dsl = VK_NULL_HANDLE;    /* 1 dynamic UBO (FRAGMENT | COMPUTE) */
static VkDescriptorSetLayout g_grid_src_dsl = VK_NULL_HANDLE;    /* 1 sampler (u_src / u_motion) */
static VkDescriptorSetLayout g_grid_pair_dsl = VK_NULL_HANDLE;   /* 2 samplers (u_f0, u_f1) */
static VkPipelineLayout g_jsr_pl = VK_NULL_HANDLE;
static VkPipelineLayout g_mot_pl = VK_NULL_HANDLE;
static VkPipelineLayout g_cam_pl = VK_NULL_HANDLE;
static VkPipelineLayout g_grid_first_pl = VK_NULL_HANDLE;
static VkPipelineLayout g_grid_hidden_pl = VK_NULL_HANDLE;
static VkPipelineLayout g_hd_pl = VK_NULL_HANDLE;
/* Keep the shared resolve independent of two optional compute paths.
 * A negative state means the selected backend failed once on this device. */
static int g_grid_extended, g_grid_state, g_fold_state;
static unsigned g_grid_attempted;
static VkDescriptorPool g_jsr_pool = VK_NULL_HANDLE;
static VkRenderPass g_grid_rp = VK_NULL_HANDLE;                  /* 2x RGBA16F MRT */
static VkPipeline g_spatial_pipe = VK_NULL_HANDLE;
static VkPipeline g_scene_pipe;
static VkPipelineLayout g_scene_pl;
static int g_scene_attempted;
static VkPipeline g_jsr_pipe = VK_NULL_HANDLE;
static VkPipeline g_detail_pipe = VK_NULL_HANDLE;
static int g_detail_attempted;
static VkPipeline g_mot_pipe = VK_NULL_HANDLE;
static VkPipeline g_cam_pipe = VK_NULL_HANDLE;
static int g_temporal_state, g_probe_state;
static VkPipeline g_grid_first_pipe = VK_NULL_HANDLE;
static VkPipeline g_grid_hidden_pipe = VK_NULL_HANDLE;
static VkPipeline g_hd15_pipe = VK_NULL_HANDLE;
static VkPipeline g_hd15_tail = VK_NULL_HANDLE;
static VkPipeline g_hd20_pipe = VK_NULL_HANDLE;
static VkPipeline g_hd_cont_pipe = VK_NULL_HANDLE;
enum { JSR_CONT_LITE = GRID_MODEL_COUNT, JSR_CONT_FULL, JSR_CONT_SIDE = 5 };
_Static_assert(sizeof(kGridContinuous[0]) == 54 * 16 && sizeof(kGridContinuous[0]) <= GRID_UBO_HEAD_BYTES,
               "continuous Grid head layout");

static VkBuffer g_grid_ubo_buf = VK_NULL_HANDLE;
static VkDeviceMemory g_grid_ubo_mem = VK_NULL_HANDLE;
static char *g_grid_continuous; /* coherent host mapping of the two geometry-dependent blocks */
static VkDescriptorSet g_grid_ubo_first_ds = VK_NULL_HANDLE;
static VkDescriptorSet g_grid_ubo_hidden_ds = VK_NULL_HANDLE;
static VkDescriptorSet g_grid_ubo_head_ds = VK_NULL_HANDLE;

static VkDescriptorSet g_jsr_ds[JSR_HIST_N];                     /* [head] -> h0..h3, u_res, u_motion, u_cam */
static VkDescriptorSet g_mot_ds[JSR_HIST_N];                     /* [head] -> h0..h7 */
static VkDescriptorSet g_cam_ds = VK_NULL_HANDLE;                /* u_motion */
static VkDescriptorSet g_grid_src_ds[JSR_HIST_N];                /* [head] */
static VkDescriptorSet g_grid_pair_ds[2];                        /* [bank] */
static VkDescriptorSet g_hd_ds[2];                               /* [bank] -> f0, f1, u_res */
static VkFramebuffer g_grid_fb[2];                               /* [bank] */
static VkFramebuffer g_mot_fb = VK_NULL_HANDLE;
static VkFramebuffer g_cam_fb = VK_NULL_HANDLE;

static struct jsr_img g_jsr_hist[JSR_HIST_N];
static struct jsr_img g_grid_feat[2][2];                         /* [bank][0=ch0..3, 1=ch4..7] */
static struct jsr_img g_q8_img; /* one knot texel or two Grid texels per HTP input pixel */
static VkPipeline g_hd_q8_pipe;
static struct jsr_img g_res_img;                                 /* ow x oh R8_UNORM unified ZSR1/ZSR2 residual */
static struct jsr_img g_mot_img;                                 /* (w+1)/2 x (h+1)/2, g_fx_fmt */
static struct jsr_img g_cam_img;                                 /* 1x1, g_fx_fmt (R=g_cam) */
static int g_jsr_hist_w = 0, g_jsr_hist_h = 0;
static int g_jsr_out_w = 0, g_jsr_out_h = 0;
static int g_jsr_head = 0;
static int g_jsr_slots;
static struct jsr_identity g_jsr_identity;
static struct jitter_attachment g_jsr_source;
static uint32_t g_jsr_foreground_pid;
static int g_jsr_gamescope;
__attribute__((visibility("hidden"))) void jsr_attach_source(const struct jitter_attachment *source,
                                                             uint32_t foreground_pid, int gamescope) {
    g_jsr_gamescope = source && gamescope;
    g_jsr_foreground_pid = source ? foreground_pid : 0;
    if (source) g_jsr_source = *source;
    else memset(&g_jsr_source, 0, sizeof(g_jsr_source));
}

static struct jsr_history g_jsr_history;
static VkImage g_jsr_last_scene = VK_NULL_HANDLE;
static int g_jsr_grid_cached = -1;
static int g_jsr_reset_pending = 1;
static float g_jsr_jx[JSR_HIST_N], g_jsr_jy[JSR_HIST_N];
static uint64_t g_jsr_frames_run = 0;
static uint64_t g_jsr_frames_locked = 0;
static uint64_t g_jsr_frames_grid = 0;
static uint64_t g_jsr_post_sources;

/* Double-buffered 240x135 closed-loop jitter / TAA probe readback (zero extra GPU stalls).
 * The window, votes and lock gate live in jitter_verify.h. */
static VkBuffer g_probe_buf[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
static VkDeviceMemory g_probe_mem[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
static uint8_t *g_probe_ptr[2] = { NULL, NULL };
static int g_probe_armed[2] = { 0, 0 };
static uint64_t g_probe_arm_fidx[2] = { 0, 0 };
static float g_probe_arm_jx[2] = { 0, 0 }, g_probe_arm_jy[2] = { 0, 0 };
static uint32_t g_probe_arm_draws[2] = { 0, 0 };
static int g_probe_wr = 0;
static int g_probe_after_resize;
static struct jsr_verify g_verify;

/* Delayed-readback raw frame dumper */
static int g_jsr_dump_rem = 0;
static int g_jsr_dump_seq = 0;
static int g_jsr_dump_pending = 0;
static VkBuffer g_jsr_din_buf = VK_NULL_HANDLE, g_jsr_dout_buf = VK_NULL_HANDLE;
static VkDeviceMemory g_jsr_din_mem = VK_NULL_HANDLE, g_jsr_dout_mem = VK_NULL_HANDLE;
static void *g_jsr_din_ptr = NULL, *g_jsr_dout_ptr = NULL;
static VkDeviceSize g_jsr_din_cap = 0, g_jsr_dout_cap = 0;
static int g_jsr_dp_iw = 0, g_jsr_dp_ih = 0, g_jsr_dp_ow = 0, g_jsr_dp_oh = 0;
static int g_jsr_dp_idx = 0, g_jsr_dp_mode = 0, g_jsr_dp_locked = 0, g_jsr_dp_gside = 0;
static uint64_t g_jsr_dp_fidx = 0;
static uint32_t g_jsr_dp_pid = 0;
static float g_jsr_dp_jx = 0.0f, g_jsr_dp_jy = 0.0f;
static int g_jsr_dp_yflip = 0; /* j's vertical is the layer's label negated (direction try) */
/* dump_burst: inputs held in g_jsr_din_buf, one after the other, and what was known of each. */
#define JSR_BURST_MAX 64
static struct { uint64_t fidx, ns; uint32_t pid; float jx, jy; int locked, rotation; } g_jsr_burst[JSR_BURST_MAX];
static int g_jsr_burst_n = 0, g_jsr_burst_slots = 0;
/* The label jsr_run last handed to the chain, so a dump can tell it from a raw ledger label. */
static uint64_t g_jsr_out_fidx = UINT64_MAX;
static float g_jsr_out_jy = 0.0f;
static int g_jsr_out_yflip = 0;

static uint64_t jsr_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void jsr_trim(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = '\0';
}

static void jsr_acc_invalidate(void);

/* Gamescope owns its Wayland connection. DroidDeck publishes the focused
 * process, output size and Steam status alongside the live game frame ring.
 * A client name alone cannot establish ownership of the phase ledger. */
#if defined(DD_ZERO_PRIVATE) || defined(JSR_FOCUS_PATH)
#include "hudframes.h"
#ifndef JSR_FOCUS_PATH
#define JSR_FOCUS_PATH ZERO_ROOT "../linuxfs/run/droiddeck-hud/frames"
#endif
static struct hud_frames *g_focus_feed;
static uint64_t g_focus_tick, g_focus_retry;
static uint32_t g_focus_owner;

static void jsr_focus_close(void) {
    if (g_focus_feed) hud_frames_close(g_focus_feed);
    g_focus_feed = NULL;
    g_focus_tick = g_focus_retry = g_focus_owner = 0;
}

static int jsr_proxy_focus(uint32_t game, uint64_t now) {
    if (g_focus_owner != g_jsr_foreground_pid) {
        jsr_focus_close();
        g_focus_owner = g_jsr_foreground_pid;
    }
    const int opening = !g_focus_feed;
    if (opening) {
        if (now < g_focus_retry) return 0;
        g_focus_retry = now + 250000000ull;
        g_focus_feed = hud_frames_open(JSR_FOCUS_PATH);
        if (!g_focus_feed) return 0;
    }
    int64_t duration, stamp;
    const int n = hud_frames_poll(g_focus_feed, &duration, &stamp, 1);
    /* An old file cannot vouch for the first draw. After suspension the
     * guest clock can differ. Subsequent pulses use local arrival time. */
    if (n > 0 && (!opening || (stamp > 0 && (uint64_t)stamp <= now && now - (uint64_t)stamp < 100000000ull)))
        g_focus_tick = now;
    if (n < 0 || !g_focus_tick || now < g_focus_tick || now - g_focus_tick >= 100000000ull) {
        /* A new session can replace the mapped file under the same path. */
        if (now >= g_focus_retry) jsr_focus_close();
        return 0;
    }
    int32_t info[5];
    char unused[1];
    if (!hud_frames_info(g_focus_feed, info, unused, sizeof(unused))) return 0;
    return info[0] > 0 && (uint32_t)info[0] == game && !info[4] &&
           info[1] > 0 && (uint32_t)info[1] == g_jsr_source.width &&
           info[2] > 0 && (uint32_t)info[2] == g_jsr_source.height;
}
#else
static void jsr_focus_close(void) {}
static int jsr_proxy_focus(uint32_t game, uint64_t now) { (void)game; (void)now; return 0; }
#endif

static enum jsr_match jsr_guarded_commit(const struct jitter_shm_state *s, uint64_t now,
                                          uint64_t *frame) {
    const uint32_t owner = g_jsr_foreground_pid;
    if (!owner || !s->game_pid ||
        (g_jsr_gamescope ? !jsr_proxy_focus(s->game_pid, now) : owner != s->game_pid))
        return JSR_NO_MATCH;
    struct jsr_identity *id = &g_jsr_identity;
    /* Do not let a different surface take over a live producer chain. */
    if (id->serial && id->owner && id->game == s->game_pid && id->chain == (s->pad1 & JITTER_CHAIN_MASK) &&
        (id->owner != owner || id->surface != g_jsr_source.surface))
        return JSR_NO_MATCH;
    enum jsr_match match = jsr_identify(id, &g_jsr_source, s, now, frame);
    if (match != JSR_NO_MATCH) id->owner = owner;
    return match;
}

static void jsr_poll_conf(void) {
    uint64_t now = jsr_now_ns();
    if (g_jsr_last_poll_ns && (now - g_jsr_last_poll_ns) < 250000000ull) return;
    g_jsr_last_poll_ns = now;

    struct stat st;
    if (stat(JSR_CONF_PATH, &st) != 0) {
        if (g_jsr_conf_present) {
            jsr_focus_close();
            g_jsr_conf_present = 0;
            g_jsr_cfg.enable = 0;
            g_jsr_cfg.pipeline_cache = 0;
            g_early_fold_logged = 0;
            g_jsr_conf_mtime = 0;
            g_jsr_conf_size = -1;
            droiddeck_log("effects", "thor-jitter-sr: config removed, disabled");
        }
        return;
    }
    if (g_jsr_conf_present && st.st_mtime == g_jsr_conf_mtime &&
        st.st_mtim.tv_nsec == g_jsr_conf_nsec && st.st_size == g_jsr_conf_size) return;

    struct jsr_conf c = JSR_CONF_DEFAULTS;
    FILE *f = fopen(JSR_CONF_PATH, "r");
    if (!f) return;
    char line[320];
    while (fgets(line, sizeof(line), f)) {
        jsr_trim(line);
        if (!line[0] || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = line, *v = eq + 1;
        if (!strcmp(k, "enable")) c.enable = atoi(v) != 0;
        else if (!strcmp(k, "temporal")) c.temporal = atoi(v) != 0;
        else if (!strcmp(k, "temporal_detail")) c.temporal_detail = !strcmp(v, "1");
        else if (!strcmp(k, "tsr")) c.tsr = atoi(v) != 0;
        else if (!strcmp(k, "mode")) c.mode = atoi(v);
        else if (!strcmp(k, "grid")) {
            if (!strcmp(v, "full")) c.grid_mode = JSR_GRID_FULL;
            else if (!strcmp(v, "npu")) c.grid_mode = JSR_GRID_NPU;
            else if (!strcmp(v, "any")) c.grid_mode = JSR_GRID_ANY;
            else if (!strcmp(v, "off")) c.grid_mode = JSR_GRID_OFF;
            else c.grid_mode = JSR_GRID_LITE;
        }
        else if (!strcmp(k, "npu_knots")) c.npu_knots = !strcmp(v, "1");
        else if (!strcmp(k, "npu_sync")) c.npu_sync = atoi(v) != 0;
        else if (!strcmp(k, "commit_phase")) c.commit_phase = !strcmp(v, "1");
        else if (!strcmp(k, "recenter")) c.recenter = !strcmp(v, "1");
        else if (!strcmp(k, "post_motion")) c.post_motion = !strcmp(v, "1");
        else if (!strcmp(k, "pipeline_cache")) c.pipeline_cache = jsr_pipeline_policy(v);
        else if (!strcmp(k, "same_source")) c.same_source = !strcmp(v, "1");
        else if (!strcmp(k, "fold_priority")) c.fold_priority = !strcmp(v, "2") ? 2 : !strcmp(v, "1");
        else if (!strcmp(k, "fold_budget_us")) {
            c.fold_budget_us = !strcmp(v, "8300") ? 8300 : !strcmp(v, "10400") ? 10400 :
                               !strcmp(v, "12500") ? 12500 : !strcmp(v, "14600") ? 14600 : 6200;
        }
        else if (!strcmp(k, "async_source")) c.async_source = !strcmp(v, "1");
        else if (!strcmp(k, "early_fold")) c.early_fold = !strcmp(v, "1");
        else if (!strcmp(k, "grid_strength")) c.grid_str = (float)atof(v);
        else if (!strcmp(k, "auto_skip_taa")) c.auto_skip_taa = atoi(v) != 0;
        else if (!strcmp(k, "taa_epoch")) c.taa_epoch = atoi(v);
        else if (!strcmp(k, "verify_jitter")) c.verify = atoi(v) <= 0 ? 0 : atoi(v) >= 2 ? 2 : 1;
        else if (!strcmp(k, "auto_flip_y")) c.auto_flip_y = atoi(v) != 0;
        else if (!strcmp(k, "phase_lag")) c.phase_lag = atoi(v) & 3;
        else if (!strcmp(k, "sign")) c.sign = (atof(v) < 0.0) ? -1.0f : 1.0f;
        else if (!strcmp(k, "sharp")) c.sharp = (float)atof(v);
        else if (!strcmp(k, "sigma_inv")) c.sigma_inv = (float)atof(v);
        else if (!strcmp(k, "static_thresh")) c.static_thr = (float)atof(v);
        else if (!strcmp(k, "motion_lo")) c.motion_lo = (float)atof(v);
        else if (!strcmp(k, "motion_hi")) c.motion_hi = (float)atof(v);
        else if (!strcmp(k, "cam_lo")) c.cam_lo = (float)atof(v);
        else if (!strcmp(k, "cam_hi")) c.cam_hi = (float)atof(v);
        else if (!strcmp(k, "dump_frames")) c.dump_frames = atoi(v);
        else if (!strcmp(k, "dump_burst")) c.dump_burst = atoi(v);
        else if (!strcmp(k, "shm") && v[0]) snprintf(c.shm_path, sizeof(c.shm_path), "%s", v);
        else if (!strcmp(k, "autoskip_file") && v[0]) snprintf(c.autoskip_path, sizeof(c.autoskip_path), "%s", v);
        else if (!strcmp(k, "dump_dir") && v[0]) snprintf(c.dump_dir, sizeof(c.dump_dir), "%s", v);
    }
    fclose(f);
    g_jsr_conf_present = 1;
    g_jsr_conf_mtime = st.st_mtime;
    g_jsr_conf_nsec = st.st_mtim.tv_nsec;
    g_jsr_conf_size = st.st_size;
    if (g_jsr_cfg.enable != c.enable || g_jsr_cfg.mode != c.mode || g_jsr_cfg.temporal != c.temporal ||
        g_jsr_cfg.grid_mode != c.grid_mode || g_jsr_cfg.npu_knots != c.npu_knots ||
        g_jsr_cfg.phase_lag != c.phase_lag || g_jsr_cfg.post_motion != c.post_motion ||
        g_jsr_cfg.sign != c.sign || g_jsr_cfg.auto_skip_taa != c.auto_skip_taa ||
        g_jsr_cfg.taa_epoch != c.taa_epoch || g_jsr_cfg.verify != c.verify || g_jsr_cfg.auto_flip_y != c.auto_flip_y ||
        strcmp(g_jsr_cfg.shm_path, c.shm_path) || strcmp(g_jsr_cfg.autoskip_path, c.autoskip_path)) {
        g_jsr_reset_pending = 1;
        jsr_verify_reset(&g_verify);
    }
    if (!c.enable || !c.commit_phase) jsr_focus_close();
    if (g_jsr_cfg.commit_phase != c.commit_phase) {
        g_jsr_identity = (struct jsr_identity){0};
        g_jsr_reset_pending = 1;
    }
    if (g_jsr_cfg.tsr != c.tsr) jsr_acc_invalidate();
    if (!c.enable || !c.early_fold || c.grid_mode != JSR_GRID_NPU) g_early_fold_logged = 0;
    g_jsr_cfg = c;
    if (c.dump_frames > 0) {
        g_jsr_dump_rem = c.dump_burst && c.dump_frames > JSR_BURST_MAX ? JSR_BURST_MAX : c.dump_frames;
        g_jsr_dump_seq = 0;
        mkdir(c.dump_dir, 0755);
    }
    droiddeck_log("effects", "thor-jitter-sr: enable=%d mode=%d grid=%s npu_sync=%d early_fold=%d str=%.2f taa_probe=%d verify=%d lag=%d sign=%.0f sharp=%.2f sig=%.2f mo=%.3f..%.3f cam=%.2f..%.2f dump=%d flip_y=%d",
                  c.enable, c.mode,
                  c.grid_mode == JSR_GRID_FULL ? "full" : c.grid_mode == JSR_GRID_NPU ? (c.npu_knots ? "npu-knots" : "npu") : c.grid_mode == JSR_GRID_ANY ? "any" : c.grid_mode == JSR_GRID_LITE ? "lite" : "off",
                  c.npu_sync, c.early_fold, c.grid_str, c.auto_skip_taa, c.verify, c.phase_lag, c.sign, c.sharp, c.sigma_inv,
                  c.motion_lo, c.motion_hi, c.cam_lo, c.cam_hi, c.dump_frames, c.auto_flip_y);
}

static int jsr_read_shm(struct jitter_shm_state *out) {
    if (!g_jsr_cfg.shm_path[0]) return 0;
    /* The producer can replace the file without changing its name. Never
     * keep reading a confirmed but unlinked head after replacement. */
    int fd = open(g_jsr_cfg.shm_path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return 0;
    int confirmed = 0;
    for (int tries = 0; tries < 3; tries++) {
        struct jitter_shm_state tmp;
        if (pread(fd, &tmp, sizeof(tmp), 0) != (ssize_t)sizeof(tmp)) break;
        if (tmp.magic == JITTER_SHM_MAGIC && jitter_ledger_format(&tmp) &&
            tmp.seq_begin != 0 && (tmp.seq_begin & 1u) == 0 && tmp.seq_begin == tmp.seq_end) {
            *out = tmp;
            confirmed = 1;
            break;
        }
        if (tmp.magic == JITTER_SHM_MAGIC && jitter_ledger_format(&tmp) &&
            jitter_present_pending(&tmp)) {
            *out = tmp;
            break;
        }
    }
    close(fd);
    return confirmed;
}

/* what: skip_pid ends the jitter of that process, classic_pid sends its layer
 * from the wide pass rules back to the classic ones. */
static void jsr_write_autoskip_pid(const char *what, uint32_t pid) {
    if (!g_jsr_cfg.autoskip_path[0] || !pid) return;
    char tmp_path[300];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", g_jsr_cfg.autoskip_path);
    FILE *f = fopen(tmp_path, "w");
    if (!f) return;
    /* An old layer parses only a plain integer, so it ignores tagged verdicts. */
    if (g_jsr_cfg.taa_epoch > 0) fprintf(f, "%s=%u@%d\n", what, pid, g_jsr_cfg.taa_epoch);
    else fprintf(f, "%s=%u\n", what, pid);
    fclose(f);
    rename(tmp_path, g_jsr_cfg.autoskip_path);
}

static void jsr_img_destroy(struct jsr_img *im) {
    if (im->view) g_vk.DestroyImageView(g_dev, im->view, NULL);
    if (im->img) g_vk.DestroyImage(g_dev, im->img, NULL);
    if (im->mem) g_vk.FreeMemory(g_dev, im->mem, NULL);
    memset(im, 0, sizeof(*im));
}

static int jsr_img_create(struct jsr_img *im, int w, int h, VkFormat fmt, VkImageUsageFlags usage) {
    VkImageCreateInfo ii = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D, .format = fmt,
        .extent = {(uint32_t)w, (uint32_t)h, 1}, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = usage, .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED
    };
    VkImage image;
    if (g_vk.CreateImage(g_dev, &ii, NULL, &image) != VK_SUCCESS) return -1;
    im->img = image;
    VkMemoryRequirements req;
    g_vk.GetImageMemoryRequirements(g_dev, im->img, &req);
    int idx = memtype(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (idx < 0) idx = memtype(req.memoryTypeBits, 0);
    VkMemoryAllocateInfo mai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size, .memoryTypeIndex = (uint32_t)(idx < 0 ? 0 : idx)
    };
    VkDeviceMemory memory;
    if (g_vk.AllocateMemory(g_dev, &mai, NULL, &memory) != VK_SUCCESS) { jsr_img_destroy(im); return -1; }
    im->mem = memory;
    if (g_vk.BindImageMemory(g_dev, im->img, im->mem, 0) != VK_SUCCESS) { jsr_img_destroy(im); return -1; }
    im->view = make_view(im->img, fmt);
    if (!im->view) { jsr_img_destroy(im); return -1; }
    im->w = w; im->h = h; im->initialized = 0;
    return 0;
}

/* An image that nothing was drawn into yet still needs a valid layout to be bound. */
static void jsr_img_ready(VkCommandBuffer cmd, struct jsr_img *im) {
    if (im->initialized) return;
    barrier(cmd, im->img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    im->initialized = 1;
}

static void jsr_dump_buffers_destroy(void) {
    if (g_jsr_din_ptr && g_jsr_din_mem) g_vk.UnmapMemory(g_dev, g_jsr_din_mem);
    if (g_jsr_dout_ptr && g_jsr_dout_mem) g_vk.UnmapMemory(g_dev, g_jsr_dout_mem);
    if (g_jsr_din_buf) g_vk.DestroyBuffer(g_dev, g_jsr_din_buf, NULL);
    if (g_jsr_dout_buf) g_vk.DestroyBuffer(g_dev, g_jsr_dout_buf, NULL);
    if (g_jsr_din_mem) g_vk.FreeMemory(g_dev, g_jsr_din_mem, NULL);
    if (g_jsr_dout_mem) g_vk.FreeMemory(g_dev, g_jsr_dout_mem, NULL);
    g_jsr_din_buf = VK_NULL_HANDLE; g_jsr_dout_buf = VK_NULL_HANDLE;
    g_jsr_din_mem = VK_NULL_HANDLE; g_jsr_dout_mem = VK_NULL_HANDLE;
    g_jsr_din_ptr = NULL; g_jsr_dout_ptr = NULL;
    g_jsr_din_cap = 0; g_jsr_dout_cap = 0;
    g_jsr_dump_pending = 0;
    g_jsr_burst_n = 0;
}

static void jsr_probe_destroy(void) {
    for (int i = 0; i < 2; i++) {
        if (g_probe_ptr[i] && g_probe_mem[i]) g_vk.UnmapMemory(g_dev, g_probe_mem[i]);
        if (g_probe_buf[i]) g_vk.DestroyBuffer(g_dev, g_probe_buf[i], NULL);
        if (g_probe_mem[i]) g_vk.FreeMemory(g_dev, g_probe_mem[i], NULL);
        g_probe_buf[i] = VK_NULL_HANDLE; g_probe_mem[i] = VK_NULL_HANDLE;
        g_probe_ptr[i] = NULL; g_probe_armed[i] = 0;
    }
    g_verify.ring_n = 0;
}

/* Direct temporal routes that accept a producer's queue request answer
 * when the recording that carries the new source is submitted. The paired
 * route keeps g_jsr_receipt and its budget. Each recording starts empty. */
static struct jsr_submission {
    VkCommandBuffer command, provisional;
    struct jitter_queue_ack receipt;
    int eligible, armed, unbound;
} g_jsr_submit;

static uint64_t g_jsr_feedback_sample, g_jsr_feedback_since;
static uint32_t g_jsr_feedback_pid;

/* Only the actual Neuron ×3 input submission can request an extension.
 * The worker publishes just one scalar. All other state is render-thread only. */
int jsr_feedback_arm(VkCommandBuffer cmd) {
    if (!cmd || cmd != g_jsr_submit.command || !g_jsr_submit.eligible ||
        !g_jsr_submit.receipt.seq) return 0;
    g_jsr_submit.armed = 1;
    return 1;
}

void jsr_feedback_ready(uint64_t start_ns, uint64_t ready_ns) {
    __atomic_store_n(&g_jsr_feedback_sample, jsr_feedback_pack(start_ns, ready_ns), __ATOMIC_RELAXED);
}

static void jsr_discard_recording(void);

static void jsr_submit_begin(VkCommandBuffer cmd) {
    g_jsr_submit = (struct jsr_submission){.command = cmd};
}

static void jsr_submit_record(VkCommandBuffer cmd, const struct jitter_shm_state *s,
                              int step, uint64_t frame) {
    if (!g_jsr_cfg.temporal || g_jsr_cfg.phase_lag ||
        strcmp(g_jsr_cfg.shm_path, JSR_SHM_DEFAULT)) return;
    struct jitter_queue_ack a;
    if (jsr_submit_offer(s, step, frame, jsr_now_ns(), &a) && cmd && cmd == g_jsr_submit.command)
        g_jsr_submit.receipt = a;
}

static void jsr_write_ack(struct jitter_queue_ack a, int active, int feedback);

#ifdef VKP_KNOT_TIMELINE
static void jsr_knot_submitted(VkCommandBuffer cmd);
#endif

/* Only a successful submission can acknowledge a direct input. */
void vkp_effects_input_submitted(VkCommandBuffer cmd) {
    /* A declined pair can submit the tail directly. Like an unbound
     * presenter it commits history without a direct producer receipt. */
    if (cmd && cmd != g_jsr_submit.command && cmd == g_jsr_submit.provisional) {
        jsr_submit_begin(VK_NULL_HANDLE);
        return;
    }
    if (!cmd || cmd != g_jsr_submit.command) return;
#ifdef VKP_KNOT_TIMELINE
    jsr_knot_submitted(cmd);
#endif
    struct jitter_queue_ack a = g_jsr_submit.receipt;
    const int feedback = g_jsr_submit.armed;
    if (!feedback) g_jsr_feedback_pid = 0;
    jsr_submit_begin(VK_NULL_HANDLE);
    jsr_write_ack(a, 1, feedback);
}

/* Recheck the request through the descriptor used for the write.
 * The producer keeps its own deadline on mismatch or I/O failure. */
static void jsr_write_ack(struct jitter_queue_ack a, int active, int feedback) {
    if (!a.seq) return;
    int fd = open(JSR_SHM_DEFAULT, O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return;
    struct jitter_shm_state s;
    if (pread(fd, &s, sizeof(s), 0) == (ssize_t)sizeof(s) && jsr_ack_current(&s, a, jsr_now_ns(), active)) {
        if (feedback && (s.flags & JITTER_SHM_FLAG_FEEDBACK)) {
            uint64_t now = jsr_now_ns();
            if (g_jsr_feedback_pid != a.game_pid) {
                g_jsr_feedback_since = now;
                g_jsr_feedback_pid = a.game_pid;
            }
            a.interval_us = jsr_feedback_period(
                __atomic_load_n(&g_jsr_feedback_sample, __ATOMIC_RELAXED), g_jsr_feedback_since, now);
        }
        ssize_t n = pwrite(fd, &a, sizeof(a), sizeof(s));
        (void)n;
    }
    close(fd);
}

static int g_jsr_receipt_active;
static struct jitter_queue_ack g_jsr_receipt;
#include "jitter_npu_grid.h"

/* Both options default to off. Only a compositor that owns the cache
 * can prepare an alternate post mode. The foreground path stays available. */
#if defined(JSR_POST_PREPARE) && JSR_POST_PREPARE && defined(JSR_POST_SHARED_LAYOUT) && JSR_POST_SHARED_LAYOUT && \
    (defined(DD_ZERO_REPLAY) || defined(DD_ZERO_PRIVATE))
#define JSR_PREPARE_ALTERNATE 1
static void jsr_prepare_poll(void);
static void jsr_prepare_finish(void);
#endif

static int jsr_is_enabled(void) {
    jsr_poll_conf();
#ifdef JSR_PREPARE_ALTERNATE
    if (!g_jsr_cfg.enable || g_jsr_cfg.mode != 1 || g_jsr_cfg.pipeline_cache != 1) jsr_prepare_poll();
#endif
    /* A disabled chain may never enter jsr_run again. Release the worker
     * here, keeping submitted Vulkan resources alive until normal retirement. */
    if (g_npu_thr_alive && (!g_jsr_cfg.enable || !g_jsr_cfg.mode || g_jsr_cfg.grid_mode != JSR_GRID_NPU))
        jsr_npu_stop();
    return g_jsr_cfg.enable;
}

static void jsr_motion_release(void);
static void jsr_motion_destroy(void);
static void jsr_acc_release(void);
static void jsr_acc_destroy(void);

static void jsr_hist_destroy(void) {
    if (g_jsr_submit.provisional) jsr_submit_begin(VK_NULL_HANDLE);
    jsr_acc_release();
    jsr_motion_release();
    jsr_npu_buffers_destroy();
    if (g_mot_fb) g_vk.DestroyFramebuffer(g_dev, g_mot_fb, NULL);
    if (g_cam_fb) g_vk.DestroyFramebuffer(g_dev, g_cam_fb, NULL);
    g_mot_fb = VK_NULL_HANDLE; g_cam_fb = VK_NULL_HANDLE;
    jsr_img_destroy(&g_mot_img);
    jsr_img_destroy(&g_cam_img);
    jsr_img_destroy(&g_res_img);
    jsr_img_destroy(&g_q8_img);
    for (int b = 0; b < 2; b++) {
        if (g_grid_fb[b]) g_vk.DestroyFramebuffer(g_dev, g_grid_fb[b], NULL);
        g_grid_fb[b] = VK_NULL_HANDLE;
        jsr_img_destroy(&g_grid_feat[b][0]);
        jsr_img_destroy(&g_grid_feat[b][1]);
    }
    for (int i = 0; i < JSR_HIST_N; i++) jsr_img_destroy(&g_jsr_hist[i]);
    zsr_sources_gone();
    g_jsr_grid_cached = -1;
    g_jsr_hist_w = 0; g_jsr_hist_h = 0;
    g_jsr_out_w = 0; g_jsr_out_h = 0;
    g_jsr_head = 0;
    g_jsr_slots = 0;
    g_jsr_reset_pending = 1;
    g_probe_armed[0] = g_probe_armed[1] = 0;
    jsr_verify_reset(&g_verify);
    g_probe_after_resize = 0;
}

#if defined(DD_ZERO_PRIVATE) || defined(DD_ZERO_REPLAY)
#include "jsr_pipeline_cache.h"
static struct jsr_pipeline_store g_jsr_pipelines;
#include "jsr_pipeline_checkpoint.h"
static struct jsr_pipeline_writer g_jsr_writer = JSR_PIPELINE_WRITER_INIT;
static int g_jsr_pipeline_dirty;
#ifdef DD_ZERO_PRIVATE
static char g_jsr_cache_root[] = ZERO_ROOT;
#else
static char g_jsr_cache_root[] = "cache";
#endif
/* Keep GPU ZeroFG separate from SR and preserve each tested driver's
 * pipelines across renderer restarts and driver switches. One device
 * owns the renderer. There is at most one live FG cache handle. */
static struct jsr_pipeline_store g_jsr_fg_pipelines;
static int g_jsr_fg_checked;
#define JSR_SYSTEM_FOLDER "zerofg-system-v1"
#define JSR_TURNIP_FOLDER "zerofg-turnip-v1"
static char g_jsr_fg_root[sizeof(g_jsr_cache_root) +
                          (sizeof(JSR_SYSTEM_FOLDER) > sizeof(JSR_TURNIP_FOLDER) ?
                           sizeof(JSR_SYSTEM_FOLDER) : sizeof(JSR_TURNIP_FOLDER))];

static void jsr_pipeline_root(void) {
    /* Strip the trailing slash so O_NOFOLLOW checks the directory itself. */
    size_t n = strlen(g_jsr_cache_root);
    if (n && g_jsr_cache_root[n-1] == '/') g_jsr_cache_root[n-1] = 0;
}

static VkPipelineCache jsr_fg_cache(void) {
    struct jsr_pipeline_store *s = &g_jsr_fg_pipelines;
    if (g_jsr_fg_checked) return s->owner == g_dev ? s->cache : VK_NULL_HANDLE;
    if (!g_dev || !g_pd || !g_vk.GetPhysicalDeviceProperties || !g_vk.GetPhysicalDeviceProperties2 ||
        !g_vk.GetDeviceProcAddr) return VK_NULL_HANDLE;
    g_jsr_fg_checked = 1;
    VkPhysicalDeviceProperties p;
    g_vk.GetPhysicalDeviceProperties(g_pd, &p);
    if (p.apiVersion < VK_API_VERSION_1_2 || !strstr(p.deviceName, "Adreno")) return VK_NULL_HANDLE;
    const char *model = strstr(p.deviceName, "740");
    if (!model || (model != p.deviceName && model[-1] >= '0' && model[-1] <= '9') ||
        (model[3] >= '0' && model[3] <= '9')) return VK_NULL_HANDLE;
    VkPhysicalDeviceDriverProperties driver = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &driver};
    g_vk.GetPhysicalDeviceProperties2(g_pd, &p2);
    const char *folder;
    if (driver.driverID == VK_DRIVER_ID_QUALCOMM_PROPRIETARY && p.driverVersion == 2150252597u)
        folder = JSR_SYSTEM_FOLDER;
    else if (driver.driverID == VK_DRIVER_ID_MESA_TURNIP && p.driverVersion == 109457507u)
        folder = JSR_TURNIP_FOLDER;
    else return VK_NULL_HANDLE;

    jsr_pipeline_root();
    int dir = jsr_pipeline_dir(g_jsr_cache_root);
    if (dir < 0) return VK_NULL_HANDLE;
    int ready = !mkdirat(dir, folder, 0700) || errno == EEXIST;
    close(dir);
    if (!ready) return VK_NULL_HANDLE;
    int n = snprintf(g_jsr_fg_root, sizeof(g_jsr_fg_root), "%s/%s", g_jsr_cache_root, folder);
    if (n < 0 || (size_t)n >= sizeof(g_jsr_fg_root)) return VK_NULL_HANDLE;
    return jsr_pipeline_begin(s, g_jsr_fg_root, g_dev, g_vk.GetDeviceProcAddr, &p);
}

/* The separate GPU ZeroFG cache keeps its existing policy and lifetime. */
static int jsr_pipeline_active(void) {
    return g_jsr_cfg.pipeline_cache == 1 && g_jsr_pipelines.cache && g_jsr_pipelines.owner == g_dev;
}
static void jsr_pipeline_built(void) {
    if (jsr_pipeline_active()) g_jsr_pipeline_dirty = 1;
}
static void jsr_checkpoint_pipelines(void) {
    if (!g_jsr_pipeline_dirty) return;
    g_jsr_pipeline_dirty = 0;
    if (g_jsr_cfg.pipeline_cache == 1)
        jsr_pipeline_checkpoint(&g_jsr_writer, &g_jsr_pipelines, g_jsr_cache_root, g_dev);
}
static void jsr_close_pipelines(void) {
#ifdef JSR_PREPARE_ALTERNATE
    jsr_prepare_finish();
#endif
    if (g_jsr_pipelines.owner == g_dev) {
        g_jsr_pipeline_dirty = 0;
        jsr_pipeline_finish(&g_jsr_writer);
    }
    jsr_pipeline_end(&g_jsr_pipelines, g_jsr_cache_root, g_dev, g_jsr_cfg.pipeline_cache == 1);
    jsr_pipeline_end(&g_jsr_fg_pipelines, g_jsr_fg_root, g_dev,
                     g_jsr_cfg.pipeline_cache == JSR_CACHE_FG);
    g_jsr_fg_checked = 0;
}

#ifdef JSR_CACHE_SPLIT_SR
/* Bound the shared SR/FG cache to the two measured Android combinations.
 * The separate FG-only folder selection is independent of this option. */
static enum jsr_cache_driver jsr_qualified_cache_driver(const VkPhysicalDeviceProperties *p) {
    static const uint8_t empty[VK_UUID_SIZE] = {0};
    if (!g_vk.GetPhysicalDeviceProperties2 || p->apiVersion < VK_API_VERSION_1_2 ||
        p->vendorID != 0x5143u || !p->deviceID ||
        !memcmp(p->pipelineCacheUUID, empty, sizeof(empty))) return JSR_CACHE_UNKNOWN;
    VkPhysicalDeviceDriverProperties driver = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &driver};
    g_vk.GetPhysicalDeviceProperties2(g_pd, &p2);
    if (driver.driverID == VK_DRIVER_ID_QUALCOMM_PROPRIETARY && p->driverVersion == 2150252597u &&
        !strcmp(p->deviceName, "Adreno (TM) 740")) return JSR_CACHE_SYSTEM;
    if (driver.driverID == VK_DRIVER_ID_MESA_TURNIP && p->driverVersion == 109457507u &&
        !strcmp(p->deviceName, "Turnip Adreno (TM) 740")) return JSR_CACHE_TURNIP;
    return JSR_CACHE_UNKNOWN;
}
#endif

static VkPipelineCache jsr_pipelines(void) {
    if (g_jsr_cfg.pipeline_cache != 1 || !g_vk.GetPhysicalDeviceProperties || !g_pd || !g_dev) return VK_NULL_HANDLE;
    if (g_jsr_pipelines.tried)
        return g_jsr_pipelines.owner == g_dev ? g_jsr_pipelines.cache : VK_NULL_HANDLE;
    jsr_pipeline_root();
    VkPhysicalDeviceProperties p;
    g_vk.GetPhysicalDeviceProperties(g_pd, &p);
#ifdef JSR_CACHE_SPLIT_SR
    g_jsr_pipelines.slot = jsr_qualified_cache_driver(&p);
    if (g_jsr_pipelines.slot == JSR_CACHE_UNKNOWN) {
        g_jsr_pipelines.tried = 1;
        return VK_NULL_HANDLE;
    }
#endif
    return jsr_pipeline_begin(&g_jsr_pipelines, g_jsr_cache_root, g_dev, g_vk.GetDeviceProcAddr, &p);
}
/* Borrow for a single pipeline creation on the render thread. The FG
 * engine can be prepared before the first effects pass. Never retain
 * the handle in the engine or export it from the compositor library. */
__attribute__((visibility("hidden")))
VkPipelineCache vkp_effects_pipeline_cache(VkDevice device) {
    if (!device || device != g_dev || !g_pd) return VK_NULL_HANDLE;
    if (!g_jsr_last_poll_ns) jsr_poll_conf();
    if (g_jsr_cfg.pipeline_cache == JSR_CACHE_FG) return jsr_fg_cache();
    return jsr_pipelines();
}
#else
#define jsr_pipelines() VK_NULL_HANDLE
#define jsr_pipeline_active() 0
#define jsr_pipeline_built() ((void)0)
#define jsr_checkpoint_pipelines() ((void)0)
#endif

static void jsr_release_objects(void) {
    g_knot_extent.last = 0;
    if (!g_dev) return;
#if defined(DD_ZERO_PRIVATE) || defined(DD_ZERO_REPLAY)
    jsr_close_pipelines();
#endif
    jsr_dump_buffers_destroy();
    jsr_probe_destroy();
    jsr_hist_destroy();
    jsr_acc_destroy();
    jsr_motion_destroy();
    VkPipeline *pipes[] = {&g_spatial_pipe, &g_scene_pipe, &g_jsr_pipe, &g_detail_pipe, &g_mot_pipe, &g_cam_pipe,
        &g_grid_first_pipe, &g_grid_hidden_pipe, &g_hd15_pipe, &g_hd15_tail, &g_hd20_pipe, &g_hd_q8_pipe,
        &g_hd_cont_pipe, &g_fold_pipe};
    for (size_t i = 0; i < sizeof(pipes) / sizeof(*pipes); i++) {
        if (*pipes[i]) g_vk.DestroyPipeline(g_dev, *pipes[i], NULL);
        *pipes[i] = VK_NULL_HANDLE;
    }
    g_scene_attempted = g_detail_attempted = 0;
    if (g_jsr_pool) g_vk.DestroyDescriptorPool(g_dev, g_jsr_pool, NULL);
    if (g_grid_continuous) g_vk.UnmapMemory(g_dev, g_grid_ubo_mem);
    g_grid_continuous = NULL;
    if (g_grid_ubo_buf) g_vk.DestroyBuffer(g_dev, g_grid_ubo_buf, NULL);
    if (g_grid_ubo_mem) g_vk.FreeMemory(g_dev, g_grid_ubo_mem, NULL);
    VkPipelineLayout *layouts[] = {&g_scene_pl, &g_jsr_pl, &g_mot_pl, &g_cam_pl, &g_grid_first_pl, &g_grid_hidden_pl,
        &g_hd_pl, &g_fold_pl};
    for (size_t i = 0; i < sizeof(layouts) / sizeof(*layouts); i++) {
        if (*layouts[i]) g_vk.DestroyPipelineLayout(g_dev, *layouts[i], NULL);
        *layouts[i] = VK_NULL_HANDLE;
    }
    VkDescriptorSetLayout *sets[] = {&g_mot_dsl, &g_jsr_dsl, &g_hd_dsl, &g_fold_dsl, &g_grid_ubo_dsl, &g_grid_src_dsl,
        &g_grid_pair_dsl};
    for (size_t i = 0; i < sizeof(sets) / sizeof(*sets); i++) {
        if (*sets[i]) g_vk.DestroyDescriptorSetLayout(g_dev, *sets[i], NULL);
        *sets[i] = VK_NULL_HANDLE;
    }
    if (g_grid_rp) g_vk.DestroyRenderPass(g_dev, g_grid_rp, NULL);
    g_grid_state = g_fold_state = 0;
    g_temporal_state = g_probe_state = 0;
    g_grid_attempted = 0;
    g_jsr_pool = VK_NULL_HANDLE; g_grid_ubo_buf = VK_NULL_HANDLE; g_grid_ubo_mem = VK_NULL_HANDLE;
    g_grid_rp = VK_NULL_HANDLE;
    g_grid_ubo_first_ds = VK_NULL_HANDLE; g_grid_ubo_hidden_ds = VK_NULL_HANDLE; g_grid_ubo_head_ds = VK_NULL_HANDLE;
    g_cam_ds = VK_NULL_HANDLE;
    g_vk_create_compute_pipelines = NULL;
    g_vk_cmd_dispatch = NULL;
    memset(g_jsr_ds, 0, sizeof(g_jsr_ds));
    memset(g_mot_ds, 0, sizeof(g_mot_ds));
    memset(g_grid_src_ds, 0, sizeof(g_grid_src_ds));
    memset(g_grid_pair_ds, 0, sizeof(g_grid_pair_ds));
    memset(g_hd_ds, 0, sizeof(g_hd_ds));
    memset(g_fold_ds, 0, sizeof(g_fold_ds));
}

static void jsr_destroy(void) {
    jsr_focus_close();
    if (!g_dev) return;
    jsr_release_objects();
    zsr_destroy();
}

static VkResult jsr_compile_compute(VkDevice device, PFN_vkCreateComputePipelines compile, VkPipelineCache cache,
                                    VkShaderModule comp, VkPipelineLayout pl, const VkSpecializationInfo *spec,
                                    VkPipeline *pipeline) {
    VkComputePipelineCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_COMPUTE_BIT,
            .module = comp,
            .pName = "main",
            .pSpecializationInfo = spec
        },
        .layout = pl
    };
    return compile(device, cache, 1, &ci, NULL, pipeline);
}

static VkPipeline jsr_compute_pipeline(const uint32_t *comp_code, size_t comp_size,
                                       VkPipelineLayout pl, const char *name,
                                       const VkSpecializationInfo *spec) {
    if (!g_vk_create_compute_pipelines) return VK_NULL_HANDLE;
    VkShaderModule comp = shader(comp_code, comp_size);
    if (!comp) { droiddeck_log("error", "effects: %s: vkCreateShaderModule failed", name); return VK_NULL_HANDLE; }
    VkPipeline p = VK_NULL_HANDLE;
    VkResult r = jsr_compile_compute(g_dev, g_vk_create_compute_pipelines, jsr_pipelines(), comp, pl, spec, &p);
    g_vk.DestroyShaderModule(g_dev, comp, NULL);
    if (r != VK_SUCCESS) { droiddeck_log("error", "effects: %s: vkCreateComputePipelines %d", name, (int)r); return VK_NULL_HANDLE; }
    jsr_pipeline_built();
    return p;
}

enum { JSR_TARGETS = 5 };      /* the most pictures one pass draws */
/* Keep cache preparation and on-demand compilation on identical graphics state.
 * The caller supplies both the device dispatch and the cache it owns. */
static VkResult jsr_compile_targets(VkDevice device, PFN_vkCreateGraphicsPipelines compile, VkPipelineCache cache,
                                    VkShaderModule vert, VkShaderModule frag, VkRenderPass rp, VkPipelineLayout pl,
                                    uint32_t targets, VkPipeline *pipeline) {
    VkPipelineShaderStageCreateInfo st[2] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vert, .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = frag, .pName = "main"}
    };
    VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                 .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP};
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                           .dynamicStateCount = 2, .pDynamicStates = dyn};
    VkPipelineViewportStateCreateInfo vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                                            .viewportCount = 1, .scissorCount = 1};
    VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                 .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE,
                                                 .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f};
    VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                               .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    VkPipelineColorBlendAttachmentState ba[JSR_TARGETS];
    for (int i = 0; i < JSR_TARGETS; i++) ba[i] = (VkPipelineColorBlendAttachmentState){.blendEnable = VK_FALSE, .colorWriteMask = 0xF};
    VkPipelineColorBlendStateCreateInfo cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                              .attachmentCount = targets, .pAttachments = ba};
    VkGraphicsPipelineCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2,
                                       .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia,
                                       .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms,
                                       .pColorBlendState = &cb, .pDynamicState = &ds, .layout = pl,
                                       .renderPass = rp, .subpass = 0};
    return compile(device, cache, 1, &pi, NULL, pipeline);
}

static VkPipeline jsr_targets_pipeline(VkShaderModule vert, const uint32_t *frag_code, size_t frag_size,
                                       VkRenderPass rp, VkPipelineLayout pl, const char *name, uint32_t targets) {
    VkShaderModule frag = shader(frag_code, frag_size);
    if (!frag) { droiddeck_log("error", "effects: %s: vkCreateShaderModule failed", name); return VK_NULL_HANDLE; }
    VkPipeline p = VK_NULL_HANDLE;
    VkResult r = jsr_compile_targets(g_dev, g_vk.CreateGraphicsPipelines, jsr_pipelines(),
                                     vert, frag, rp, pl, targets, &p);
    g_vk.DestroyShaderModule(g_dev, frag, NULL);
    if (r != VK_SUCCESS) { droiddeck_log("error", "effects: %s: vkCreateGraphicsPipelines %d", name, (int)r); return VK_NULL_HANDLE; }
    jsr_pipeline_built();
    return p;
}

/* DroidDeck's single-target helper always passes VK_NULL_HANDLE. Use the
 * same graphics state with one target so these SR pipelines join the cache. */
static VkPipeline jsr_single_pipeline(VkShaderModule vert, const uint32_t *frag_code, size_t frag_size,
                                      VkRenderPass rp, const char *name, VkPipelineLayout pl) {
    return jsr_targets_pipeline(vert, frag_code, frag_size, rp, pl, name, 1);
}

static VkPipeline jsr_mrt_pipeline(VkShaderModule vert, const uint32_t *frag_code, size_t frag_size,
                                   VkRenderPass rp, VkPipelineLayout pl, const char *name) {
    return jsr_targets_pipeline(vert, frag_code, frag_size, rp, pl, name, 2);
}

/* later: stages that may use the pictures afterwards, besides fragment and compute shaders. */
static int jsr_color_passes(const VkFormat *format, int n, VkPipelineStageFlags later, VkRenderPass *out) {
    const VkAccessFlags use = later & VK_PIPELINE_STAGE_TRANSFER_BIT ? VK_ACCESS_TRANSFER_READ_BIT : 0;
    VkAttachmentDescription atts[JSR_TARGETS];
    VkAttachmentReference refs[JSR_TARGETS];
    for (int i = 0; i < n; i++) {
        atts[i] = (VkAttachmentDescription){
            .format = format[i],
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
        };
        refs[i] = (VkAttachmentReference){.attachment = (uint32_t)i, .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    }
    VkSubpassDescription sub = {
        .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .colorAttachmentCount = (uint32_t)n, .pColorAttachments = refs
    };
    VkSubpassDependency deps[2] = {
        {.srcSubpass = VK_SUBPASS_EXTERNAL, .dstSubpass = 0,
         .srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | later,
         .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
         .srcAccessMask = VK_ACCESS_SHADER_READ_BIT | use, .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT},
        {.srcSubpass = 0, .dstSubpass = VK_SUBPASS_EXTERNAL,
         .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
         .dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | later,
         .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | use}
    };
    VkRenderPassCreateInfo rpi = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .attachmentCount = (uint32_t)n, .pAttachments = atts,
        .subpassCount = 1, .pSubpasses = &sub,
        .dependencyCount = 2, .pDependencies = deps
    };
    VkRenderPass pass;
    if (g_vk.CreateRenderPass(g_dev, &rpi, NULL, &pass) != VK_SUCCESS) return 0;
    *out = pass;
    return 1;
}
static int jsr_mrt_pass(VkFormat format, VkRenderPass *out) {
    return jsr_color_passes((VkFormat[]){format, format}, 2, 0, out);
}

/* n sets of one layout. */
static int jsr_sets(VkDescriptorSetLayout layout, uint32_t n, VkDescriptorSet *out) {
    VkDescriptorSetLayout layouts[JSR_HIST_N * 2];
    for (uint32_t i = 0; i < n; i++) layouts[i] = layout;
    const VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = g_jsr_pool, .descriptorSetCount = n, .pSetLayouts = layouts};
    return g_vk.AllocateDescriptorSets(g_dev, &ai, out) == VK_SUCCESS;
}

#include "jsr_motion.h"

/* The accumulator's cursors (jsr_acc.h). warm means the tiles hold the
 * last frame's motion. depth counts distinct resolves up to one cycle. */
struct jsr_acc_cursor { int head, bank, valid, warm, ready, voted, turn, depth, post_ready; uint32_t tick; };
/* What each source slot was labelled, for the accumulator's own check of it. */
static struct jsr_acc_label g_acc_label[JSR_HIST_N];

/* The presenter can abandon a recording after SR, for example when all
 * display buffers are busy. Save the cursors and layout flags that one
 * recording can change. Images and probe pixels stay in place. */
static struct jsr_checkpoint {
    struct jsr_history history;
    struct jsr_identity identity;
    uint64_t commit_display;
    uint64_t post_sources;
    VkImage scene;
    int head, grid, probe, yflip;
    float jx, jy;
    uint32_t run, run_pos, draws;
    int color, residual, packed, motion, camera, rolling;
    uint64_t motion_frame;
    int motion_head, motion_valid, motion_bank;
    float cam_lo, cam_hi;
    struct jsr_acc_cursor acc;
    struct jsr_acc_label label;
} g_jsr_previous;

static struct jsr_acc_cursor *jsr_acc_cursors(void);

static void jsr_track_recording(VkCommandBuffer cmd) {
    if (!cmd || g_jsr_submit.provisional || (!g_jsr_submit.unbound && cmd != g_jsr_submit.command)) return;
    const int next = (g_jsr_head + 1) % g_jsr_slots;
    g_jsr_previous = (struct jsr_checkpoint){
        .history=g_jsr_history, .identity=g_jsr_identity, .commit_display=g_commit_display, .scene=g_jsr_last_scene,
        .post_sources=g_jsr_post_sources,
        .head=g_jsr_head, .grid=g_jsr_grid_cached, .probe=g_probe_wr, .yflip=g_verify.yflip,
        .jx=g_jsr_jx[next], .jy=g_jsr_jy[next], .label=g_acc_label[next],
        .color=g_jsr_hist[0].initialized, .residual=g_res_img.initialized, .packed=g_q8_img.initialized,
        .motion=g_mot_img.initialized, .camera=g_cam_img.initialized,
        .rolling=g_motion_history.pair[0].initialized,
        .motion_frame=g_motion_history.frame, .motion_head=g_motion_history.head,
        .motion_valid=g_motion_history.valid, .motion_bank=g_motion_history.bank,
        .cam_lo=g_motion_history.cam_lo, .cam_hi=g_motion_history.cam_hi,
    };
    g_jsr_previous.acc = *jsr_acc_cursors();
    g_jsr_submit.provisional = cmd;
}

/* Only a matching queue submission commits the resolve. A missing
 * tail after an early fold also forces a restart at input begin. */
static void jsr_discard_recording(void) {
    g_jsr_history = g_jsr_previous.history;
    g_jsr_identity = g_jsr_previous.identity;
    g_commit_display = g_jsr_previous.commit_display;
    g_jsr_post_sources = g_jsr_previous.post_sources;
    g_commit_command = VK_NULL_HANDLE;
    g_jsr_last_scene = g_jsr_previous.scene;
    g_jsr_head = g_jsr_previous.head;
    g_jsr_grid_cached = g_jsr_previous.grid;
    const int next = (g_jsr_head + 1) % g_jsr_slots;
    g_jsr_jx[next] = g_jsr_previous.jx;
    g_jsr_jy[next] = g_jsr_previous.yflip == g_verify.yflip ? g_jsr_previous.jy : -g_jsr_previous.jy;
    /* That slot still contains the submitted picture. A new Y convention,
     * if detected while recording, applies to every slot including this one. */
    g_acc_label[next] = g_jsr_previous.label;
    if (g_jsr_previous.yflip != g_verify.yflip) g_acc_label[next].yflip = g_verify.yflip;
    /* A crop consumed from a prior submission remains valid. Never read
     * back the crop recorded for the discarded command. */
    if (g_probe_wr != g_jsr_previous.probe) {
        g_probe_wr = g_jsr_previous.probe;
        g_probe_armed[g_probe_wr] = 0;
    }
    if (!g_jsr_reset_pending) {
        g_verify.run = g_jsr_previous.run;
        g_verify.run_pos = g_jsr_previous.run_pos;
        g_verify.run_draws[(g_verify.run_pos + 1) % JITTER_SHM_RING] = g_jsr_previous.draws;
    }
    /* The color taps are initialized together, as are both rolling taps. */
    for (int i = 0; i < g_jsr_slots; i++) g_jsr_hist[i].initialized = g_jsr_previous.color;
    g_res_img.initialized = g_jsr_previous.residual;
    g_q8_img.initialized = g_jsr_previous.packed;
    g_mot_img.initialized = g_jsr_previous.motion;
    g_cam_img.initialized = g_jsr_previous.camera;
    g_motion_history.pair[0].initialized = g_motion_history.pair[1].initialized = g_jsr_previous.rolling;
    g_motion_history.frame = g_jsr_previous.motion_frame;
    g_motion_history.head = g_jsr_previous.motion_head;
    g_motion_history.valid = g_jsr_previous.motion_valid;
    g_motion_history.bank = g_jsr_previous.motion_bank;
    g_motion_history.cam_lo = g_jsr_previous.cam_lo;
    g_motion_history.cam_hi = g_jsr_previous.cam_hi;
    *jsr_acc_cursors() = g_jsr_previous.acc;
    g_jsr_dump_pending = 0;
}

/* The compositor can retry vkCreateDevice without its original feature
 * chain. Inspect the chain that succeeded, never infer enablement from
 * physical device support or the GPU name. */
void vkp_effects_device_features(const void *enabled) {
    g_grid_extended = g_async_supported = 0;
    for (const VkBaseInStructure *it = enabled; it; it = it->pNext) {
        if (it->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2) {
            const VkPhysicalDeviceFeatures2 *f = (const VkPhysicalDeviceFeatures2 *)it;
            g_grid_extended = f->features.shaderStorageImageExtendedFormats == VK_TRUE;
        } else if (it->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES) {
            const VkPhysicalDeviceVulkan12Features *f = (const VkPhysicalDeviceVulkan12Features *)it;
            g_async_supported = f->timelineSemaphore == VK_TRUE;
        }
    }
}

static int jsr_format_supports(VkFormat fmt, VkFormatFeatureFlags need) {
    if (!g_vk.GetPhysicalDeviceFormatProperties2) return 0;
    VkFormatProperties2 p = {.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2};
    g_vk.GetPhysicalDeviceFormatProperties2(g_pd, fmt, &p);
    return (p.formatProperties.optimalTilingFeatures & need) == need;
}

static int jsr_compute_available(void) {
    if (!g_vk_create_compute_pipelines)
        g_vk_create_compute_pipelines = (PFN_vkCreateComputePipelines)g_vk.GetDeviceProcAddr(g_dev, "vkCreateComputePipelines");
    if (!g_vk_cmd_dispatch)
        g_vk_cmd_dispatch = (PFN_vkCmdDispatch)g_vk.GetDeviceProcAddr(g_dev, "vkCmdDispatch");
    return g_vk_create_compute_pipelines && g_vk_cmd_dispatch;
}

#include "jsr_acc.h"
#ifdef JSR_PREPARE_ALTERNATE
#include "jsr_post_prepare.h"
#endif

/* The accumulator has no use for the detail filter. Asked for all the same, it changes nothing. */
static int jsr_detail(void) { return g_jsr_cfg.temporal_detail && !(g_jsr_cfg.tsr && g_acc_prog.state >= 0); }

static struct jsr_acc_cursor *jsr_acc_cursors(void) { return &g_acc.c; }

/* No Grid weights, storage images or HTP descriptors on this path. */
static int jsr_objects_ensure(void) {
    if (g_spatial_pipe) return 0;
    if (!g_dev || !g_rp || !g_sampler) return -1;

    /* Descriptor set layouts */
    VkDescriptorSetLayoutBinding b8[8];
    for (int i = 0; i < 8; i++) {
        b8[i] = (VkDescriptorSetLayoutBinding){
            .binding = (uint32_t)i, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT
        };
    }
    VkDescriptorSetLayoutCreateInfo dli8 = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 8, .pBindings = b8};
    if (g_vk.CreateDescriptorSetLayout(g_dev, &dli8, NULL, &g_mot_dsl) != VK_SUCCESS) goto fail;

    VkDescriptorSetLayoutCreateInfo dli7 = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 7, .pBindings = b8};
    if (g_vk.CreateDescriptorSetLayout(g_dev, &dli7, NULL, &g_jsr_dsl) != VK_SUCCESS) goto fail;

    VkDescriptorSetLayoutCreateInfo dli1 = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = b8};
    if (g_vk.CreateDescriptorSetLayout(g_dev, &dli1, NULL, &g_grid_src_dsl) != VK_SUCCESS) goto fail;

    /* Pipeline layouts */
    VkPushConstantRange pcr_g = {.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, .offset = 0, .size = sizeof(struct pc_grid_pass)};
    VkPipelineLayoutCreateInfo pli_mot = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &g_mot_dsl,
                                          .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr_g};
    if (g_vk.CreatePipelineLayout(g_dev, &pli_mot, NULL, &g_mot_pl) != VK_SUCCESS) goto fail;

    VkPushConstantRange pcr_c = {.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, .offset = 0, .size = sizeof(struct pc_cam_pass)};
    VkPipelineLayoutCreateInfo pli_cam = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &g_grid_src_dsl,
                                          .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr_c};
    if (g_vk.CreatePipelineLayout(g_dev, &pli_cam, NULL, &g_cam_pl) != VK_SUCCESS) goto fail;

    VkPushConstantRange pcr_j = {.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, .offset = 0, .size = sizeof(struct pc_jsr)};
    VkPipelineLayoutCreateInfo pli_j = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &g_jsr_dsl,
                                        .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr_j};
    if (g_vk.CreatePipelineLayout(g_dev, &pli_j, NULL, &g_jsr_pl) != VK_SUCCESS) goto fail;

    /* The same pool can later hold both optional descriptor families. */
    VkDescriptorPoolSize ps[4] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 192},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 8},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 24},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 8}
    };
    VkDescriptorPoolCreateInfo dpi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                      .maxSets = 72, .poolSizeCount = 4, .pPoolSizes = ps};
    if (g_vk.CreateDescriptorPool(g_dev, &dpi, NULL, &g_jsr_pool) != VK_SUCCESS) goto fail;

    /* Allocate image descriptor sets (updated in jsr_hist_ensure once images exist) */
    if (!jsr_sets(g_jsr_dsl, JSR_HIST_N, g_jsr_ds) || !jsr_sets(g_mot_dsl, JSR_HIST_N, g_mot_ds) ||
        !jsr_sets(g_grid_src_dsl, 1, &g_cam_ds)) goto fail;

    VkShaderModule vert = shader(upscale_vert_code, sizeof(upscale_vert_code));
    if (!vert) goto fail;
    g_spatial_pipe = jsr_single_pipeline(vert, jitter_spatial_code,
            sizeof(jitter_spatial_code), g_rp, "thor_jitter_spatial", g_jsr_pl);
    g_vk.DestroyShaderModule(g_dev, vert, NULL);
    if (!g_spatial_pipe) goto fail;
    return 0;
fail:
    /* The independent display filter may still own live targets. */
    jsr_release_objects();
    return -1;
}

/* Wait for a valid phase record. A spatial-only session, including a game
 * which skipped jitter, never needs temporal pipelines or probe readback. */
static int jsr_temporal_ensure(void) {
    if (g_temporal_state) return g_temporal_state > 0;
    VkShaderModule vert = shader(upscale_vert_code, sizeof(upscale_vert_code));
    if (vert) {
        g_jsr_pipe = jsr_single_pipeline(vert, jitter_sr_code,
                sizeof(jitter_sr_code), g_rp, "thor_jitter_sr_grid", g_jsr_pl);
        g_mot_pipe = jsr_single_pipeline(vert, jitter_motion_code, sizeof(jitter_motion_code), g_rp, "thor_jitter_motion", g_mot_pl);
        g_cam_pipe = jsr_single_pipeline(vert, jitter_cam_code, sizeof(jitter_cam_code), g_rp, "thor_jitter_cam", g_cam_pl);
        g_vk.DestroyShaderModule(g_dev, vert, NULL);
    }
    g_temporal_state = g_jsr_pipe && g_mot_pipe && g_cam_pipe ? 1 : -1;
    if (g_temporal_state < 0)
        droiddeck_log("effects", "ZeroSR motion unavailable, using spatial reconstruction");
    return g_temporal_state > 0;
}

/* For spatial Grid alone, read the same source as the first layer.
 * Set 1 is compatible with the effect chain's single fragment sampler.
 * Its descriptor stays with the scene across queue and context rotations.
 * Keep the history and HTP variants on their original layout. */
static int jsr_scene_ready(void) {
    if (g_scene_attempted) return g_scene_pipe != VK_NULL_HANDLE;
    g_scene_attempted = 1;
    const VkDescriptorSetLayout sets[] = {g_jsr_dsl, g_grid_src_dsl};
    const VkPushConstantRange pc = {.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                     .size = sizeof(struct pc_jsr)};
    const VkPipelineLayoutCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 2, .pSetLayouts = sets, .pushConstantRangeCount = 1, .pPushConstantRanges = &pc};
    VkPipelineLayout layout;
    if (g_vk.CreatePipelineLayout(g_dev, &ci, NULL, &layout) != VK_SUCCESS) return 0;
    VkShaderModule vert = shader(upscale_vert_code, sizeof(upscale_vert_code));
    if (vert) {
        g_scene_pipe = jsr_single_pipeline(vert, jitter_scene_code,
            sizeof(jitter_scene_code), g_rp, "zero_grid_scene", layout);
        g_vk.DestroyShaderModule(g_dev, vert, NULL);
    }
    if (!g_scene_pipe) {
        g_vk.DestroyPipelineLayout(g_dev, layout, NULL);
        return 0;
    }
    g_scene_pl = layout;
    return 1;
}

/* A runtime branch in the fragment shader increased even the cost of
 * spatial-only frames on Turnip. Keep the original program unchanged and
 * retain both handles until device retirement for safe live A/B switches. */
static VkPipeline jsr_resolve_pipeline(int locked) {
    if (!locked || g_temporal_state != 1) return g_spatial_pipe;
    if (!g_jsr_cfg.temporal_detail) return g_jsr_pipe;
    if (!g_detail_attempted) {
        g_detail_attempted = 1;
        VkShaderModule vert = shader(upscale_vert_code, sizeof(upscale_vert_code));
        if (vert) {
            g_detail_pipe = jsr_single_pipeline(vert, jitter_detail_code,
                sizeof(jitter_detail_code), g_rp, "zero_temporal_detail", g_jsr_pl);
            g_vk.DestroyShaderModule(g_dev, vert, NULL);
        }
        if (!g_detail_pipe)
            droiddeck_log("effects", "ZeroSR fine detail unavailable, retaining normal temporal filter");
    }
    return g_detail_pipe ? g_detail_pipe : g_jsr_pipe;
}

/* A failed allocation can leave an unbound buffer handle. Only record a
 * copy when both mappings succeeded, and never retry on every frame. */
static int jsr_probe_ensure(void) {
    if (g_probe_state) return g_probe_state > 0;
    for (int i = 0; i < 2; i++) {
        g_probe_ptr[i] = jsr_readback_buffer(&g_probe_buf[i], &g_probe_mem[i],
            (VkDeviceSize)JSR_PROBE_W * JSR_PROBE_H * 4ull, VK_BUFFER_USAGE_TRANSFER_DST_BIT, 0, NULL, NULL);
        if (!g_probe_ptr[i]) {
            jsr_probe_destroy();
            g_probe_state = -1;
            droiddeck_log("effects", "ZeroSR TAA probe unavailable, readback allocation failed");
            return 0;
        }
    }
    g_probe_state = 1;
    return 1;
}

/* One luma-fold pipeline is sufficient for both HTP geometries. */
static int jsr_fold_ensure(void) {
    if (g_fold_state) return g_fold_state > 0;
    if (!jsr_compute_available()) goto fail;
    VkDescriptorSetLayoutBinding bfold[2] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,         .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT}
    };
    VkDescriptorSetLayoutCreateInfo dlifold = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = bfold};
    if (g_vk.CreateDescriptorSetLayout(g_dev, &dlifold, NULL, &g_fold_dsl) != VK_SUCCESS) goto fail;

    VkPushConstantRange pcr_fold = {.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .offset = 0, .size = sizeof(struct pc_luma_fold)};
    VkPipelineLayoutCreateInfo pli_fold = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &g_fold_dsl,
                                           .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr_fold};
    if (g_vk.CreatePipelineLayout(g_dev, &pli_fold, NULL, &g_fold_pl) != VK_SUCCESS) goto fail;

    if (!jsr_sets(g_fold_dsl, JSR_HIST_N * 2, &g_fold_ds[0][0])) goto fail;

    g_fold_pipe = jsr_compute_pipeline(luma_fold_code, sizeof(luma_fold_code), g_fold_pl, "thor_npu_luma_fold", NULL);
    if (!g_fold_pipe) goto fail;
    g_fold_state = 1;
    return 1;
fail:
    g_fold_state = -1;
    droiddeck_log("effects", "ZeroSR HTP fold unavailable, no neural correction");
    return 0;
}

/* Optional objects remain owned by jsr_destroy, including partial builds.
 * Never tear down a shared pipeline under an in-flight command buffer. */
static int jsr_grid_build(void) {
    if (!g_grid_extended || !jsr_compute_available() ||
        !jsr_format_supports(VK_FORMAT_R8_UNORM, VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
            VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) ||
        !jsr_format_supports(VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT))
        goto fail;

    if (!jsr_mrt_pass(VK_FORMAT_R16G16B16A16_SFLOAT, &g_grid_rp)) goto fail;

    VkDescriptorSetLayoutBinding b8[2];
    for (int i = 0; i < 2; i++) {
        b8[i] = (VkDescriptorSetLayoutBinding){
            .binding = (uint32_t)i, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT
        };
    }
    VkDescriptorSetLayoutCreateInfo dli2 = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = b8};
    if (g_vk.CreateDescriptorSetLayout(g_dev, &dli2, NULL, &g_grid_pair_dsl) != VK_SUCCESS) goto fail;

    VkDescriptorSetLayoutBinding bhd[3] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
        {.binding = 2, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT}
    };
    VkDescriptorSetLayoutCreateInfo dlihd = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 3, .pBindings = bhd};
    if (g_vk.CreateDescriptorSetLayout(g_dev, &dlihd, NULL, &g_hd_dsl) != VK_SUCCESS) goto fail;

    VkDescriptorSetLayoutBinding bu = {
        .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
        .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT
    };
    VkDescriptorSetLayoutCreateInfo dliu = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &bu};
    if (g_vk.CreateDescriptorSetLayout(g_dev, &dliu, NULL, &g_grid_ubo_dsl) != VK_SUCCESS) goto fail;

    /* Pipeline layouts */
    VkPushConstantRange pcr_g = {.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, .offset = 0, .size = sizeof(struct pc_grid_pass)};
    VkDescriptorSetLayout sets_gf[2] = {g_grid_src_dsl, g_grid_ubo_dsl};
    VkPipelineLayoutCreateInfo pli_gf = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 2, .pSetLayouts = sets_gf,
                                         .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr_g};
    if (g_vk.CreatePipelineLayout(g_dev, &pli_gf, NULL, &g_grid_first_pl) != VK_SUCCESS) goto fail;

    VkDescriptorSetLayout sets_gh[2] = {g_grid_pair_dsl, g_grid_ubo_dsl};
    VkPipelineLayoutCreateInfo pli_gh = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 2, .pSetLayouts = sets_gh,
                                         .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr_g};
    if (g_vk.CreatePipelineLayout(g_dev, &pli_gh, NULL, &g_grid_hidden_pl) != VK_SUCCESS) goto fail;

    VkPushConstantRange pcr_hd = {.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .offset = 0, .size = sizeof(struct pc_grid_head)};
    VkDescriptorSetLayout sets_hd[2] = {g_hd_dsl, g_grid_ubo_dsl};
    VkPipelineLayoutCreateInfo pli_hd = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 2, .pSetLayouts = sets_hd,
                                         .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr_hd};
    if (g_vk.CreatePipelineLayout(g_dev, &pli_hd, NULL, &g_hd_pl) != VK_SUCCESS) goto fail;

    /* Keep the four fixed models immutable. The two continuous blocks use
     * the same dynamic descriptor range and are filled on geometry changes. */
    void *up = host_buffer(GRID_UBO_TOTAL_BYTES + 2 * GRID_UBO_HEAD_BYTES, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, &g_grid_ubo_buf, &g_grid_ubo_mem);
    if (!up) goto fail;
    memcpy(up, kGridWeightsBlob, GRID_UBO_TOTAL_BYTES);
    g_grid_continuous = (char *)up + GRID_UBO_TOTAL_BYTES;

    /* Allocate 3 dynamic UBO descriptor sets */
    VkDescriptorSet uds[3];
    if (!jsr_sets(g_grid_ubo_dsl, 3, uds)) goto fail;
    g_grid_ubo_first_ds = uds[0]; g_grid_ubo_hidden_ds = uds[1]; g_grid_ubo_head_ds = uds[2];
    const VkDeviceSize uranges[3] = {GRID_UBO_FIRST_BYTES, GRID_UBO_HIDDEN_BYTES, GRID_UBO_HEAD_BYTES};
    for (int i = 0; i < 3; i++) {
        VkDescriptorBufferInfo bi = {.buffer = g_grid_ubo_buf, .offset = 0, .range = uranges[i]};
        VkWriteDescriptorSet wr = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = uds[i], .dstBinding = 0,
                                   .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, .pBufferInfo = &bi};
        g_vk.UpdateDescriptorSets(g_dev, 1, &wr, 0, NULL);
    }

    if (!jsr_sets(g_grid_src_dsl, JSR_HIST_N, g_grid_src_ds) || !jsr_sets(g_grid_pair_dsl, 2, g_grid_pair_ds) ||
        !jsr_sets(g_hd_dsl, 2, g_hd_ds)) goto fail;

    VkShaderModule vert = shader(upscale_vert_code, sizeof(upscale_vert_code));
    if (!vert) goto fail;
    g_grid_first_pipe = jsr_mrt_pipeline(vert, grid_first_code, sizeof(grid_first_code), g_grid_rp, g_grid_first_pl, "thor_grid_first");
    g_grid_hidden_pipe = jsr_mrt_pipeline(vert, grid_hidden_code, sizeof(grid_hidden_code), g_grid_rp, g_grid_hidden_pl, "thor_grid_hidden");
    g_vk.DestroyShaderModule(g_dev, vert, NULL);
    if (!g_grid_first_pipe || !g_grid_hidden_pipe) goto fail;
    return 1;
fail:
    droiddeck_log("effects", "ZeroSR GPU Grid unavailable, no neural correction (extended formats enabled=%d)",
                  g_grid_extended);
    return 0;
}

/* DD's bundled Turnip 25.1.0 reports 24.99.99. Its 1.5x head can return a
 * signalled fence with the output untouched. Query the loaded driver once,
 * never the requested profile. Keep the original dispatch on other builds. */
static int jsr_grid15_split(void) {
    if (!g_vk.GetPhysicalDeviceProperties || !g_vk.GetPhysicalDeviceProperties2) return 0;
    VkPhysicalDeviceProperties p;
    g_vk.GetPhysicalDeviceProperties(g_pd, &p);
    if (p.driverVersion != VK_MAKE_VERSION(24, 99, 99) || p.apiVersion < VK_API_VERSION_1_2) return 0;
    VkPhysicalDeviceDriverProperties drv = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &drv};
    g_vk.GetPhysicalDeviceProperties2(g_pd, &p2);
    return drv.driverID == VK_DRIVER_ID_MESA_TURNIP;
}

enum { JSR_GRID15_CUT = 5, JSR_GRID15_SKIP = JSR_GRID15_CUT * (GRID_UBO_HEAD_BYTES / 9) };
_Static_assert(GRID_UBO_HEAD_BYTES == 9 * 32 * 16, "Grid15 phase stride");
_Static_assert(JSR_GRID15_CUT >= 4 && 9 - JSR_GRID15_CUT >= 4, "Grid15 shader requires at least four phases");

static VkPipeline jsr_grid15_window(int32_t first, int32_t count) {
    const int32_t constants[2] = {first, count};
    const VkSpecializationMapEntry map[2] = {{0, 0, sizeof(int32_t)}, {1, sizeof(int32_t), sizeof(int32_t)}};
    const VkSpecializationInfo spec = {.mapEntryCount = 2, .pMapEntries = map,
                                       .dataSize = sizeof(constants), .pData = constants};
    return jsr_compute_pipeline(grid_head15_code, sizeof(grid_head15_code), g_hd_pl,
                                first ? "thor_grid_head15_tail" : "thor_grid_head15", &spec);
}

static VkPipeline jsr_grid15_create(void) {
    if (!jsr_grid15_split())
        return jsr_compute_pipeline(grid_head15_code, sizeof(grid_head15_code), g_hd_pl, "thor_grid_head15", NULL);
    /* The dynamic descriptor spans one complete head. Its second offset
     * must leave that full range inside the blob for every 1.5x model. */
    for (int i = 0; i < GRID_MODEL_COUNT; ++i) {
        const struct grid_model_desc *md = &kGridModels[i];
        if (md->side == 3 && (uint64_t)md->off_head + JSR_GRID15_SKIP + GRID_UBO_HEAD_BYTES > GRID_UBO_TOTAL_BYTES)
            return VK_NULL_HANDLE;
    }
    VkPipeline tail = jsr_grid15_window(JSR_GRID15_CUT, 9 - JSR_GRID15_CUT);
    if (!tail) return VK_NULL_HANDLE;
    VkPipeline head = jsr_grid15_window(0, JSR_GRID15_CUT);
    if (!head) {
        g_vk.DestroyPipeline(g_dev, tail, NULL);
        return VK_NULL_HANDLE;
    }
    g_hd15_tail = tail;
    return head;
}

static VkPipeline jsr_grid_pipeline(int side) {
    return side == JSR_CONT_SIDE ? g_hd_cont_pipe : side == 3 ? g_hd15_pipe : g_hd20_pipe;
}

static int jsr_grid_ensure(int side) {
    if (!g_grid_state) g_grid_state = jsr_grid_build() ? 1 : -1;
    if (g_grid_state < 0) return 0;
    /* Compile only the head required by this scaling ratio. */
    const unsigned bit = side == JSR_CONT_SIDE ? 4u : side == 3 ? 1u : 2u;
    if (!(g_grid_attempted & bit)) {
        g_grid_attempted |= bit;
        if (side == JSR_CONT_SIDE)
            g_hd_cont_pipe = jsr_compute_pipeline(grid_continuous_code, sizeof(grid_continuous_code),
                                                 g_hd_pl, "thor_grid_continuous", NULL);
        else if (side == 3)
            g_hd15_pipe = jsr_grid15_create();
        else
            g_hd20_pipe = jsr_compute_pipeline(grid_head20_code, sizeof(grid_head20_code), g_hd_pl, "thor_grid_head20", NULL);
    }
    return jsr_grid_pipeline(side) != VK_NULL_HANDLE;
}

static int jsr_q8_ensure(void) {
    if (!g_grid_state) g_grid_state = jsr_grid_build() ? 1 : -1;
    if (g_grid_state < 0) return 0;
    if (!(g_grid_attempted & 8u)) {
        g_grid_attempted |= 8u;
        const VkBool32 packed = VK_TRUE;
        const VkSpecializationMapEntry map = {0, 0, sizeof(packed)};
        const VkSpecializationInfo spec = {1, &map, sizeof(packed), &packed};
        g_hd_q8_pipe = jsr_compute_pipeline(grid_continuous_code, sizeof(grid_continuous_code),
                                            g_hd_pl, "thor_grid_htp_decode", &spec);
    }
    return g_hd_q8_pipe != VK_NULL_HANDLE;
}

/* The scale terms are constant over a geometry, including for the packed
 * HTP feature decoder. Precompute both banks so Lite/Full switches need no
 * uploads. Only clamp the learned footprint, never the sampling positions. */
static void jsr_grid_project(int w, int h, int ow, int oh) {
    const float x = (float)w / (float)ow, y = (float)h / (float)oh;
    const float fx = 1.0f - fmaxf(x*x, 0.0625f), fy = 1.0f - fmaxf(y*y, 0.0625f);
    for (unsigned model = 0; model < 2; model++) {
        const float *weights = kGridContinuous[model];
        float folded[18 * 4];
        for (unsigned i = 0; i < 18 * 4; i++)
            folded[i] = weights[i] + fx * weights[i + 72] + fy * weights[i + 144];
        memcpy(g_grid_continuous + model * GRID_UBO_HEAD_BYTES, folded, sizeof(folded));
    }
}

static int jsr_hist_ensure(int w, int h, int ow, int oh, int gpu_grid, int htp) {
    if (w < 64 || h < 64 || ow < 64 || oh < 64) return -1;
    /* Four full input-size RGBA16F features are needed only by GPU Grid.
     * Include that requirement in the cache key, even for same-size switches. */
    const int side = htp ? jsr_npu_want_side(w,h,ow,oh) : 0;
    const int features = side == ZSR_FEATURES;
    const int packed_width = features ? 2*w : side == ZSR_KNOTS ? w : 0;
    const int residual = gpu_grid || (htp && side != ZSR_KNOTS);
    const int rw = residual ? ow : 1, rh = residual ? oh : 1;
    const int slots = jsr_history_slots(g_jsr_cfg.temporal, htp);
    if (g_jsr_hist_w == w && g_jsr_hist_h == h && g_jsr_out_w == ow && g_jsr_out_h == oh &&
        g_jsr_hist[0].img && g_res_img.img && g_res_img.w == rw && g_res_img.h == rh &&
        !!g_grid_fb[0] == gpu_grid && g_jsr_slots == slots &&
        (g_q8_img.img ? g_q8_img.w : 0) == packed_width) return 0;
    if (g_jsr_hist[0].img || g_res_img.img) {
        if (vkp_completion_unknown() || !vkp_framegen_wait_idle()) return -1;
        jsr_hist_destroy();
    }
    /* The cache hit path never writes the UBO. The idle check above retires
     * commands referencing the previous dimensions before we replace them. */
    if (gpu_grid || features) jsr_grid_project(w, h, ow, oh);
    const VkImageUsageFlags hu = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    g_jsr_slots = slots;
    for (int i = 0; i < slots; i++) {
        if (jsr_img_create(&g_jsr_hist[i], w, h, g_fx_fmt, hu) != 0) goto fail;
    }
    /* A valid sampler is required even when the shader omits the fetch.
     * HTP uploads via transfer, only Grid needs storage image support. */
    const VkImageUsageFlags ru = VK_IMAGE_USAGE_SAMPLED_BIT |
        ((gpu_grid || features) ? VK_IMAGE_USAGE_STORAGE_BIT : htp ? VK_IMAGE_USAGE_TRANSFER_DST_BIT : 0);
    if (jsr_img_create(&g_res_img, rw, rh, VK_FORMAT_R8_UNORM, ru) != 0) goto fail;

    if (packed_width && jsr_img_create(&g_q8_img, packed_width, h, VK_FORMAT_R8G8B8A8_UNORM,
            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT) != 0) goto fail;
    const VkImageUsageFlags fu = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    int mw = g_jsr_cfg.temporal ? (w + 1) / 2 : 1, mh = g_jsr_cfg.temporal ? (h + 1) / 2 : 1;
    if (jsr_img_create(&g_mot_img, mw, mh, g_fx_fmt, fu) != 0) goto fail;
    VkFramebufferCreateInfo mfi = {
        .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = g_rp,
        .attachmentCount = 1, .pAttachments = &g_mot_img.view, .width = (uint32_t)mw, .height = (uint32_t)mh, .layers = 1
    };
    if (g_vk.CreateFramebuffer(g_dev, &mfi, NULL, &g_mot_fb) != VK_SUCCESS) goto fail;

    if (jsr_img_create(&g_cam_img, 1, 1, g_fx_fmt, fu) != 0) goto fail;
    VkFramebufferCreateInfo cfi = {
        .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = g_rp,
        .attachmentCount = 1, .pAttachments = &g_cam_img.view, .width = 1, .height = 1, .layers = 1
    };
    if (g_vk.CreateFramebuffer(g_dev, &cfi, NULL, &g_cam_fb) != VK_SUCCESS) goto fail;

    for (int b = 0; gpu_grid && b < 2; b++) {
        if (jsr_img_create(&g_grid_feat[b][0], w, h, VK_FORMAT_R16G16B16A16_SFLOAT, fu) != 0 ||
            jsr_img_create(&g_grid_feat[b][1], w, h, VK_FORMAT_R16G16B16A16_SFLOAT, fu) != 0) goto fail;
        VkImageView views[2] = {g_grid_feat[b][0].view, g_grid_feat[b][1].view};
        VkFramebufferCreateInfo fi = {
            .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = g_grid_rp,
            .attachmentCount = 2, .pAttachments = views, .width = (uint32_t)w, .height = (uint32_t)h, .layers = 1
        };
        if (g_vk.CreateFramebuffer(g_dev, &fi, NULL, &g_grid_fb[b]) != VK_SUCCESS) goto fail;
    }

    /* Pre-bake the image descriptors */
    for (int i = 0; gpu_grid && i < slots; i++) zsr_bind(g_grid_src_ds[i], 0, g_sampler, g_jsr_hist[i].view);
    zsr_bind(g_cam_ds, 0, g_sampler, g_mot_img.view);
    for (int b = 0; b < (features ? 1 : gpu_grid ? 2 : 0); b++) {
        for (uint32_t k = 0; k < 2; k++) {
            const VkImageView feature = features ? g_q8_img.view : g_grid_feat[b][k].view;
            zsr_bind(g_grid_pair_ds[b], k, g_sampler, feature);
            zsr_bind(g_hd_ds[b], k, g_sampler, feature);
        }
        const VkDescriptorImageInfo ii = {.imageView = g_res_img.view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
        const VkWriteDescriptorSet wr = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_hd_ds[b], .dstBinding = 2,
                                         .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &ii};
        g_vk.UpdateDescriptorSets(g_dev, 1, &wr, 0, NULL);
    }
    /* g_mot_ds[head]: 0..7 = h0..h7. g_jsr_ds[head]: 0..3 = h0..h3, 4 = residual, 5 = motion, 6 = camera */
    for (int head = 0; head < slots; head++) {
        for (int k = 0; k < 8; k++) {
            const VkImageView tap = g_jsr_hist[jsr_history_slot(slots, head, k)].view;
            zsr_bind(g_mot_ds[head], (uint32_t)k, g_sampler, tap);
            if (k < 4) zsr_bind(g_jsr_ds[head], (uint32_t)k, g_sampler, tap);
        }
        zsr_bind(g_jsr_ds[head], 4, g_sampler, g_res_img.view);
        zsr_bind(g_jsr_ds[head], 5, g_sampler, g_mot_img.view);
        zsr_bind(g_jsr_ds[head], 6, g_sampler, g_cam_img.view);
    }
    g_jsr_hist_w = w; g_jsr_hist_h = h;
    g_jsr_out_w = ow; g_jsr_out_h = oh;
    droiddeck_log("effects", "thor-jitter-sr: allocated %d history (%dx%d) + %dx%d motion + 1x1 cam-gate + %d RGBA16F Grid planes + %dx%d R8 residual",
                  slots, w, h, mw, mh, gpu_grid ? 4 : 0, rw, rh);
    return 0;
fail:
    jsr_hist_destroy();
    return -1;
}

/* Closed-loop 240x135 jitter / TAA probe on CPU (no extra GPU stalls).
 * Returns the JSR_EVENT_* of the crop it consumed. */
static int jsr_probe_consume_ready(int slot_idx, int layout) {
    if (!g_probe_armed[slot_idx] || !g_probe_ptr[slot_idx]) return JSR_EVENT_NONE;
    g_probe_armed[slot_idx] = 0;
    struct jsr_probe_result r;
    const int yflip = g_verify.yflip;
    const int event = jsr_verify_push(&g_verify, g_probe_arm_fidx[slot_idx], g_probe_arm_jx[slot_idx],
                                      g_probe_arm_jy[slot_idx], g_probe_arm_draws[slot_idx], g_probe_ptr[slot_idx],
                                      layout, (double)g_jsr_cfg.sign, g_jsr_cfg.verify, g_jsr_cfg.auto_skip_taa,
                                      g_jsr_cfg.auto_flip_y, &r);
    const int cls = g_verify.last_cls;
    if (event == JSR_EVENT_PHASE) {
        /* Discard both pending readbacks. Rebuild every history tap and
         * the delayed worker state before trusting the new convention. */
        g_probe_armed[0] = g_probe_armed[1] = 0;
        /* The accumulator knows of the lag already, and follows the turn of its labels. */
        if (g_verify.need != 1u || g_verify.yflip != yflip) g_jsr_reset_pending = 1;
        droiddeck_log("effects", "thor-jitter-sr: TAA probe PHASE pid=%u rotation=%d yflip=%d gain=%.3f fit=%.3f miss=%.3f edges=%d (rechecking visible labels)",
                      g_verify.game, g_verify.rotation, g_verify.yflip, r.gain, r.fit_gain, r.fit_miss, r.edges);
    } else if (event == JSR_EVENT_PASS && cls == 0) {
        droiddeck_log("effects", "thor-jitter-sr: TAA probe PASS pid=%u gain=%.3f follow=%.3f mad_same=%.2f mad_cross=%.2f edges=%d (clean non-TAA 3D; hybrid active)",
                      g_verify.game, r.gain, r.follow, r.mad_same, r.mad_cross, r.edges);
    } else if (event == JSR_EVENT_PASS) {
        droiddeck_log("effects", "thor-jitter-sr: TAA probe PASS below 50 draws pid=%u gain=%.3f follow=%.3f edges=%d draws>=%u (locks at >= %u draws)",
                      g_verify.game, r.gain, r.follow, r.edges, g_verify.lo_draws, jsr_verify_floor(&g_verify));
    } else if (event == JSR_EVENT_SKIP) {
        /* Only reachable with auto_skip_taa=1: without it LOW votes count for nothing. */
        const int wide = (g_verify.flags & JITTER_SHM_FLAG_WIDE) != 0;
        jsr_write_autoskip_pid(wide ? "classic_pid" : "skip_pid", g_verify.game);
        droiddeck_log("effects", "thor-jitter-sr: TAA probe AUTO-SKIP pid=%u gain=%.3f mad_same=%.2f mad_cross=%.2f edges=%d (%s)",
                      g_verify.game, r.gain, r.mad_same, r.mad_cross, r.edges, wide
                          ? "the picture does not follow the wide pass rules; the layer tries the classic ones"
                          : "weak or uncorrelated jitter; signaling layer off -> pure ZeroSR Grid");
    } else if (event == JSR_EVENT_ORTHO) {
        jsr_write_autoskip_pid("ortho_pid", g_verify.game);
        droiddeck_log("effects", "thor-jitter-sr: TAA probe ORTHO pid=%u follow=%.3f rest_gain=%.3f texels=%d (nothing has followed the labels so far; the layer now moves an orthographic scene too)",
                      g_verify.game, r.follow, r.rest_gain, r.texels);
    } else if (event == JSR_EVENT_DEAD) {
        droiddeck_log("effects", "thor-jitter-sr: TAA probe DEAD pid=%u follow=%.3f rest_gain=%.3f mad_same=%.2f texels=%d %s50 draws (labels present, picture does not move with them; spatial only, layer left on, one window every %u frames)",
                      g_verify.game, r.follow, r.rest_gain, r.mad_same, r.texels, cls ? "<" : ">=", JSR_PROBE_BACKOFF + 5u);
    } else if (event == JSR_EVENT_FLIP) {
        /* The frames in the history moved the same way: turn their labels too,
         * and drop the crop armed with the old label. */
        for (int i = 0; i < JSR_HIST_N; i++) { g_jsr_jy[i] = -g_jsr_jy[i]; g_acc_label[i].yflip = g_verify.yflip; }
        jsr_acc_invalidate();                      /* it was drawn by the other convention */
        g_probe_armed[0] = g_probe_armed[1] = 0;
        droiddeck_log("effects", "thor-jitter-sr: TAA probe FLIP-Y pid=%u gain=%.3f gain_flip=%.3f miss=%.3f miss_flip=%.3f mad_same=%.2f edges=%d %s50 draws (the picture moves as labelled in x and opposite in y; vertical label inverted for this game, layer left as it is)",
                      g_verify.game, r.gain, r.gain_flip, r.miss, r.miss_flip, r.mad_same, r.edges, cls ? "<" : ">=");
    }
    return event;
}

static void jsr_flush_burst(void) {
    if (!g_jsr_burst_n || g_jsr_dump_rem > 0) return;
    vkp_queue_settle();
    char path[320];
    const size_t size = (size_t)g_jsr_dp_iw * (size_t)g_jsr_dp_ih * 4u;
    snprintf(path, sizeof(path), "%s/in.rgba", g_jsr_cfg.dump_dir);
    FILE *f = vkp_completion_unknown() ? NULL : fopen(path, "wb");
    if (f) {
        fwrite(g_jsr_din_ptr, size, (size_t)g_jsr_burst_n, f);
        fclose(f);
        snprintf(path, sizeof(path), "%s/burst.txt", g_jsr_cfg.dump_dir);
        if ((f = fopen(path, "w"))) {
            fprintf(f, "# %dx%d: ledger frame, phase and offset as used, locked, rotation in use, ns\n", g_jsr_dp_iw, g_jsr_dp_ih);
            for (int i = 0; i < g_jsr_burst_n; i++)
                fprintf(f, "%llu %u %.4f %.4f %d %d %llu\n", (unsigned long long)g_jsr_burst[i].fidx, g_jsr_burst[i].pid,
                        (double)g_jsr_burst[i].jx, (double)g_jsr_burst[i].jy, g_jsr_burst[i].locked, g_jsr_burst[i].rotation,
                        (unsigned long long)g_jsr_burst[i].ns);
            fclose(f);
        }
    }
    jsr_dump_buffers_destroy();
}

static void jsr_flush_pending_dump(void) {
    jsr_flush_burst();
    if (!g_jsr_dump_pending) return;
    vkp_queue_settle();
    if (vkp_completion_unknown()) { g_jsr_dump_pending = 0; return; }
    char p_in[320], p_out[320], p_meta[320];
    snprintf(p_in, sizeof(p_in), "%s/in_%02d.rgba", g_jsr_cfg.dump_dir, g_jsr_dp_idx);
    snprintf(p_out, sizeof(p_out), "%s/out_%02d.rgba", g_jsr_cfg.dump_dir, g_jsr_dp_idx);
    snprintf(p_meta, sizeof(p_meta), "%s/meta.txt", g_jsr_cfg.dump_dir);
    FILE *fi = fopen(p_in, "wb");
    if (fi && g_jsr_din_ptr) {
        fwrite(g_jsr_din_ptr, 1, (size_t)g_jsr_dp_iw * (size_t)g_jsr_dp_ih * 4u, fi);
        fclose(fi);
    }
    FILE *fo = fopen(p_out, "wb");
    if (fo && g_jsr_dout_ptr) {
        fwrite(g_jsr_dout_ptr, 1, (size_t)g_jsr_dp_ow * (size_t)g_jsr_dp_oh * 4u, fo);
        fclose(fo);
    }
    FILE *fm = fopen(p_meta, g_jsr_dp_idx == 0 ? "w" : "a");
    if (fm) {
        fprintf(fm, "idx=%02d mode=%d locked=%d gside=%d fidx=%llu pid=%u j=(%.4f,%.4f) in=%dx%d out=%dx%d yflip=%d\n",
                g_jsr_dp_idx, g_jsr_dp_mode, g_jsr_dp_locked, g_jsr_dp_gside,
                (unsigned long long)g_jsr_dp_fidx, g_jsr_dp_pid,
                (double)g_jsr_dp_jx, (double)g_jsr_dp_jy,
                g_jsr_dp_iw, g_jsr_dp_ih, g_jsr_dp_ow, g_jsr_dp_oh, g_jsr_dp_yflip);
        fclose(fm);
    }
    g_jsr_dump_pending = 0;
}

static int jsr_dump_buffers_ensure(int iw, int ih, int ow, int oh) {
    VkDeviceSize need_in = (VkDeviceSize)iw * (VkDeviceSize)ih * 4ull;
    VkDeviceSize need_out = (VkDeviceSize)ow * (VkDeviceSize)oh * 4ull;
    if (g_jsr_din_cap >= need_in && g_jsr_dout_cap >= need_out && g_jsr_din_ptr && g_jsr_dout_ptr) return 0;
    vkp_queue_settle();
    if (vkp_completion_unknown()) return -1;
    jsr_dump_buffers_destroy();
    g_jsr_din_ptr = host_buffer(need_in, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &g_jsr_din_buf, &g_jsr_din_mem);
    g_jsr_dout_ptr = host_buffer(need_out, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &g_jsr_dout_buf, &g_jsr_dout_mem);
    if (!g_jsr_din_ptr || !g_jsr_dout_ptr) { jsr_dump_buffers_destroy(); return -1; }
    g_jsr_din_cap = need_in;
    g_jsr_dout_cap = need_out;
    return 0;
}

static void jsr_record_dump(VkCommandBuffer cmd, VkImage scene, int scene_is_src_layout,
                            VkImage result, int iw, int ih, int ow, int oh,
                            int mode, int locked, int gside, uint64_t fidx, uint32_t pid, float jx, float jy) {
    if (g_jsr_dump_rem <= 0 || g_jsr_dump_pending) return;
    const int burst = g_jsr_cfg.dump_burst;
    const VkDeviceSize frame = (VkDeviceSize)iw * (VkDeviceSize)ih * 4ull;
    if (burst) {
        if (!g_jsr_burst_n) {
            vkp_queue_settle();
            if (vkp_completion_unknown()) return;
            jsr_dump_buffers_destroy();
            g_jsr_din_ptr = host_buffer(frame * (VkDeviceSize)g_jsr_dump_rem, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &g_jsr_din_buf, &g_jsr_din_mem);
            if (!g_jsr_din_ptr) { jsr_dump_buffers_destroy(); g_jsr_dump_rem = 0; return; }
            g_jsr_burst_slots = g_jsr_dump_rem;
            g_jsr_dp_iw = iw; g_jsr_dp_ih = ih;
        } else if (iw != g_jsr_dp_iw || ih != g_jsr_dp_ih || g_jsr_burst_n >= g_jsr_burst_slots) { g_jsr_dump_rem = 0; return; }
        if (g_jsr_burst_n && g_jsr_burst[g_jsr_burst_n - 1].fidx == fidx) return;    /* the same source again */
    } else if (jsr_dump_buffers_ensure(iw, ih, ow, oh) != 0) return;
    /* Save the same source that standalone or paired HTP resolved. */
    if (g_npu_command == cmd && g_npu_delay.display.source) {
        scene = g_jsr_hist[g_npu_delay.display.head].img;
        scene_is_src_layout = 0;
    }
    if (!scene_is_src_layout) {
        barrier(cmd, scene, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    }
    VkBufferImageCopy ci_in = {
        .bufferOffset = burst ? frame * (VkDeviceSize)g_jsr_burst_n : 0,
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageExtent = {(uint32_t)iw, (uint32_t)ih, 1}
    };
    g_vk.CmdCopyImageToBuffer(cmd, scene, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_jsr_din_buf, 1, &ci_in);
    VkBufferImageCopy ci_out = {
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageExtent = {(uint32_t)ow, (uint32_t)oh, 1}
    };
    if (!burst) g_vk.CmdCopyImageToBuffer(cmd, result, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_jsr_dout_buf, 1, &ci_out);
    if (!scene_is_src_layout) {
        barrier(cmd, scene, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    if (burst) {
        g_jsr_burst[g_jsr_burst_n].fidx = fidx; g_jsr_burst[g_jsr_burst_n].ns = jsr_now_ns();
        g_jsr_burst[g_jsr_burst_n].pid = pid; g_jsr_burst[g_jsr_burst_n].locked = locked;
        g_jsr_burst[g_jsr_burst_n].jx = jx; g_jsr_burst[g_jsr_burst_n].jy = jy;
        g_jsr_burst[g_jsr_burst_n++].rotation = g_verify.rotation;
        g_jsr_dump_rem--;
        return;
    }
    g_jsr_dp_idx = g_jsr_dump_seq++;
    g_jsr_dp_iw = iw; g_jsr_dp_ih = ih; g_jsr_dp_ow = ow; g_jsr_dp_oh = oh;
    g_jsr_dp_mode = mode; g_jsr_dp_locked = locked; g_jsr_dp_gside = gside;
    g_jsr_dp_fidx = fidx; g_jsr_dp_pid = pid; g_jsr_dp_jx = jx; g_jsr_dp_jy = jy;
    g_jsr_dp_yflip = fidx == g_jsr_out_fidx && jy == g_jsr_out_jy ? g_jsr_out_yflip : 0;
    g_jsr_dump_pending = 1;
    g_jsr_dump_rem--;
}

static int jsr_select_grid_model(int iw, int ih, int ow, int oh) {
    if (g_jsr_cfg.grid_mode == JSR_GRID_OFF || g_jsr_cfg.grid_mode == JSR_GRID_NPU || g_jsr_cfg.grid_mode == JSR_GRID_ANY) return -1;
    if (iw < 1 || ih < 1 || ow < iw || oh < ih || (ow == iw && oh == ih)) return -1;
    if (ow * 2 == iw * 3 && oh * 2 == ih * 3 && (iw & 1) == 0 && (ih & 1) == 0) {
        return (g_jsr_cfg.grid_mode == JSR_GRID_FULL) ? GRID_MODEL_15_FULL : GRID_MODEL_15_LITE;
    }
    if (ow == iw * 2 && oh == ih * 2) {
        return (g_jsr_cfg.grid_mode == JSR_GRID_FULL) ? GRID_MODEL_20_FULL : GRID_MODEL_20_LITE;
    }
    return g_jsr_cfg.grid_mode == JSR_GRID_FULL ? JSR_CONT_FULL : JSR_CONT_LITE;
}

/* Reuse the source convolutions, never the fixed-phase output layer. The
 * cache key must still distinguish the continuous models from Grid15. */
static struct grid_model_desc jsr_grid_model(int id) {
    if (id < JSR_CONT_LITE) return kGridModels[id];
    struct grid_model_desc m = kGridModels[id == JSR_CONT_FULL ? GRID_MODEL_15_FULL : GRID_MODEL_15_LITE];
    m.side = JSR_CONT_SIDE;
    m.off_head = GRID_UBO_TOTAL_BYTES + (id - JSR_CONT_LITE) * GRID_UBO_HEAD_BYTES;
    return m;
}

/* grid=any runs wherever the picture grows, by any ratio. */
static int jsr_any_wanted(int iw, int ih, int ow, int oh) {
    return g_jsr_cfg.grid_mode == JSR_GRID_ANY && iw > 0 && ih > 0 && ow >= iw && oh >= ih && (ow > iw || oh > ih);
}

static uint64_t g_motion_submitted;
static void jsr_motion_camera(VkCommandBuffer cmd, int i0, uint64_t fidx, int scene_w, int scene_h) {
    int mw = g_mot_img.w, mh = g_mot_img.h;
    VkViewport m_vp = {0, 0, (float)mw, (float)mh, 0, 1};
    VkRect2D m_sc = {{0, 0}, {(uint32_t)mw, (uint32_t)mh}};
    g_vk.CmdSetViewport(cmd, 0, 1, &m_vp);
    g_vk.CmdSetScissor(cmd, 0, 1, &m_sc);

    jsr_motion_draw(cmd, i0, fidx, scene_w, scene_h, m_sc);

    VkViewport c_vp = {0, 0, 1.0f, 1.0f, 0, 1};
    VkRect2D c_sc = {{0, 0}, {1, 1}};
    g_vk.CmdSetViewport(cmd, 0, 1, &c_vp);
    g_vk.CmdSetScissor(cmd, 0, 1, &c_sc);

    struct pc_cam_pass pcc = {0};
    SET_NDC(pcc);
    pcc.cfg[0] = (float)mw;
    pcc.cfg[1] = (float)mh;
    pcc.cfg[2] = g_jsr_cfg.cam_lo;
    pcc.cfg[3] = g_jsr_cfg.cam_hi;

    VkRenderPassBeginInfo rpic = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = g_rp, .framebuffer = g_cam_fb,
        .renderArea = {{0, 0}, {1, 1}}
    };
    g_vk.CmdBeginRenderPass(cmd, &rpic, VK_SUBPASS_CONTENTS_INLINE);
    g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_cam_pipe);
    g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_cam_pl, 0, 1, &g_cam_ds, 0, NULL);
    g_vk.CmdPushConstants(cmd, g_cam_pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pcc), &pcc);
    g_vk.CmdDraw(cmd, 4, 1, 0, 0);
    g_vk.CmdEndRenderPass(cmd);
    g_cam_img.initialized = 1;
}

/* The rolling window belongs to this exact source. This callback records on
 * the presenter thread, between its prefix and tail on the same queue. */
static void jsr_same_motion(VkCommandBuffer cmd) {
    const struct jsr_sample draw = g_npu_delay.display;
    if (!draw.source || !draw.locked || !g_motion_history.valid) return;
    jsr_motion_camera(cmd, draw.head, draw.frame, g_npu_buf_iw, g_npu_buf_ih);
    g_motion_submitted = draw.source;
}

static int jsr_run(VkCommandBuffer *recording, VkImage scene, int scene_w, int scene_h,
                   int cw, int ch, VkImageLayout input_layout, struct fx_target *dst,
                   struct fx_source_state *source_state,
                   int *locked_out, int *gside_out, uint64_t *fidx_out, uint32_t *pid_out, float *jx_out, float *jy_out) {
#ifdef JSR_PREPARE_ALTERNATE
    jsr_prepare_poll();
#endif
    g_async_draw = VK_NULL_HANDLE;
    g_jsr_out_fidx = UINT64_MAX;
    g_jsr_out_yflip = 0;
    jsr_source_collect();
    VkCommandBuffer cmd = *recording;
    /* Spatial draws and transitions without usable history can read
     * DD's descriptor. A fresh write to the same image is still a new
     * source. Keep the copy for format conversion and delayed draws. */
    const int want_any = jsr_any_wanted(scene_w, scene_h, cw, ch);
    const int can_sample = !g_jsr_dump_rem &&
        !g_scene_is_pq && g_scene_fmt == FX_FORMAT && g_fx_fmt == FX_FORMAT &&
        g_scene.ds && g_scene.img == scene && g_scene.w == scene_w && g_scene.h == scene_h;
    const int current = can_sample && !g_jsr_cfg.temporal;
    const int can_resize = can_sample && (!g_jsr_cfg.temporal || g_jsr_cfg.tsr) &&
        !g_npu_direct_fg && fge_neuron_conf_mode() == FGE_FG_OFF;
    const int knots_route = g_jsr_cfg.grid_mode == JSR_GRID_NPU && g_jsr_cfg.npu_knots &&
        jsr_npu_want_side(scene_w, scene_h, cw, ch) == ZSR_KNOTS;
    const int moving = jsr_knot_resizing(can_resize && (knots_route || (want_any && g_jsr_cfg.temporal)),
                                         g_jsr_cfg.temporal, scene_w, scene_h, cw, ch);
    const int resize_base = moving && knots_route && zsr_npu_output(!g_jsr_cfg.temporal) == 0;
    const int direct = resize_base || ((current || moving) && want_any && zsr_ensure(scene_w, scene_h) == 0);
    if (!direct && jsr_objects_ensure() != 0) return -1;
    int model_id = jsr_select_grid_model(scene_w, scene_h, cw, ch);
    struct grid_model_desc model = {0};
    if (model_id >= 0) {
        model = jsr_grid_model(model_id);
        if (!jsr_grid_ensure(model.side)) model_id = -1;
    }
    const int htp = !resize_base && g_jsr_cfg.grid_mode == JSR_GRID_NPU &&
        jsr_npu_want_side(scene_w, scene_h, cw, ch) && jsr_fold_ensure() &&
        (jsr_npu_want_side(scene_w, scene_h, cw, ch) != ZSR_FEATURES || jsr_q8_ensure());
    const int resident = direct || (current && model_id >= 0 && jsr_scene_ready());
    if (direct) {
        /* Retire any previous route once. DD owns the scene and the
         * per-context cell target. Resizing needs no history images
         * or extra wait for all contexts to drain. */
        if (g_jsr_slots) {
            if (vkp_completion_unknown() || !vkp_framegen_wait_idle()) return -1;
            jsr_hist_destroy();
            g_probe_after_resize = moving && g_jsr_cfg.temporal;
        }
    } else if (jsr_hist_ensure(scene_w, scene_h, cw, ch, model_id >= 0, htp) != 0) return -1;

    struct jitter_shm_state shm = {0};
    /* There are no history slots to bind incoming labels on a direct draw. */
    int have_shm = !direct && g_jsr_cfg.temporal && jsr_read_shm(&shm);
    int step = JSR_INACTIVE;
    if (g_jsr_reset_pending) {
        g_jsr_history.count = 0;
        g_jsr_grid_cached = -1;
        jsr_acc_invalidate();
        jsr_npu_discontinuity();
        g_jsr_reset_pending = 0;
    }
    /* Unsupported FG canvases keep direct SR. A negotiating worker
     * still uses paired receipts, even before it can accept a fold. */
    const int neuron = g_jsr_cfg.grid_mode == JSR_GRID_NPU && fge_neuron_conf_mode() == FGE_FG_NEURON;
    const int real_only = neuron && cmd && cmd == g_npu_direct && !fge_neuron_accepts_size(cw, ch);
    if (!direct) jsr_track_recording(cmd);  /* Only history needs rollback. */
    uint64_t fidx = 0;
    uint32_t pid = 0, game_pid = 0, applied_draws = 0;
    float jx = 0.0f, jy = 0.0f;
    int was_active = g_jsr_history.count != 0;
#ifdef ZERO_LIVE_METRICS
    uint32_t unmatched_game = 0;
#endif
    /* There is no latest-frame fallback on a guarded, unlabeled or
     * unbound draw. A present through an older layer stays spatial. */
    const int guarded = !direct && g_jsr_cfg.temporal && g_jsr_cfg.commit_phase;
    const int images = have_shm && (shm.pad1 & JITTER_IMAGES_PRESENT);
    const int tagged = guarded || (images &&
        (shm.flags & JITTER_SHM_FLAG_FEEDBACK) && (shm.flags & JITTER_SHM_FLAG_ACTIVE) &&
        !g_jsr_cfg.phase_lag && g_jsr_cfg.grid_mode == JSR_GRID_LITE &&
        !jsr_detail() && scene_w == 1280 && scene_h == 720 && cw == 1920 && ch == 1080);
    int permit_receipt = !guarded;
    if ((!tagged || !have_shm) && !jsr_keep_anchor(&g_jsr_identity, &g_jsr_source, &shm))
        g_jsr_identity.serial = 0;
    if (have_shm && (shm.flags & JITTER_SHM_FLAG_ACTIVE) &&
        (!guarded || (images && !g_jsr_cfg.phase_lag && shm.swap_w == (uint32_t)scene_w &&
                      shm.swap_h == (uint32_t)scene_h)) &&
        shm.target_w > 0 && shm.target_h > 0 &&
        abs((int)shm.target_w - scene_w) <= 4 && abs((int)shm.target_h - scene_h) <= 4) {
        uint64_t head_f = shm.head_frame_idx;
        uint64_t use_f = (head_f >= (uint64_t)g_jsr_cfg.phase_lag) ? (head_f - (uint64_t)g_jsr_cfg.phase_lag) : head_f;
        uint64_t now = jsr_now_ns();
        enum jsr_match match = JSR_LATEST;
        if (guarded) match = jsr_guarded_commit(&shm, now, &use_f);
        else if (tagged) match = jsr_identify(&g_jsr_identity, &g_jsr_source, &shm, now, &use_f);
        const struct jitter_shm_slot *sl = &shm.slots[use_f % JITTER_SHM_RING];
#ifdef ZERO_LIVE_METRICS
        /* A refused tag has no verified game or phase. Report the waiting
         * producer separately without binding it or issuing a receipt. */
        if (tagged && match == JSR_NO_MATCH) unmatched_game = shm.game_pid;
#endif
        if (match != JSR_NO_MATCH)
            step = jsr_source_sequence(&g_jsr_history, &shm, use_f, now, tagged ? &g_jsr_identity : NULL);
        if (guarded) permit_receipt = match == JSR_LATEST && use_f == head_f &&
            (step == JSR_RESTART || step == JSR_ADVANCE);
        if (step == JSR_REPEAT && scene != g_jsr_last_scene) step = JSR_INACTIVE;
        if (step != JSR_INACTIVE) {
            fidx = sl->frame_idx;
            pid = sl->pid;
            game_pid = shm.game_pid;
            applied_draws = sl->applied_draws;
            jx = (float)sl->jx_q16 / 16.0f;
            jy = (float)sl->jy_q16 / 16.0f;
        }
    }

    if (guarded && fge_neuron_conf_mode() == FGE_FG_NEURON &&
        (g_jsr_cfg.grid_mode != JSR_GRID_NPU || real_only)) {
        if (step == JSR_ADVANCE) ++g_commit_display;
        else if (step != JSR_REPEAT) g_commit_display += 2;
        if (cmd && cmd == g_npu_direct && g_npu_direct_fg) g_commit_command = cmd;
    }
    if (permit_receipt && (g_jsr_cfg.grid_mode != JSR_GRID_NPU || real_only))
        jsr_submit_record(cmd, have_shm ? &shm : NULL, step, fidx);
    int shm_active = step != JSR_INACTIVE;
    if (step == JSR_RESTART || !shm_active) {
        g_verify.ring_n = 0;
        g_verify.candidate = 0;
        g_verify.starts = 0;
        g_verify.recheck = 0;
        g_probe_armed[0] = g_probe_armed[1] = 0;
        if (step == JSR_RESTART || was_active || (guarded && neuron)) jsr_npu_discontinuity();
        if (!shm_active) g_jsr_history.count = 0;
    }
    /* A new game process or way of jittering starts unverified. */
    if (shm_active && game_pid && jsr_verify_bind(&g_verify, game_pid, shm.mode, shm.pattern, jitter_phase_flags(&shm)))
        g_probe_armed[0] = g_probe_armed[1] = 0;
    if (g_jsr_submit.provisional) {
        /* Bind can reset the detector. Only undo this input's admission. */
        g_jsr_previous.run = g_verify.run;
        g_jsr_previous.run_pos = g_verify.run_pos;
        g_jsr_previous.draws = g_verify.run_draws[(g_verify.run_pos + 1) % JITTER_SHM_RING];
    }
    jsr_verify_admit(&g_verify, step, applied_draws);
    /* The vertical label as the probe, the history and the resolve use it
     * (jitter_verify.h, direction try). */
    if (shm_active) {
        g_verify.auto_phase = g_jsr_cfg.verify && !g_jsr_cfg.phase_lag &&
            (shm.pattern == 1 || shm.pattern == 5);
        jsr_phase_label(&g_verify, &pid, &jx, &jy);
    }

    const struct fx_source_state input = resident
        ? (struct fx_source_state){VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT}
        : (struct fx_source_state){VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT};
    if (source_state) *source_state = input;
    barrier(cmd, scene, input_layout, input.layout,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_WRITE_BIT, input.stage, input.access);

    int is_new = step != JSR_REPEAT;
    if (is_new && !resident) {
        g_jsr_last_scene = scene;
        g_jsr_head = (g_jsr_head + 1) % g_jsr_slots;
        struct jsr_img *hi = &g_jsr_hist[g_jsr_head];
        barrier(cmd, hi->img,
                hi->initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                hi->initialized ? (VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT) : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                hi->initialized ? VK_ACCESS_SHADER_READ_BIT : 0,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkImageBlit bl = {
            .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .srcOffsets = {{0, 0, 0}, {scene_w, scene_h, 1}},
            .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .dstOffsets = {{0, 0, 0}, {scene_w, scene_h, 1}}
        };
        g_vk.CmdBlitImage(cmd, scene, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          hi->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_NEAREST);
        barrier(cmd, hi->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        hi->initialized = 1;
        g_jsr_jx[g_jsr_head] = jx;
        g_acc_label[g_jsr_head] = (struct jsr_acc_label){shm_active ? shm.pattern : 0, pid, g_verify.yflip, g_verify.rotation};
        g_jsr_jy[g_jsr_head] = jy;
    }


    for (int i = 0; i < g_jsr_slots; i++) jsr_img_ready(cmd, &g_jsr_hist[i]);

    /* The GPU accumulator has its own programs. The phase probe still
     * runs on the real labels while the four-phase fallback is cold. */
#if defined(JSR_POST_LAZY_FALLBACK) && JSR_POST_LAZY_FALLBACK == 1
    const int defer_temporal = shm_active && !direct && !resident && !htp && !knots_route &&
        g_jsr_cfg.enable && g_jsr_cfg.temporal && g_jsr_cfg.tsr && !g_temporal_state &&
        g_acc_prog.state >= 0 && jsr_acc_post_eligible(want_any, shm.pattern);
#else
    const int defer_temporal = 0;
#endif
    const int labelled_input = shm_active && (defer_temporal || jsr_temporal_ensure());
    const int admitted = labelled_input && g_jsr_history.count == JITTER_SHM_RING;
    /* The probe reads only the newest labelled image. Start its five-frame
     * window as soon as the continuous route has a history buffer again.
     * Carry neither pixels nor a verdict across the change of extent. */
    if (admitted || !g_jsr_cfg.tsr || !g_jsr_cfg.temporal || !(want_any || knots_route) ||
        (was_active && (step == JSR_RESTART || !shm_active)))
        g_probe_after_resize = 0;

    /* Closed-loop probe on known 4-Bpp formats: each eligible frame copies the
     * 240x135 centre of the newest history image (129,600 bytes) to a host
     * buffer and converts the previous copy to luma; every 5 frames make one
     * window. With verify_jitter it also runs when auto_skip_taa=0, which then
     * only turns LOW votes off. It stops per draw class at a verdict and backs
     * off after DEAD (jitter_verify.h). */
    const int probe_layout = g_fx_fmt == VK_FORMAT_A2B10G10R10_UNORM_PACK32 ? JSR_PROBE_RGB10A2
        : g_fx_fmt == VK_FORMAT_B8G8R8A8_UNORM ? JSR_PROBE_BGRA8
        : g_fx_fmt == VK_FORMAT_R8G8B8A8_UNORM ? JSR_PROBE_RGBA8 : -1;
    const int probe_fits = probe_layout >= 0 && scene_w >= JSR_PROBE_W + 16 && scene_h >= JSR_PROBE_H + 16;
    if ((g_jsr_cfg.auto_skip_taa || g_jsr_cfg.verify) && labelled_input &&
        (admitted || g_probe_after_resize) && is_new && g_jsr_dump_rem == 0 && probe_fits) {
        /* Frames with >= 50 jittered draws vote as before. Below that the guard
         * looks for a PASS or for a picture that does not move. */
        const int cls = jsr_verify_class(&g_verify, applied_draws, g_jsr_cfg.verify);
        if (jsr_verify_switch(&g_verify, cls)) g_probe_armed[0] = g_probe_armed[1] = 0;
        if (cls >= 0 && jsr_probe_ensure()) {
            int rd = 1 - g_probe_wr;
            /* A render tick alone cannot establish host visibility. A zero
             * queue mark means the latest submitted input fence has passed.
             * Skip this observation if the GPU still owns the previous one. */
            int readable = !vkp_completion_unknown() && !vkp_queue_mark();
            /* On a flip the history's labels were turned; this frame's is one of them. */
            if (readable) {
                int event = jsr_probe_consume_ready(rd, probe_layout);
                if (event == JSR_EVENT_FLIP) jy = -jy;
                if (event == JSR_EVENT_PHASE) readable = 0;
            }
            if (readable && jsr_verify_open(&g_verify, cls)) {
                struct jsr_img *hi = &g_jsr_hist[g_jsr_head];
                barrier(cmd, hi->img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                VkBufferImageCopy pcpy = {
                    .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                    .imageOffset = {(scene_w - JSR_PROBE_W) / 2, (scene_h - JSR_PROBE_H) / 2, 0},
                    .imageExtent = {JSR_PROBE_W, JSR_PROBE_H, 1}
                };
                g_vk.CmdCopyImageToBuffer(cmd, hi->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_probe_buf[g_probe_wr], 1, &pcpy);
                VkMemoryBarrier host = {.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                    .srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask=VK_ACCESS_HOST_READ_BIT};
                g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                    0, 1, &host, 0, NULL, 0, NULL);
                barrier(cmd, hi->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
                g_probe_armed[g_probe_wr] = 1;
                g_probe_arm_fidx[g_probe_wr] = fidx;
                g_probe_arm_jx[g_probe_wr] = jx;
                g_probe_arm_jy[g_probe_wr] = jy;
                g_probe_arm_draws[g_probe_wr] = applied_draws;
                g_probe_wr = rd;
            }
        }
    }

    /* Accumulate by the labels only where the picture follows them
     * (jitter_verify.h). Otherwise resolve spatially and say once why. */
    int hold = JSR_HOLD_NONE;
    /* The accumulator takes any labelled frame, so a dropped one does not cost
     * eight unresolved ones. The four-phase resolve reads its taps from an
     * unbroken cycle. */
    const int want_acc = g_jsr_cfg.temporal && g_jsr_cfg.tsr && g_acc_prog.state >= 0;
    g_verify.need = want_acc ? 1u : 0u;
    const int labelled = want_acc ? shm_active && (defer_temporal || jsr_temporal_ensure()) : admitted;
    int locked = jsr_verify_lock(&g_verify, labelled && !g_jsr_reset_pending, g_jsr_cfg.verify, &hold);
    if (hold == JSR_HOLD_UNVERIFIED && (!probe_fits || g_probe_state < 0))
        hold = JSR_HOLD_NOPROBE;
    if (jsr_verify_tell(&g_verify, hold)) {
        droiddeck_log("effects", "thor-jitter-sr: pid=%u draws=%u: %s",
                      game_pid, applied_draws,
                      hold == JSR_HOLD_DEAD ? "no jitter in this game's picture: temporal resolve off" :
                      hold == JSR_HOLD_SCREEN ? "no jitter in the picture on this screen (menu or 2D game): temporal resolve off" :
                      hold == JSR_HOLD_SKIP ? "jitter response too weak or uncorrelated: temporal resolve off" :
                      hold == JSR_HOLD_DRAWS ? "menu or 2D screen (fewer jittered draws than verified play): temporal resolve paused" :
                      hold == JSR_HOLD_NOPROBE ? "jitter cannot be checked at this format or size: temporal resolve off" :
                      (g_verify.candidate || g_verify.confirming) ? "checking visible jitter phase: temporal resolve waits" :
                      g_jsr_cfg.verify >= 2 ? "jitter not yet seen in the picture: temporal resolve waits" :
                      "fewer than 50 jittered draws and the jitter not yet seen in the picture: temporal resolve waits");
    }

    /* Populate unified ow x oh R8_UNORM residual: EITHER explicit Hexagon HTP NPU (grid=npu)
     * OR explicit GPU Astra ZeroSR Grid15/20 (grid=lite|full). Never silently hops lanes. */
    int final_bank = 0;
    int gside = 0;
    uint32_t head_off = 0;

    g_motion_submitted = 0;
    struct jsr_sample draw = {.frame=fidx, .phase=pid, .head=g_jsr_head, .locked=locked};
    if (!resize_base && g_jsr_cfg.grid_mode == JSR_GRID_NPU) {
        g_jsr_receipt = (struct jitter_queue_ack){0};
        if (permit_receipt && is_new && !real_only && fge_neuron_conf_mode() == FGE_FG_NEURON &&
            have_shm && shm.pad0 == JITTER_QUEUE_REQUEST &&
            !strcmp(g_jsr_cfg.shm_path, JSR_SHM_DEFAULT) &&
            jitter_queue_request(&shm, shm_active, fidx, jsr_now_ns())) {
            uint64_t head = shm.head_frame_idx;
            g_jsr_receipt_active = shm_active;
            g_jsr_receipt = (struct jitter_queue_ack){
                shm.slots[head % JITTER_SHM_RING].timestamp_ns, head, shm.game_pid, shm.seq_begin, 0, shm.seq_end};
            /* Preserve the producer index independently of the lock bit.
             * No inactive phase is admitted to the history. */
            draw.frame = head;
        }
        /* A temporal draw can already be collecting history at a
         * changed size. Keep showing the current source and defer
         * both folding and buffering until a graph could use it. */
        if (!knots_route || !jsr_knot_waiting()) {
            gside = jsr_npu_step(recording, g_jsr_head, scene_w, scene_h, cw, ch, is_new, g_jsr_cfg.npu_sync, real_only, &draw);
#ifdef VKP_KNOT_TIMELINE
            jsr_knot_record(recording);
#endif
        }
        if (cmd == g_jsr_submit.provisional) g_jsr_submit.provisional = *recording;
        cmd = *recording;
        if (guarded && neuron && !real_only && (!g_npu_command || !g_npu_delay.display.source)) {
            /* Two anonymous display IDs would bypass the Neuron+ adjacency
             * test. Break the pair until a submitted display exists. */
            g_commit_display += 2;
            g_commit_command = cmd;
        }
        if (gside > 0 && gside != ZSR_KNOTS && !g_async_draw) g_jsr_frames_grid++;
        /* Keep set 0 valid on a direct resolve even when HTP never uploads
         * into the image. Legacy replies can use the same descriptor. */
        if (!gside || gside == ZSR_KNOTS || JSR_DIRECT_R8) jsr_img_ready(cmd, &g_res_img);
    } else {
        if (g_npu_thr_alive) jsr_npu_stop();
    }

    /* Whether the four-phase detail filter drew this frame. */
    int detail = 0;
    (void)detail; /* read only by builds with live metrics */
    if (resize_base) {
        /* The previous worker has been joined. Let temporal history
         * recover independently, but buffer only after eight draws
         * and 100 ms at this size. */
        g_knot_active_ns = 0;
        g_knot_stable_ns = g_knot_extent.until;
        const uint32_t weights = zsr_weights(scene_w, scene_h, cw, ch, 0, 0.f);
        zsr_show_missed(cmd, dst, g_scene.ds, scene_w, scene_h, weights,
                        g_jsr_cfg.temporal ? 0.f : g_jsr_cfg.grid_str);
        g_jsr_grid_cached = -1;
        goto resolved;
    }
    if (direct) {
        const int slider = jsr_spatial_sharpness();
        const uint32_t weights = zsr_cells(cmd, g_scene.ds, scene_w, scene_h, cw, ch, slider, g_jsr_cfg.grid_str);
        zsr_show(cmd, dst, g_scene.ds, scene_w, scene_h, weights);
        g_jsr_grid_cached = -1;
        g_jsr_frames_grid++;
        gside = JSR_ANY_SIDE;
        goto resolved;
    }

    /* Fold/probe the incoming frame, then resolve the selected real frame
     * with its own phase, motion window, camera gate and diagnostics. */
    int i0 = draw.head;
    int i1 = jsr_history_slot(g_jsr_slots, i0, 1);
    int i2 = jsr_history_slot(g_jsr_slots, i0, 2);
    int i3 = jsr_history_slot(g_jsr_slots, i0, 3);
    locked = draw.locked; fidx = draw.frame; pid = draw.phase;
    jx = g_jsr_jx[i0]; jy = g_jsr_jy[i0];
    if (is_new || (model_id < 0 && g_jsr_cfg.grid_mode != JSR_GRID_ANY)) g_jsr_grid_cached = -1;
    if (model_id >= 0 && model_id == g_jsr_grid_cached && g_res_img.initialized) {
        gside = model.side;
    } else if (model_id >= 0) {
        const struct grid_model_desc *md = &model;
        gside = md->side;
        head_off = md->off_head;

        VkViewport src_vp = {0, 0, (float)scene_w, (float)scene_h, 0, 1};
        VkRect2D src_sc = {{0, 0}, {(uint32_t)scene_w, (uint32_t)scene_h}};
        g_vk.CmdSetViewport(cmd, 0, 1, &src_vp);
        g_vk.CmdSetScissor(cmd, 0, 1, &src_sc);

        struct pc_grid_pass pcg = {0};
        SET_NDC(pcg);
        pcg.in_size[0] = (float)scene_w;
        pcg.in_size[1] = (float)scene_h;

        /* Layer 0: u_h0 -> bank 0 (2x RGBA16F) */
        VkRenderPassBeginInfo rpi0 = {
            .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
            .renderPass = g_grid_rp, .framebuffer = g_grid_fb[0],
            .renderArea = {{0, 0}, {(uint32_t)scene_w, (uint32_t)scene_h}}
        };
        g_vk.CmdBeginRenderPass(cmd, &rpi0, VK_SUBPASS_CONTENTS_INLINE);
        g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_grid_first_pipe);
        g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_grid_first_pl, 0, 1,
                                   resident ? &g_scene.ds : &g_grid_src_ds[g_jsr_head], 0, NULL);
        uint32_t off0 = md->off_first;
        g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_grid_first_pl, 1, 1, &g_grid_ubo_first_ds, 1, &off0);
        g_vk.CmdPushConstants(cmd, g_grid_first_pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pcg), &pcg);
        g_vk.CmdDraw(cmd, 4, 1, 0, 0);
        g_vk.CmdEndRenderPass(cmd);

        /* Hidden layers 1..num_hidden: ping-pong bank 0 <-> bank 1 */
        int cur_bank = 0;
        for (int h = 0; h < md->num_hidden; h++) {
            int nxt = 1 - cur_bank;
            VkRenderPassBeginInfo rpih = {
                .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                .renderPass = g_grid_rp, .framebuffer = g_grid_fb[nxt],
                .renderArea = {{0, 0}, {(uint32_t)scene_w, (uint32_t)scene_h}}
            };
            g_vk.CmdBeginRenderPass(cmd, &rpih, VK_SUBPASS_CONTENTS_INLINE);
            g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_grid_hidden_pipe);
            g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_grid_hidden_pl, 0, 1, &g_grid_pair_ds[cur_bank], 0, NULL);
            uint32_t offh = md->off_hidden[h];
            g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_grid_hidden_pl, 1, 1, &g_grid_ubo_hidden_ds, 1, &offh);
            g_vk.CmdPushConstants(cmd, g_grid_hidden_pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pcg), &pcg);
            g_vk.CmdDraw(cmd, 4, 1, 0, 0);
            g_vk.CmdEndRenderPass(cmd);
            cur_bank = nxt;
        }
        final_bank = cur_bank;

        /* Shared-memory compute head: 8ch RGBA16F features -> ow x oh R8_UNORM unified ZSR1/ZSR2 residual */
        barrier(cmd, g_res_img.img,
                g_res_img.initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_GENERAL,
                g_res_img.initialized ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                g_res_img.initialized ? VK_ACCESS_SHADER_READ_BIT : 0,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);

        VkPipeline hd_pipe = jsr_grid_pipeline(gside);
        struct pc_grid_head pch = {{scene_w, scene_h}, {cw, ch}};
        g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, hd_pipe);
        g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_hd_pl, 0, 1, &g_hd_ds[final_bank], 0, NULL);
        g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_hd_pl, 1, 1, &g_grid_ubo_head_ds, 1, &head_off);
        g_vk.CmdPushConstants(cmd, g_hd_pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pch), &pch);
        int nx = gside == JSR_CONT_SIDE ? cw : gside == 3 ? (scene_w + 1) / 2 : scene_w;
        int ny = gside == JSR_CONT_SIDE ? ch : gside == 3 ? (scene_h + 1) / 2 : scene_h;
        uint32_t gx = (uint32_t)((nx + 7) / 8), gy = (uint32_t)((ny + 7) / 8);
        g_vk_cmd_dispatch(cmd, gx, gy, 1);
        if (gside == 3 && g_hd15_tail) {
            /* Disjoint pixels in the same image subresource. Keep the same
             * push constants and feature views, changing only the weights. */
            const VkMemoryBarrier order = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT};
            g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                    0, 1, &order, 0, NULL, 0, NULL);
            const uint32_t tail_off = head_off + JSR_GRID15_SKIP;
            g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_hd15_tail);
            g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_hd_pl, 1, 1, &g_grid_ubo_head_ds, 1, &tail_off);
            g_vk_cmd_dispatch(cmd, gx, gy, 1);
        }

        barrier(cmd, g_res_img.img, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        g_res_img.initialized = 1;
        g_jsr_grid_cached = model_id;
        g_jsr_frames_grid++;
    } else if (g_jsr_cfg.grid_mode != JSR_GRID_NPU) {
        /* Make sure g_res_img is valid SHADER_READ_ONLY_OPTIMAL even if Grid is skipped */
        jsr_img_ready(cmd, &g_res_img);
    }

    const int use_acc = locked && want_acc && !resident &&
        jsr_acc_ensure(scene_w, scene_h, cw, ch, jsr_acc_request(want_any || knots_route, g_acc_label[i0].pattern)) &&
        jsr_acc_draws_into(dst->view);
    if (!use_acc) {
        jsr_acc_invalidate();
        if (g_jsr_history.count != JITTER_SHM_RING) locked = 0;
        /* Allocation or a busy target can reject the accumulator. Build
         * the fallback before binding any of its motion or camera passes. */
        if (locked && defer_temporal && !jsr_temporal_ensure()) locked = 0;
    }

    /* The cells of this source, unless a repaint finds them there. The four-phase resolve (tsr=0) has no place for them. */
    uint32_t any_weights = 0;
    const int htp_knots = htp && g_jsr_cfg.npu_knots;
    const int any = (want_any || htp_knots) && (use_acc || !locked) &&
        (htp_knots ? zsr_npu_output(!g_jsr_cfg.temporal) : zsr_ensure(scene_w, scene_h)) == 0 && (!use_acc || jsr_acc_any_ensure());
    VkDescriptorSet knots = VK_NULL_HANDLE;
    const VkDescriptorSet any_source = any ? zsr_source(i0, g_jsr_hist[i0].view) : VK_NULL_HANDLE;
    if (any && htp_knots) {
        /* Never run the GPU network or reuse a late answer. The
         * temporal pass and the plain base both need zero decode
         * strength and a valid binding when the packet is missing. */
        const int ready = gside == ZSR_KNOTS;
        any_weights = zsr_weights(scene_w, scene_h, cw, ch, 0, ready ? g_jsr_cfg.grid_str : 0.f);
        knots = ready ? zsr_source(ZSR_SOURCES-1, g_q8_img.view) : any_source;
        if (ready) g_jsr_frames_grid++;
    } else if (any) {
        knots = g_zsr.feat[g_context].ds;
        const int slider = jsr_spatial_sharpness();
        any_weights = zsr_weights(scene_w, scene_h, cw, ch, slider, g_jsr_cfg.grid_str);
        if (g_jsr_grid_cached != JSR_ANY_MODEL + (int)any_weights) {
            zsr_cells(cmd, any_source, scene_w, scene_h, cw, ch, slider, g_jsr_cfg.grid_str);
            g_jsr_grid_cached = JSR_ANY_MODEL + (int)any_weights;
            g_jsr_frames_grid++;
        }
        gside = JSR_ANY_SIDE;
    } else if (gside == ZSR_KNOTS) {
        gside = 0;  /* an old four-phase resolve has no knot input */
    }

    /* Zero-latency 8-frame 4-pair motion map (src/2) + 1x1 global camera-motion gate */
    if (!locked || use_acc) g_motion_history.valid = 0;
    if (locked && !use_acc && (is_new || !jsr_motion_matches(i0, fidx))) {
        if (!draw.source || draw.source != g_motion_submitted || !jsr_motion_matches(i0, fidx))
            jsr_motion_camera(cmd, i0, fidx, scene_w, scene_h);
    } else {
        jsr_img_ready(cmd, &g_mot_img);
        jsr_img_ready(cmd, &g_cam_img);
    }

    VkViewport out_vp = {0, 0, (float)cw, (float)ch, 0, 1};
    VkRect2D out_sc = {{0, 0}, {(uint32_t)cw, (uint32_t)ch}};
    g_vk.CmdSetViewport(cmd, 0, 1, &out_vp);
    g_vk.CmdSetScissor(cmd, 0, 1, &out_sc);

    /* Final fused hybrid pass: State 1/3 Astra ZeroSR Grid + State 2 4-phase Jitter-SR */
    struct pc_jsr pc = {0};
    SET_NDC(pc);
    pc.in_size[0] = (float)scene_w; pc.in_size[1] = (float)scene_h;
    pc.out_size[0] = (float)cw;     pc.out_size[1] = (float)ch;
    pc.j0[0] = g_jsr_jx[i0]; pc.j0[1] = g_jsr_jy[i0];
    pc.j1[0] = g_jsr_jx[i1]; pc.j1[1] = g_jsr_jy[i1];
    pc.j2[0] = g_jsr_jx[i2]; pc.j2[1] = g_jsr_jy[i2];
    pc.j3[0] = g_jsr_jx[i3]; pc.j3[1] = g_jsr_jy[i3];
    pc.params[0] = (float)g_jsr_cfg.mode;
    pc.params[1] = g_jsr_cfg.sharp;
    pc.params[2] = g_jsr_cfg.sigma_inv;
    pc.params[3] = g_jsr_cfg.sign;
    pc.gates[0] = g_jsr_cfg.static_thr;
    pc.gates[1] = g_jsr_cfg.motion_lo;
    pc.gates[2] = g_jsr_cfg.motion_hi;
    pc.gates[3] = locked ? 1.0f : 0.0f;
    pc.grid_cfg[0] = (float)gside;
    pc.grid_cfg[1] = g_jsr_cfg.grid_str;

    if (use_acc) {
        VkDescriptorSet cells = VK_NULL_HANDLE;
        int side = gside;
#if JSR_DIRECT_R8
        if (gside && g_jsr_cfg.grid_mode == JSR_GRID_NPU && g_r8_slot >= 0) {
            if (jsr_acc_cells_ensure(g_r8.dsl)) { cells = g_r8.ds[g_r8_slot]; ++g_r8.draws; }
            else side = 0;
        }
#endif
        jsr_acc_run(cmd, i0, side, cells, any ? &any_weights : NULL, knots);
#ifdef JSR_PREPARE_ALTERNATE
        if (any) jsr_prepare_begin();
#endif
        goto resolved;
    }
    if (any) {
        if (htp_knots && !g_jsr_cfg.temporal && gside != ZSR_KNOTS)
            zsr_show_missed(cmd, dst, any_source, scene_w, scene_h, any_weights, g_jsr_cfg.grid_str);
        else {
            /* Never use the incoming frame's vote to move a delayed source.
             * Translate the filter and its correction together. A preview
             * does not commit history or change the reported lock. */
            const int preview = g_jsr_cfg.recenter && g_jsr_cfg.mode == 1 &&
                i0 == g_jsr_head && !direct && !g_jsr_reset_pending && labelled &&
                jsr_preview_offset(&g_verify, g_jsr_cfg.verify, hold);
            const float shift = preview ? g_jsr_cfg.sign : 0.f;
            zsr_show_from(cmd, dst, any_source, knots, scene_w, scene_h, any_weights,
                          shift * jx, shift * jy);
        }
        goto resolved;
    }
    /* Only here: the routes above draw with their own pipelines, and this
     * one may compile. */
    const VkPipeline resolve = resident ? g_scene_pipe : jsr_resolve_pipeline(locked);
    detail = locked && resolve == g_detail_pipe;
    const VkClearValue clear = {0};
    VkRenderPassBeginInfo rpi = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = g_rp, .framebuffer = dst->fb,
        .renderArea = {{0, 0}, {(uint32_t)dst->w, (uint32_t)dst->h}},
        .clearValueCount = 1, .pClearValues = &clear
    };
    g_vk.CmdBeginRenderPass(cmd, &rpi, VK_SUBPASS_CONTENTS_INLINE);
#if JSR_DIRECT_R8
    if (gside && g_jsr_cfg.grid_mode == JSR_GRID_NPU && g_r8_slot >= 0)
        jsr_r8_bind(cmd, i0, resolve, &pc);
    else
#endif
    {
        g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, resolve);
        const VkPipelineLayout layout = resident ? g_scene_pl : g_jsr_pl;
        const VkDescriptorSet sets[] = {g_jsr_ds[i0], g_scene.ds};
        g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, resident ? 2 : 1, sets, 0, NULL);
        g_vk.CmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
    }
    if (g_async_draw) {
        /* Exactly one command has instanceCount=1. Both commands use the
         * same source and history, including on a missed HTP deadline. */
        g_async.draw(cmd, g_async_draw, 0, 1, sizeof(VkDrawIndirectCommand));
        pc.grid_cfg[0] = 0.0f;
        g_vk.CmdPushConstants(cmd, resident ? g_scene_pl : g_jsr_pl,
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
        g_async.draw(cmd, g_async_draw, sizeof(VkDrawIndirectCommand), 1, sizeof(VkDrawIndirectCommand));
    } else g_vk.CmdDraw(cmd, 4, 1, 0, 0);
    g_vk.CmdEndRenderPass(cmd);

resolved:
    g_jsr_frames_run++;
    /* Only the freshly matched head can witness a recording stall.
     * fidx may already refer to an older display on the paired NPU path.
     * This writes no receipt and rolls back with the provisional identity. */
    if (guarded && permit_receipt && cmd && cmd == g_jsr_submit.provisional)
        jsr_record_bound(&g_jsr_identity, shm.head_frame_idx, jsr_now_ns());
#ifdef ZERO_LIVE_METRICS
    if (is_new) {
        const int supported = g_jsr_cfg.grid_mode == JSR_GRID_NPU
            ? htp || resize_base
            : jsr_any_wanted(scene_w, scene_h, cw, ch) || jsr_select_grid_model(scene_w, scene_h, cw, ch) >= 0;
        const unsigned flags = (supported ? 1u : 0u) | (g_jsr_cfg.temporal ? 2u : 0u) |
            (g_jsr_cfg.grid_str > 0.0f ? 4u : 0u) |
            (g_jsr_cfg.auto_skip_taa && g_verify.verdict == JSR_VERIFY_SKIP ? 8u : 0u) |
            (jsr_detail() || detail ? 16u : 0u) |
            (g_jsr_cfg.grid_mode == JSR_GRID_NPU && g_npu_direct && cmd != g_npu_direct && g_npu_paired ? 32u : 0u) |
            (g_jsr_cfg.grid_mode == JSR_GRID_NPU && g_npu_same && draw.source ? 64u : 0u);
        /* Keep unlike models out of the same correction window. */
        const unsigned route = g_jsr_cfg.grid_mode == JSR_GRID_NPU && g_jsr_cfg.npu_knots
            ? 5u : (unsigned)g_jsr_cfg.grid_mode;
        if (g_async_draw) {
            g_async_pending.iw = scene_w; g_async_pending.ih = scene_h;
            g_async_pending.ow = cw; g_async_pending.oh = ch;
            g_async_pending.route = route;
            g_async_pending.flags = flags | ((flags & 96u) == 96u ? 128u : 0u);
            g_async_pending.locked = locked;
            g_async_pending.detail = detail;
            g_async_pending.publish = 1;
        } else {
            zero_live_sr(scene_w, scene_h, cw, ch, route, flags,
                         gside > 0, locked, detail);
        }
        /* Why this frame was held, for the one line the app shows when the
         * temporal resolve is not running (hold.live, zero_metrics.h). */
        if (unmatched_game) {
            zero_live_hold(ZERO_HOLD_UNMATCHED, 0, 0, unmatched_game);
        } else {
            const struct jsr_hold_state held = jsr_verify_state(&g_verify, hold);
            zero_live_hold(held.hold, held.verdict, held.low, held.game);
        }
    }
#endif
    if (cmd == g_jsr_submit.command && locked && have_shm &&
        (shm.flags & JITTER_SHM_FLAG_FEEDBACK) && gside == 3 &&
        g_jsr_cfg.grid_mode == JSR_GRID_LITE && !jsr_detail() &&
        scene_w == 1280 && scene_h == 720 && cw == 1920 && ch == 1080)
        g_jsr_submit.eligible = 1;
    jsr_checkpoint_pipelines();
    if (locked) g_jsr_frames_locked++;
    if (g_jsr_frames_run == 1 || (g_jsr_frames_run % 300) == 0) {
        droiddeck_log("effects", "thor-jitter-sr: frames=%llu locked=%llu grid=%llu (%dx%d->%dx%d gside=%d) mode=%d fidx=%llu pid=%u j=(%.3f,%.3f) post_motion_sources=%llu",
                      (unsigned long long)g_jsr_frames_run, (unsigned long long)g_jsr_frames_locked,
                      (unsigned long long)g_jsr_frames_grid,
                      scene_w, scene_h, cw, ch, gside, g_jsr_cfg.mode,
                      (unsigned long long)fidx, pid, (double)jx, (double)jy, (unsigned long long)g_jsr_post_sources);
    }

    if (locked_out) *locked_out = locked;
    if (gside_out) *gside_out = gside;
    if (fidx_out) *fidx_out = fidx;
    if (pid_out) *pid_out = pid;
    if (jx_out) *jx_out = jx;
    if (jy_out) *jy_out = jy;
    g_jsr_out_fidx = fidx;
    g_jsr_out_jy = jy;
    g_jsr_out_yflip = g_verify.yflip;
    return 0;
}

#endif
