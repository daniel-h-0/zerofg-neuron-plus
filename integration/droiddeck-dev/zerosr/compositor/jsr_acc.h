/* The temporal resolve: one recursive, jitter-aware picture at the output size.
 *
 * Every frame's motion is searched against the last frame as it came, for the
 * accumulated picture can be soft, and what is soft fits no motion best. It is then
 * settled against the accumulated picture, which is anti-aliased and does not
 * drift, and the frame's samples are added where its jitter put them.
 * The picture four frames back tests whether a patch repeats at the
 * same phase. On settled surfaces the continuous filter can additionally
 * use four consecutive original inputs. The recursive path stays warm
 * across a broken cycle. Where motion fails, the current spatial answer
 * is available immediately.
 *
 * The base passes share one fragment layout. The optional continuous motion
 * route adds two screen passes and a one-workgroup registration solve before half.
 *   pyr x4 -> coarse (at 1/16, then 1/8) -> cost -> pick -> slope -> solve -> slope -> vote -> tally -> phase
 *   -> smooth -> half -> accumulate
 * Up to `smooth` they find each tile's motion; `phase` finds out which phase the picture
 * really shows: the label may be ahead of it. `cost` and `slope` spread a tile's samples over
 * pixels of their own: what a small pass costs is waiting for reads, and those are fast only
 * where neighbours read neighbours. `half` settles all that can be said per 2 x 2 source
 * pixels. The last, the only one at the output size, writes the history and the picture shown;
 * a repeated present runs it alone, over the same inputs. Included by jitter_sr_hook.h only. */
#include "jsr_acc_pyr_frag.h"
#include "jsr_acc_coarse_frag.h"
#include "jsr_acc_cost_frag.h"
#include "jsr_acc_pick_frag.h"
#include "jsr_acc_slope_frag.h"
#include "jsr_acc_solve_frag.h"
#include "jsr_acc_vote_frag.h"
#include "jsr_acc_tally_frag.h"
#include "jsr_acc_phase_frag.h"
#include "jsr_acc_smooth_frag.h"
#define JSR_HAS_POST_MOTION 1
#include "jsr_post_frag.h"
#include "jsr_post_half_frag.h"
#include "jsr_pin_frag.h"
#include "jsr_decide_frag.h"
#include "jsr_acc_half_frag.h"
#include "jsr_acc_frag.h"
#include "jsr_acc_cell_frag.h"
#include "jsr_acc_show_frag.h"
#include "jsr_acc_show_cell_frag.h"
#include "jsr_acc_any_frag.h"
#include "jsr_acc_show_any_frag.h"
#include "jsr_acc_quad_vert.h"

enum { ACC_PYR, ACC_COARSE, ACC_COST, ACC_PICK, ACC_SLOPE, ACC_SOLVE, ACC_VOTE, ACC_TALLY, ACC_PHASE, ACC_SMOOTH, ACC_PIN, ACC_DECIDE, ACC_HALF,
       ACC_MAIN, ACC_SHOW, ACC_MAIN_CELL, ACC_SHOW_CELL, ACC_MAIN_ANY, ACC_SHOW_ANY, ACC_POST, ACC_PASSES };
enum { ACC_LEVELS = 3 /* above the raw picture */, ACC_TAPS = 10, ACC_POST_TAPS = 13 };

struct pc_acc { float ndc[4], size[4], jit[4], st[4], cfg[4], er[3][4]; };
_Static_assert(sizeof(struct pc_acc) <= 128, "every device takes 128 bytes of push constants");

static struct {
    VkDescriptorSetLayout dsl;
    VkPipelineLayout pl, cell_pl, any_pl;
    VkRenderPass rp_f4[5], rp_lvl, rp_half, rp_main;      /* rp_f4[n]: n targets of four half floats */
    VkPipeline pipe[ACC_PASSES];
    int post, taps;               /* Extra inputs and passes only on request. */
    int state;                    /* 1 ready, -1 unavailable */
} g_acc_prog;

/* Images whose name takes [b] have a bank for the last frame and one for this. */
struct jsr_acc_images {
    struct jsr_img raw[2], lvl[ACC_LEVELS], coarse, cost[2], pick, slope[2], step, fine, vote[3], tally[3], phase[2], tile[2], turn[2], flow[2], box[2], moves[2], green[2], base[2], hist[2], pin[3], screen[2], reg[2];
};
struct jsr_acc_targets { VkFramebuffer raw[2], lvl[ACC_LEVELS], coarse, cost, pick, slope, step, vote, tally, phase[2], tile[2], half[2], pin, screen[2]; };
enum { ACC_IMAGES = sizeof(struct jsr_acc_images) / sizeof(struct jsr_img), ACC_TARGETS = sizeof(struct jsr_acc_targets) / sizeof(VkFramebuffer) };

#ifdef JSR_EXTRA_VIEWS
enum { ACC_VIEWS = 1 + JSR_EXTRA_VIEWS };
#else
enum { ACC_VIEWS = 1 };
#endif
struct jsr_acc_main { VkImageView view; VkFramebuffer fb[2]; };

static struct jsr_acc_state {
    union { struct jsr_acc_images i; struct jsr_img image[ACC_IMAGES]; };
    union { struct jsr_acc_targets f; VkFramebuffer target[ACC_TARGETS]; };
    struct jsr_acc_main main[ACC_VIEWS];
    int selected;
    VkDescriptorPool pool;
    /* [b] is the bank that holds the previous frame, [head] the source slot. */
    VkDescriptorSet pyr[2][ACC_LEVELS], solve, tally, coarse[2], cost[2], pick[2], slope[2][2], vote[2], phase[2], smooth[2];
    VkDescriptorSet pin[JSR_HIST_N], decide[2][JSR_HIST_N], pyr0[2][JSR_HIST_N], half[2][JSR_HIST_N], accumulate[2][JSR_HIST_N];
    int iw, ih, ow, oh, state, requested, post;
    struct jsr_acc_cursor c;
} g_acc;

#include "jsr_register.h"
static void jsr_acc_invalidate(void) { g_acc.c.valid = g_acc.c.warm = g_acc.c.depth = g_acc.c.post_ready = 0; }

/* One main framebuffer pair per live display view. A queued real frame
 * can remain in use while the next source draws to the returned target.
 * Never evict an in-flight pair to make room for a new one. */
static void jsr_acc_drop_main(struct jsr_acc_main *m) {
    for (int b = 0; b < 2; ++b) if (m->fb[b]) g_vk.DestroyFramebuffer(g_dev, m->fb[b], NULL);
    *m = (struct jsr_acc_main){0};
}
static void jsr_acc_forget_target(void) {
    for (int i = 0; i < ACC_VIEWS; ++i) jsr_acc_drop_main(&g_acc.main[i]);
}
/* effects_chain.c, before it destroys a target; the queue has settled. */
static void jsr_target_gone(VkImageView view) {
    for (int i = 0; i < ACC_VIEWS; ++i)
        if (view && g_acc.main[i].view == view) jsr_acc_drop_main(&g_acc.main[i]);
}

static void jsr_acc_release(void) {
    jsr_registration_release();
    struct jsr_acc_state *t = &g_acc;
    if (t->pool) g_vk.DestroyDescriptorPool(g_dev, t->pool, NULL);
    jsr_acc_forget_target();
    for (int i = 0; i < ACC_TARGETS; ++i) if (t->target[i]) g_vk.DestroyFramebuffer(g_dev, t->target[i], NULL);
    for (int i = 0; i < ACC_IMAGES; ++i) jsr_img_destroy(&t->image[i]);
    *t = (struct jsr_acc_state){0};
    g_jsr_previous.acc = t->c;    /* a discarded recording must not bring back cursors of destroyed images */
}

static void jsr_acc_destroy(void) {
    for (int i = 0; i < ACC_PASSES; ++i) if (g_acc_prog.pipe[i]) g_vk.DestroyPipeline(g_dev, g_acc_prog.pipe[i], NULL);
    if (g_acc_prog.pl) g_vk.DestroyPipelineLayout(g_dev, g_acc_prog.pl, NULL);
    if (g_acc_prog.cell_pl) g_vk.DestroyPipelineLayout(g_dev, g_acc_prog.cell_pl, NULL);
    if (g_acc_prog.any_pl) g_vk.DestroyPipelineLayout(g_dev, g_acc_prog.any_pl, NULL);
    if (g_acc_prog.dsl) g_vk.DestroyDescriptorSetLayout(g_dev, g_acc_prog.dsl, NULL);
    for (int i = 1; i < 5; ++i) if (g_acc_prog.rp_f4[i]) g_vk.DestroyRenderPass(g_dev, g_acc_prog.rp_f4[i], NULL);
    if (g_acc_prog.rp_lvl) g_vk.DestroyRenderPass(g_dev, g_acc_prog.rp_lvl, NULL);
    if (g_acc_prog.rp_half) g_vk.DestroyRenderPass(g_dev, g_acc_prog.rp_half, NULL);
    if (g_acc_prog.rp_main) g_vk.DestroyRenderPass(g_dev, g_acc_prog.rp_main, NULL);
    memset(&g_acc_prog, 0, sizeof(g_acc_prog));
}

static const VkFormat ACC_F4[4] = {VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT};
/* The pyramid; the history, at the output size: luma, two colour differences and how luma bends;
 * the solver's sums; what jsr_acc_half.frag writes: flow, box, moves, green, base. */
static const VkFormat ACC_LVL = VK_FORMAT_R16G16_SFLOAT, ACC_HIST = VK_FORMAT_R8G8B8A8_UNORM,
    ACC_HALF_FMT[5] = {VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R16G16_SFLOAT},
    ACC_POST_FMT[5] = {VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R16G16_SFLOAT};

/* Pipelines `first` to `last` over a layout; n: targets, of rp_f4 where there is no other pass. */
static int jsr_acc_pipes(int first, int last, VkPipelineLayout pl) {
#define ACC_CODE(c) c, sizeof(c)
    struct { const uint32_t *code; size_t size; int n; VkRenderPass rp; const char *name; } p[ACC_PASSES] = {
        [ACC_PYR]          = {ACC_CODE(jsr_acc_pyr_code), 1, g_acc_prog.rp_lvl, "zero_acc_pyr"},
        [ACC_COARSE]       = {ACC_CODE(jsr_acc_coarse_code), 1, VK_NULL_HANDLE, "zero_acc_coarse"},
        [ACC_COST]         = {ACC_CODE(jsr_acc_cost_code), 2, VK_NULL_HANDLE, "zero_acc_cost"},
        [ACC_PICK]         = {ACC_CODE(jsr_acc_pick_code), 1, VK_NULL_HANDLE, "zero_acc_pick"},
        [ACC_SLOPE]        = {ACC_CODE(jsr_acc_slope_code), 2, VK_NULL_HANDLE, "zero_acc_slope"},
        [ACC_SOLVE]        = {ACC_CODE(jsr_acc_solve_code), 1, VK_NULL_HANDLE, "zero_acc_solve"},
        [ACC_VOTE]         = {ACC_CODE(jsr_acc_vote_code), 4, VK_NULL_HANDLE, "zero_acc_vote"},
        [ACC_TALLY]        = {ACC_CODE(jsr_acc_tally_code), 3, VK_NULL_HANDLE, "zero_acc_tally"},
        [ACC_PHASE]        = {ACC_CODE(jsr_acc_phase_code), 1, VK_NULL_HANDLE, "zero_acc_phase"},
        [ACC_SMOOTH]       = {ACC_CODE(jsr_acc_smooth_code), 2, VK_NULL_HANDLE, "zero_acc_smooth"},
        [ACC_PIN]          = {ACC_CODE(jsr_pin_code), 3, VK_NULL_HANDLE, "zero_pin"},
        [ACC_DECIDE]       = {ACC_CODE(jsr_decide_code), 1, VK_NULL_HANDLE, "zero_decide"},
        [ACC_HALF]         = {ACC_CODE(jsr_acc_half_code), 5, g_acc_prog.rp_half, "zero_acc_half"},
        [ACC_MAIN]         = {ACC_CODE(jsr_acc_code), 2, g_acc_prog.rp_main, "zero_acc"},
        [ACC_SHOW]         = {ACC_CODE(jsr_acc_show_code), 2, g_acc_prog.rp_main, "zero_acc_show"},
        [ACC_MAIN_CELL]    = {ACC_CODE(jsr_acc_cell_code), 2, g_acc_prog.rp_main, "zero_acc_cell"},
        [ACC_SHOW_CELL]    = {ACC_CODE(jsr_acc_show_cell_code), 2, g_acc_prog.rp_main, "zero_acc_show_cell"},
        [ACC_MAIN_ANY]     = {ACC_CODE(jsr_acc_any_code), 2, g_acc_prog.rp_main, "zero_acc_any"},
        [ACC_POST]         = {ACC_CODE(jsr_post_code), 2, g_acc_prog.rp_main, "zero_post_motion"},
        [ACC_SHOW_ANY]     = {ACC_CODE(jsr_acc_show_any_code), 2, g_acc_prog.rp_main, "zero_acc_show_any"},
    };
    if (g_acc_prog.post) {
        p[ACC_HALF].code = jsr_post_half_code;
        p[ACC_HALF].size = sizeof(jsr_post_half_code);
        p[ACC_HALF].name = "zero_post_half";
    }
    /* From ACC_HALF on the vertex shader reads the phase; before it there is none to read. */
    VkShaderModule quad = shader(ACC_CODE(upscale_vert_code)), vert = shader(ACC_CODE(jsr_acc_quad_code));
#undef ACC_CODE
    int ok = quad && vert;
    for (int k = first; ok && k <= last; ++k) {
        if (g_acc_prog.pipe[k] || (!g_acc_prog.post && (k == ACC_PIN || k == ACC_DECIDE))) continue;
        ok = !!(g_acc_prog.pipe[k] = jsr_targets_pipeline(k < ACC_HALF ? quad : vert, p[k].code, p[k].size, p[k].rp ? p[k].rp : g_acc_prog.rp_f4[p[k].n], pl, p[k].name, (uint32_t)p[k].n));
    }
    if (vert) g_vk.DestroyShaderModule(g_dev, vert, NULL);
    if (quad) g_vk.DestroyShaderModule(g_dev, quad, NULL);
    return ok;
}

static int jsr_acc_layout(const VkDescriptorSetLayout *sets, uint32_t n, VkPipelineLayout *out) {
    VkPushConstantRange pc = {.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, .size = sizeof(struct pc_acc)};
    VkPipelineLayoutCreateInfo pl = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = n, .pSetLayouts = sets, .pushConstantRangeCount = 1, .pPushConstantRanges = &pc};
    return g_vk.CreatePipelineLayout(g_dev, &pl, NULL, out) == VK_SUCCESS;
}

/* Explicit opt-in for matching the pipeline layouts of the two modes.
 * The third request still uses ordinary shaders, targets and history. */
enum { ACC_ORDINARY, ACC_MOTION, ACC_SHARED_LAYOUT };
static int jsr_acc_post_eligible(int continuous, uint32_t pattern) {
    return continuous && g_jsr_cfg.mode == 1 && g_jsr_cfg.verify == 1 &&
           !g_jsr_cfg.phase_lag && g_jsr_cfg.sign == 1.0f && g_jsr_cfg.auto_flip_y && pattern == 1;
}
static int jsr_acc_request(int continuous, uint32_t pattern) {
    if (!jsr_acc_post_eligible(continuous, pattern)) return ACC_ORDINARY;
    if (g_jsr_cfg.post_motion) return ACC_MOTION;
#if defined(JSR_POST_SHARED_LAYOUT) && JSR_POST_SHARED_LAYOUT
    if (jsr_pipeline_active() && g_zsr.dsl && g_dsl) return ACC_SHARED_LAYOUT;
#endif
    return ACC_ORDINARY;
}

static int jsr_acc_program_ensure(int post, int shared) {
    const int taps = post || shared ? ACC_POST_TAPS : ACC_TAPS;
    /* Retain a rejected regular program across target size changes. */
    if (g_acc_prog.state && (post != g_acc_prog.post ||
                             (g_acc_prog.state > 0 && taps != g_acc_prog.taps))) jsr_acc_destroy();
    if (g_acc_prog.state) return g_acc_prog.state > 0;
    g_acc_prog.post = post;
    g_acc_prog.taps = taps;
    /* The half-size pass draws five pictures at once; a device need take only four. */
    VkPhysicalDeviceProperties p;
    if (!g_vk.GetPhysicalDeviceProperties) goto fail;
    g_vk.GetPhysicalDeviceProperties(g_pd, &p);
    if (p.limits.maxColorAttachments < JSR_TARGETS) goto fail;
    /* The continuous path adds a sampler and a dynamic uniform buffer. */
    if (shared && (p.limits.maxPerStageDescriptorSamplers < ACC_POST_TAPS + 1 ||
                   p.limits.maxPerStageDescriptorSampledImages < ACC_POST_TAPS + 1 ||
                   p.limits.maxDescriptorSetSamplers < ACC_POST_TAPS + 1 ||
                   p.limits.maxDescriptorSetSampledImages < ACC_POST_TAPS + 1 ||
                   p.limits.maxPerStageResources < ACC_POST_TAPS + 2 + JSR_TARGETS)) goto fail;
    const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if (!jsr_format_supports(ACC_F4[0], need) || !jsr_format_supports(ACC_LVL, need) || !jsr_format_supports(ACC_HIST, need)) goto fail;
    VkDescriptorSetLayoutBinding b[ACC_POST_TAPS];
    for (uint32_t i = 0; i < (uint32_t)g_acc_prog.taps; ++i)
        /* The vertex shaders read some of them; one write fills them all, which asks for equal stages. */
        b[i] = (VkDescriptorSetLayoutBinding){i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = (uint32_t)g_acc_prog.taps, .pBindings = b};
    if (g_vk.CreateDescriptorSetLayout(g_dev, &di, NULL, &g_acc_prog.dsl) != VK_SUCCESS) goto fail;
    if (!jsr_acc_layout(&g_acc_prog.dsl, 1, &g_acc_prog.pl)) goto fail;
    /* ACC_PHASE draws through rp_f4[1], and jsr_acc_quad.vert reads what it drew. */
    for (int n = 1; n < 5; ++n)
        if (!jsr_color_passes(ACC_F4, n, n == 1 ? VK_PIPELINE_STAGE_VERTEX_SHADER_BIT : 0, &g_acc_prog.rp_f4[n])) goto fail;
    if (!jsr_color_passes(&ACC_LVL, 1, 0, &g_acc_prog.rp_lvl) || !jsr_color_passes(post ? ACC_POST_FMT : ACC_HALF_FMT, 5, 0, &g_acc_prog.rp_half) ||
        !jsr_color_passes((VkFormat[]){g_fx_fmt, ACC_HIST}, 2, VK_PIPELINE_STAGE_TRANSFER_BIT, &g_acc_prog.rp_main) ||
        !jsr_acc_pipes(0, ACC_SHOW, g_acc_prog.pl)) goto fail;
    g_acc_prog.state = 1;
    return 1;
fail:
    jsr_acc_destroy();
    if (post || shared) return 0;
    g_acc_prog.state = -1;
    droiddeck_log("effects", "ZeroSR accumulator unavailable, keeping the four-phase resolve");
    return 0;
}

/* The NPU's direct R8 answer sits in a texel buffer in a second set (jsr_r8.h). */
static int jsr_acc_cells_ensure(VkDescriptorSetLayout cells) {
    if (g_acc_prog.pipe[ACC_SHOW_CELL]) return 1;
    if (!g_acc_prog.cell_pl && !jsr_acc_layout((VkDescriptorSetLayout[]){g_acc_prog.dsl, cells}, 2, &g_acc_prog.cell_pl)) return 0;
    return jsr_acc_pipes(ACC_MAIN_CELL, ACC_SHOW_CELL, g_acc_prog.cell_pl);
}

/* The any-ratio network (zsr_spatial.h): its weights in a second set, its cells in a third. */
static int jsr_acc_any_ensure(void) {
    if (g_acc_prog.pipe[ACC_SHOW_ANY]) return 1;
    if (!g_acc_prog.any_pl && !jsr_acc_layout((VkDescriptorSetLayout[]){g_acc_prog.dsl, g_zsr.dsl, g_dsl}, 3, &g_acc_prog.any_pl)) return 0;
    if (!jsr_acc_pipes(ACC_MAIN_ANY, ACC_SHOW_ANY, g_acc_prog.any_pl)) return 0;
    if (g_acc_prog.post && !jsr_acc_pipes(ACC_POST, ACC_POST, g_acc_prog.any_pl))
        droiddeck_log("effects", "ZeroSR post motion pipeline unavailable, using the regular accumulator");
    return 1;
}

/* n images of a size and their framebuffer, if they share one. */
static int jsr_acc_views(VkFramebuffer *fb, VkRenderPass rp, int w, int h, uint32_t n, const VkImageView *v) {
    VkFramebufferCreateInfo fi = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = rp,
        .attachmentCount = n, .pAttachments = v, .width = (uint32_t)w, .height = (uint32_t)h, .layers = 1};
    return g_vk.CreateFramebuffer(g_dev, &fi, NULL, fb) == VK_SUCCESS;
}
static int jsr_acc_targets(VkFramebuffer *fb, VkRenderPass rp, int w, int h, int n, struct jsr_img *const *im, const VkFormat *f) {
    VkImageView v[5];
    for (int i = 0; i < n; ++i) {
        if (jsr_img_create(im[i], w, h, f[i], VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0) return 0;
        v[i] = im[i]->view;
    }
    return !fb || jsr_acc_views(fb, rp, w, h, (uint32_t)n, v);
}
static int jsr_acc_set(VkDescriptorSet *ds, int n, const struct jsr_img *const *taps) {
    VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = g_acc.pool, .descriptorSetCount = 1, .pSetLayouts = &g_acc_prog.dsl};
    if (g_vk.AllocateDescriptorSets(g_dev, &ai, ds) != VK_SUCCESS) return 0;
    /* Padding must never read the unallocated post evidence images. */
    if (!g_acc_prog.post && n > ACC_TAPS) n = ACC_TAPS;
    VkDescriptorImageInfo ii[ACC_POST_TAPS];
    for (int i = 0; i < g_acc_prog.taps; ++i)   /* spare bindings repeat the first */
        ii[i] = (VkDescriptorImageInfo){g_sampler, taps[i < n ? i : 0]->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = *ds,
        .descriptorCount = (uint32_t)g_acc_prog.taps, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = ii};
    g_vk.UpdateDescriptorSets(g_dev, 1, &w, 0, NULL);
    return 1;
}

static int jsr_acc_ensure(int iw, int ih, int ow, int oh, int request) {
    struct jsr_acc_state *t = &g_acc;
    if (t->state && t->requested == request && t->iw == iw && t->ih == ih && t->ow == ow && t->oh == oh) return t->state > 0;
    int shared = request == ACC_SHARED_LAYOUT;
    if (t->state) {
        if (vkp_completion_unknown() || !vkp_framegen_wait_idle()) return 0;
        /* Keep a working ten-tap fallback during dynamic resolution changes. */
        if (shared && t->requested == request && g_acc_prog.taps == ACC_TAPS) shared = 0;
        jsr_acc_release();
    }
    /* A live change can replace both the descriptor layout and the output
     * format for motion evidence. Never reuse a pipeline of the other kind.
     * An unsupported experiment falls back once per size, without asking
     * either neural worker to retry. */
    int post = request == ACC_MOTION;
prepare:
    /* Check the second and third descriptor sets before committing to the
     * shared layout. A rejected layout must not cost the ordinary resolve. */
    if (!jsr_acc_program_ensure(post, shared) || (shared && !jsr_acc_any_ensure())) goto fail;
    t->requested = request;
    t->post = post;
    t->iw = iw; t->ih = ih; t->ow = ow; t->oh = oh;
    struct jsr_acc_images *m = &t->i;
    const int hw = (iw + 1) / 2, hh = (ih + 1) / 2, tw = (hw + 7) / 8, th = (hh + 7) / 8;
#define ACC_OUT(fb, w, h, ...) do { struct jsr_img *const im[] = {__VA_ARGS__}; const int n = (int)(sizeof(im) / sizeof(im[0])); \
        if (!jsr_acc_targets(fb, g_acc_prog.rp_f4[n], w, h, n, im, ACC_F4)) goto fail; } while (0)
    for (int b = 0; b < 2; ++b)
        if (!jsr_acc_targets(&t->f.raw[b], g_acc_prog.rp_lvl, hw, hh, 1, (struct jsr_img *[]){&m->raw[b]}, &ACC_LVL)) goto fail;
    for (int i = 0, w = hw / 2, h = hh / 2; i < ACC_LEVELS; ++i, w = w > 1 ? w / 2 : 1, h = h > 1 ? h / 2 : 1)
        if (!jsr_acc_targets(&t->f.lvl[i], g_acc_prog.rp_lvl, w, h, 1, (struct jsr_img *[]){&m->lvl[i]}, &ACC_LVL)) goto fail;
    if (post) ACC_OUT(&t->f.pin, (iw+3)/4, (ih+3)/4, &m->pin[0], &m->pin[1], &m->pin[2]);
    ACC_OUT(&t->f.coarse, tw, th, &m->coarse);
    ACC_OUT(&t->f.cost, tw * 4, th * 4, &m->cost[0], &m->cost[1]);
    ACC_OUT(&t->f.pick, tw, th, &m->pick);
    ACC_OUT(&t->f.slope, tw * 2, th * 2, &m->slope[0], &m->slope[1]);
    ACC_OUT(&t->f.step, tw, th, &m->step);
    ACC_OUT(&t->f.vote, tw, th, &m->fine, &m->vote[0], &m->vote[1], &m->vote[2]);
    ACC_OUT(&t->f.tally, 16, 9, &m->tally[0], &m->tally[1], &m->tally[2]);
    for (int b = 0; b < 2; ++b) {
        if (post) ACC_OUT(&t->f.screen[b], (iw+3)/4, (ih+3)/4, &m->screen[b]);
        ACC_OUT(&t->f.phase[b], 7, 1, &m->phase[b]);
        ACC_OUT(&t->f.tile[b], tw, th, &m->tile[b], &m->turn[b]);
        if (!jsr_acc_targets(&t->f.half[b], g_acc_prog.rp_half, hw, hh, 5, (struct jsr_img *[]){&m->flow[b], &m->box[b], &m->moves[b], &m->green[b], &m->base[b]}, post ? ACC_POST_FMT : ACC_HALF_FMT) ||
            !jsr_acc_targets(NULL, VK_NULL_HANDLE, ow, oh, 1, (struct jsr_img *[]){&m->hist[b]}, &ACC_HIST)) goto fail;
    }
#undef ACC_OUT
    if (post && !jsr_registration_open(m)) goto fail;

    /* Post adds one pin set and two banked decision sets per source. */
    const uint32_t sets = (uint32_t)g_jsr_slots * (6u + 3u * (uint32_t)post) + 2u * ACC_LEVELS + 2u + 2u * 8u;
    VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sets * (uint32_t)g_acc_prog.taps};
    VkDescriptorPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = sets, .poolSizeCount = 1, .pPoolSizes = &ps};
    if (g_vk.CreateDescriptorPool(g_dev, &pi, NULL, &t->pool) != VK_SUCCESS) goto fail;
#define ACC_SET(ds, ...) do { const struct jsr_img *const taps[] = {__VA_ARGS__}; \
        if (!jsr_acc_set(ds, (int)(sizeof(taps) / sizeof(taps[0])), taps)) goto fail; } while (0)
    ACC_SET(&t->solve, &m->slope[0], &m->slope[1], &m->pick);
    ACC_SET(&t->tally, &m->vote[0], &m->vote[1], &m->vote[2]);
    for (int b = 0; b < 2; ++b) {
        for (int i = 0; i < ACC_LEVELS; ++i) ACC_SET(&t->pyr[b][i], i ? &m->lvl[i - 1] : &m->raw[!b], &m->raw[b]);
        ACC_SET(&t->coarse[b], &m->lvl[0], &m->lvl[1], &m->lvl[2], &m->tile[b]);
        ACC_SET(&t->cost[b], &m->lvl[0], &m->coarse, &m->tile[b], &m->phase[b]);
        ACC_SET(&t->pick[b], &m->cost[0], &m->coarse, &m->tile[b], &m->cost[1]);
        ACC_SET(&t->slope[b][0], &m->raw[!b], &m->base[b], &m->pick, &m->phase[b]);
        ACC_SET(&t->slope[b][1], &m->raw[!b], &m->base[b], &m->step, &m->phase[b]);
        ACC_SET(&t->vote[b], &m->slope[0], &m->slope[1], &m->pick, &m->step, &m->tile[b], &m->phase[b], &m->turn[b]);
        ACC_SET(&t->phase[b], &m->tally[0], &m->tally[1], &m->tally[2], &m->phase[b], &m->fine, &m->lvl[0]);
        ACC_SET(&t->smooth[b], &m->fine, &m->tile[b], &m->phase[b], &m->phase[!b], &m->turn[b]);
        for (int head = 0; head < g_jsr_slots; ++head) {
            const struct jsr_img *cur = &g_jsr_hist[head];
            if (post && !b) ACC_SET(&t->pin[head], cur,
                    &g_jsr_hist[jsr_history_slot(g_jsr_slots, head, 1)],
                    &g_jsr_hist[jsr_history_slot(g_jsr_slots, head, 2)],
                    &g_jsr_hist[jsr_history_slot(g_jsr_slots, head, 3)]);
            if (post) ACC_SET(&t->decide[b][head], &m->pin[0], &m->pin[1], &m->pin[2], &m->tile[!b], cur,
                    &g_jsr_hist[jsr_history_slot(g_jsr_slots, head, 1)],
                    &g_jsr_hist[jsr_history_slot(g_jsr_slots, head, 4)], &m->tile[b], &m->phase[!b]);
            ACC_SET(&t->pyr0[b][head], cur);
            ACC_SET(&t->half[b][head], &m->raw[!b], &m->lvl[0], &m->tile[!b], &m->phase[!b], cur, &m->box[b], &m->moves[b], &m->green[b], &m->base[b],
                    &g_jsr_hist[jsr_history_slot(g_jsr_slots, head, 4)], &m->screen[!b]);
            /* Binding 2 supplies the confidence ages. Ordinary shaders
             * use only the first ten bindings and never read ages. */
            ACC_SET(&t->accumulate[b][head], cur, &m->hist[b], &m->moves[!b], &m->phase[!b], &m->flow[!b], &m->box[!b], &g_res_img,
                    &g_jsr_hist[jsr_history_slot(g_jsr_slots, head, 1)],
                    &g_jsr_hist[jsr_history_slot(g_jsr_slots, head, 2)],
                    &g_jsr_hist[jsr_history_slot(g_jsr_slots, head, 3)], &m->screen[!b], &m->flow[b], &m->reg[!b]);
        }
    }
#undef ACC_SET
    t->state = 1;
    droiddeck_log("effects", "ZeroSR accumulator ready %dx%d -> %dx%d post_motion=%d", iw, ih, ow, oh, post);
    return 1;
fail:
    jsr_acc_release();
    if (shared) {
        shared = 0;
        droiddeck_log("effects", "ZeroSR shared layout unavailable, keeping ten taps");
        goto prepare;
    }
    if (post) {
        post = 0;
        droiddeck_log("effects", "ZeroSR post motion unavailable, keeping the regular accumulator");
        goto prepare;
    }
    t->requested = request;
    t->iw = iw; t->ih = ih; t->ow = ow; t->oh = oh;
    t->state = -1;
    droiddeck_log("effects", "ZeroSR accumulator unavailable at %dx%d -> %dx%d", iw, ih, ow, oh);
    return 0;
}

static void jsr_acc_begin(VkCommandBuffer cmd, VkRenderPass rp, VkFramebuffer fb, int w, int h) {
    VkViewport vp = {0, 0, (float)w, (float)h, 0, 1};
    VkRect2D sc = {{0, 0}, {(uint32_t)w, (uint32_t)h}};
    g_vk.CmdSetViewport(cmd, 0, 1, &vp);
    g_vk.CmdSetScissor(cmd, 0, 1, &sc);
    const VkClearValue clear = {0};
    VkRenderPassBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp, .framebuffer = fb,
        .renderArea = sc, .clearValueCount = 1, .pClearValues = &clear};
    g_vk.CmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
}
static void jsr_acc_push(VkCommandBuffer cmd, VkPipelineLayout pl, const struct pc_acc *pc) {
    g_vk.CmdPushConstants(cmd, pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(*pc), pc);
}
static void jsr_acc_pass(VkCommandBuffer cmd, int k, VkRenderPass rp, VkFramebuffer fb, int w, int h,
                         VkDescriptorSet ds, const struct pc_acc *pc) {
    jsr_acc_begin(cmd, rp, fb, w, h);
    g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_acc_prog.pipe[k]);
    g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_acc_prog.pl, 0, 1, &ds, 0, NULL);
    jsr_acc_push(cmd, g_acc_prog.pl, pc);
    g_vk.CmdDraw(cmd, 4, 1, 0, 0);
    g_vk.CmdEndRenderPass(cmd);
}

/* er[k - 1]: how far the labels of slot h (xy) and of the last one (zw) would be off if
 * their pictures were k phases on. */
static void jsr_acc_errors(int h, int last, float er[3][4]) {
    for (int k = 1; k < 4; ++k) for (int z = 0; z < 2; ++z) {
        const struct jsr_acc_label *l = &g_acc_label[z ? last : h];
        const int8_t *a = jsr_phase_step(l->pattern, l->pid), *b = jsr_phase_step(l->pattern, l->pid + (uint32_t)k);
        er[k - 1][2 * z] = g_jsr_cfg.sign * (float)(a[0] - b[0]) / 16.0f;
        er[k - 1][2 * z + 1] = g_jsr_cfg.sign * (l->yflip ? -1.0f : 1.0f) * (float)(a[1] - b[1]) / 16.0f;
    }
}

static int jsr_acc_draws_into(VkImageView view) {
    if (!view) return 0;
    struct jsr_acc_state *t = &g_acc;
    int slots = 1, free_slot = -1;
#ifdef JSR_EXTRA_VIEWS
    if (JSR_KEEP_VIEWS) slots = ACC_VIEWS;
#endif
    for (int i = 0; i < ACC_VIEWS; ++i) {
        if (t->main[i].view == view) {
            t->selected = i;
            return 1;
        }
        if (i < slots && free_slot < 0 && !t->main[i].view) free_slot = i;
    }
    if (free_slot < 0) {
        if (vkp_completion_unknown() || !vkp_framegen_wait_idle()) return 0;
        jsr_acc_forget_target();
        free_slot = 0;
    }
    struct jsr_acc_main *m = &t->main[free_slot];
    for (int b = 0; b < 2; ++b) {
        if (!jsr_acc_views(&m->fb[b], g_acc_prog.rp_main, t->ow, t->oh, 2, (VkImageView[]){view, t->i.hist[b].view})) {
            m->fb[b] = VK_NULL_HANDLE;
            jsr_acc_drop_main(m);
            return 0;
        }
    }
    m->view = view;
    t->selected = free_slot;
    return 1;
}

/* Source slot `head` into the target of jsr_acc_draws_into. `cells` is the NPU's answer when it is read in place;
 * `any`, where not NULL, is where the any-ratio network's weights for this frame are. */
static void jsr_acc_run(VkCommandBuffer cmd, int head, int gside, VkDescriptorSet cells, const uint32_t *any, VkDescriptorSet knots) {
    struct jsr_acc_state *t = &g_acc;
    const int shown = t->c.valid && t->c.head == head;   /* this frame is already in the history */
    struct pc_acc pc = {.size = {(float)t->iw, (float)t->ih, (float)t->ow, (float)t->oh},
                        .cfg = {(float)g_jsr_cfg.mode}};
    SET_NDC(pc);
    if (!shown) {
        const int b = t->c.bank, w = !b, last = jsr_history_slot(g_jsr_slots, head, 1);
        const int valid = t->c.valid && t->c.head == last;
        if (!t->c.ready) {
            /* First use: whatever a pass may bind before it is written. */
            for (int i = 0; i < ACC_IMAGES; ++i) if (t->image[i].img)
                barrier(cmd, t->image[i].img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
            t->c.ready = 1;
        }
        pc.jit[0] = g_jsr_cfg.sign * g_jsr_jx[head]; pc.jit[1] = g_jsr_cfg.sign * g_jsr_jy[head];
        pc.jit[2] = g_jsr_cfg.sign * g_jsr_jx[last]; pc.jit[3] = g_jsr_cfg.sign * g_jsr_jy[last];
        pc.st[0] = (float)valid;
        const int turn = g_acc_label[head].rotation;
        const struct jsr_acc_images *m = &t->i;
        jsr_acc_errors(head, last, pc.er);
#define ACC_RUN(k, out, im, ds) jsr_acc_pass(cmd, k, k == ACC_HALF ? g_acc_prog.rp_half : k == ACC_PYR ? g_acc_prog.rp_lvl : g_acc_prog.rp_f4[acc_n[k]], out, (im).w, (im).h, ds, &pc)
        static const int acc_n[ACC_PASSES] = {[ACC_COARSE] = 1, [ACC_COST] = 2, [ACC_PICK] = 1, [ACC_SLOPE] = 2, [ACC_SOLVE] = 1, [ACC_VOTE] = 4,
                                              [ACC_TALLY] = 3, [ACC_PHASE] = 1, [ACC_SMOOTH] = 2, [ACC_PIN] = 3, [ACC_DECIDE] = 1};
        ACC_RUN(ACC_PYR, t->f.raw[w], m->raw[w], t->pyr0[b][head]);     /* pc.st[3] is 0; the next frame looks for its motion in it */
        if (valid) for (int i = 0; i < ACC_LEVELS; ++i) {
            pc.st[3] = (float)(i + 1);
            ACC_RUN(ACC_PYR, t->f.lvl[i], m->lvl[i], t->pyr[b][i]);
        }
        pc.st[1] = t->c.voted ? (float)((t->c.turn - turn) & 3) : 8.0f;
        pc.st[3] = (float)(valid && t->c.warm);          /* last frame's motion is known */
        if (valid) {
            ACC_RUN(ACC_COARSE, t->f.coarse, m->coarse, t->coarse[b]);
            ACC_RUN(ACC_COST, t->f.cost, m->cost[0], t->cost[b]);
            ACC_RUN(ACC_PICK, t->f.pick, m->pick, t->pick[b]);
            ACC_RUN(ACC_SLOPE, t->f.slope, m->slope[0], t->slope[b][0]);
            ACC_RUN(ACC_SOLVE, t->f.step, m->step, t->solve);
            ACC_RUN(ACC_SLOPE, t->f.slope, m->slope[0], t->slope[b][1]);
            ACC_RUN(ACC_VOTE, t->f.vote, m->fine, t->vote[b]);
            ACC_RUN(ACC_TALLY, t->f.tally, m->tally[0], t->tally);
        }
        pc.cfg[3] = (float)(any != NULL);  /* Shared-knot phase and history estimates. */
        ACC_RUN(ACC_PHASE, t->f.phase[w], m->phase[w], t->phase[b]);
        t->c.voted = 1; t->c.turn = turn;
        /* This check uses the raw input ring. The four preceding images
         * can already be present when the accumulator first locks. */
        const struct jsr_acc_label *now = &g_acc_label[head], *four = &g_acc_label[jsr_history_slot(g_jsr_slots, head, 4)];
        if (any)
            pc.st[2] = (float)(jsr_has_sources(g_jsr_slots, g_jsr_head, head, g_jsr_history.count, 5) &&
                               jsr_same_projection(now, four, 4));
        else
            pc.st[2] = (float)(g_jsr_slots > 4 && now->pattern == four->pattern && !((now->pid ^ four->pid) & 3));
        if (valid) ACC_RUN(ACC_SMOOTH, t->f.tile[w], m->tile[w], t->smooth[b]);
        /* A same-source repaint may gain a response after the first draw.
         * Only reuse screen evidence written for this bank and source. */
        t->c.post_ready = 0;
        if (any && valid && t->post && g_acc_prog.pipe[ACC_POST] &&
            jsr_source_cycle(g_acc_label, g_jsr_slots, g_jsr_head, head, g_jsr_history.count, t->c.depth + 1)) {
            ACC_RUN(ACC_PIN, t->f.pin, m->pin[0], t->pin[head]);
            ACC_RUN(ACC_DECIDE, t->f.screen[w], m->screen[w], t->decide[b][head]);
            t->c.post_ready = 1;
        }
        /* Half may sample the grid only after this source's vote. The
         * final resolve sets cfg[2] again for its rounding noise. */
        pc.cfg[2] = (float)t->c.post_ready;
        ACC_RUN(ACC_HALF, t->f.half[w], m->flow[w], t->half[b][head]);
        if (t->post && g_acc_prog.pipe[ACC_POST])
            jsr_register_motion(cmd, w, &pc, valid && any != NULL,
                                pc.st[2] > .5f && jsr_same_projection(now, &g_acc_label[last], 1));
#undef ACC_RUN

        t->c.bank = w;
        t->c.head = head;
        t->c.warm = valid;
        t->c.depth = !valid ? 1 : t->c.depth < 4 ? t->c.depth + 1 : 4;
        t->c.valid = 1;
        ++t->c.tick;
    }
    /* The rounding noise must not come back with the jitter: a still picture would keep its pattern.
     * Nor may it always run the same way: it takes longer from its top to its bottom than back, so
     * all that is stored would sit a little low. It turns round every 21 frames. */
    pc.cfg[2] = (float)((t->c.tick / 21u & 1u ? 0u - t->c.tick : t->c.tick) * 2654435769u) * 0x1p-32f;
    const int w = t->c.bank;
    const VkPipelineLayout pl = any ? g_acc_prog.any_pl : cells ? g_acc_prog.cell_pl : g_acc_prog.pl;
    const VkDescriptorSet ds[3] = {t->accumulate[!w][head], any ? g_zsr.ds : cells, knots};
    pc.jit[0] = g_jsr_cfg.sign * g_jsr_jx[head]; pc.jit[1] = g_jsr_cfg.sign * g_jsr_jy[head];
    /* The phase pass is finished. Reuse its push constant space for the
     * three preceding projections. Never advance the depth on a repaint. */
    if (any && jsr_source_cycle(g_acc_label, g_jsr_slots, g_jsr_head, head, g_jsr_history.count, t->c.depth)) {
        pc.cfg[3] = 1.0f;
        for (int i = 1; i < 4; ++i) {
            int tap = jsr_history_slot(g_jsr_slots, head, i);
            pc.er[i-1][0] = g_jsr_cfg.sign * g_jsr_jx[tap];
            pc.er[i-1][1] = g_jsr_cfg.sign * g_jsr_jy[tap];
        }
    } else pc.cfg[3] = 0.0f;
    /* The network's bytes: 128 is nothing, and 127 more is .46. No answer: worth nothing. */
    const float worth[4] = {(float)gside, gside > 2 ? g_jsr_cfg.grid_str * .46f * 255.0f / 127.0f : 0.0f,
                            gside > 2 ? g_jsr_cfg.grid_str * -.46f * 128.0f / 127.0f : 0.0f, .25f * g_jsr_cfg.sharp};
    memcpy(pc.st, worth, sizeof(worth));
    if (any) { pc.st[1] = 1.0f; pc.st[2] = 0.0f; }   /* its weights hold the strength already */
    jsr_acc_begin(cmd, g_acc_prog.rp_main, t->main[t->selected].fb[w], t->ow, t->oh);
    g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, any ? 3 : cells ? 2 : 1, ds, any ? 1 : 0, any);
    const int post = any && t->c.post_ready && pc.cfg[3] > .5f && g_acc_prog.pipe[ACC_POST];
    const int main = (any ? ACC_MAIN_ANY : cells ? ACC_MAIN_CELL : ACC_MAIN) + (g_jsr_cfg.mode >= 2);
    if (post && !shown) ++g_jsr_post_sources;
    g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_acc_prog.pipe[post ? ACC_POST : main]);
    jsr_acc_push(cmd, pl, &pc);
    if (g_async_draw) {
        /* Exactly one of the two has an instance: with the NPU's answer, or without. */
        g_async.draw(cmd, g_async_draw, 0, 1, sizeof(VkDrawIndirectCommand));
        pc.st[1] = pc.st[2] = 0.0f;
        jsr_acc_push(cmd, pl, &pc);
        g_async.draw(cmd, g_async_draw, sizeof(VkDrawIndirectCommand), 1, sizeof(VkDrawIndirectCommand));
    } else g_vk.CmdDraw(cmd, 4, 1, 0, 0);
    g_vk.CmdEndRenderPass(cmd);
}
