"""Build an instrumented overlay in an isolated, disposable 5e3228a export."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tarfile
import tempfile

HERE = Path(__file__).resolve().parent
TARBALL = "0ca2cc28efebbddd0b689192bebd3e3bf7c9ace9478f948d5562b5c97c66aaea"
COMMIT = "5e3228af77cc7fc44613ee531684f6df3db63348"
SC = "app/src/main/cpp/waylandcomp/src/sc_layer.c"


def require(ok, message):
    if not ok:
        raise ValueError(message)


def edit(text, before, after):
    require(text.count(before) == 1, "ambiguous probe anchor: " + before[:68])
    return text.replace(before, after)


def hook(text):
    text = edit(text, '#include "framegen_neuron.h"',
                '#include "framegen_neuron.h"\n#define ZPANEL_IMPLEMENTATION\n#include "zero_panel.h"')
    # The test overlay observes the existing predicates. Do not sample
    # the focus feed twice or record surface, process or buffer handles.
    text = edit(text, 'uint64_t *frame) {\n    const uint32_t owner = g_jsr_foreground_pid;',
                'uint64_t *frame, unsigned *why) {\n    const uint32_t owner = g_jsr_foreground_pid;')
    for i, pred in enumerate(('owner != s->game_pid))', 'id->surface != g_jsr_source.surface))'), 7):
        text = edit(text, pred + '\n        return JSR_NO_MATCH;',
                    pred + f' {{ *why = {i}; return JSR_NO_MATCH; }}')
    text = edit(text, '    int permit_receipt = !guarded;', '''    int permit_receipt = !guarded;
    unsigned zp_why = have_shm ? 6 : 5, zp_state = 0;
    unsigned zp_proven = 0;
    uint64_t zp_last = 0, zp_commit = 0;
    if (guarded) {
        const struct jsr_identity *prior = &g_jsr_identity;
        zp_commit = prior->serial;
        zp_last = zp_commit ? prior->frame : 0;
        const uint64_t serial = g_jsr_source.serial;
        const uint64_t head = shm.head_frame_idx;
        zp_state = (zp_commit ? 1u : 0u) | (zp_commit && prior->uncertain ? 2u : 0u) |
            ((shm.pad1 & JITTER_PREVIOUS_ACK) ? 4u : 0u) |
            (!have_shm && jitter_present_pending(&shm) ? 64u : 0u);
#if defined(ZERO_ATTACH) && ZERO_ATTACH
        /* Observe only the mark's shape. The matcher validates its identity,
         * publication and visible buffer. No process or present IDs leave. */
        zp_state |= 32768u | (za_valid(&g_jsr_source.ticket) ? 16384u : 0u);
#endif
        if (images) {
            if (shm.version == JITTER_SHM_EXTENDED) {
                zp_state |= 131072u;
                if (jitter_image_key(&shm, head) > 7u) zp_state |= 65536u;
            }
            unsigned full = 1;
            for (unsigned k = 0; k < JITTER_SHM_RING; ++k)
                if (!jitter_image_key(&shm, k)) full = 0;
            if (full) zp_state |= 8u;
            if (zp_commit) {
                if (prior->recorded) zp_state |= 256u;
                unsigned zp_image = jitter_image_key(&shm, head);
                if (zp_image)
                    for (unsigned k = 1; k <= JITTER_IMAGE_LIMIT; ++k) {
                        if (prior->image[k].hits >= 2) zp_proven |= 1u << k;
                        if (prior->image[k].hits >= 2 && ((k == zp_image) !=
                            (prior->image[k].buffer == g_jsr_source.buffer)))
                            zp_state |= 512u;
                    }
                if (g_jsr_source.commit_ns >= prior->committed &&
                    g_jsr_source.commit_ns - prior->committed >= 100000000ull) zp_state |= 16u;
                if (head < zp_last || head - zp_last >= JITTER_SHM_RING ||
                    shm.slots[zp_last % JITTER_SHM_RING].timestamp_ns != prior->stamp)
                    zp_state |= 32u;
                if (head > zp_last && serial > zp_commit &&
                    head - zp_last == serial - zp_commit) zp_state |= 128u;
            }
        }
    }''')
    text = edit(text, 'if (guarded) match = jsr_guarded_commit(&shm, now, &use_f);',
                '''if (guarded) {
            zp_why = 0;
            uint64_t zp_head_ns = shm.slots[shm.head_frame_idx % JITTER_SHM_RING].timestamp_ns;
            if (zp_head_ns > g_jsr_source.commit_ns) zp_state |= 1024u;
            if (!g_jsr_source.commit_ns || now < g_jsr_source.commit_ns ||
                now - g_jsr_source.commit_ns >= 100000000ull) zp_state |= 2048u;
            if (!zp_head_ns || now < zp_head_ns || now - zp_head_ns >= 100000000ull)
                zp_state |= 4096u;
            if (zp_commit && g_jsr_source.serial > zp_commit && shm.head_frame_idx >= zp_last &&
                g_jsr_source.serial - zp_commit > shm.head_frame_idx - zp_last)
                zp_state |= 8192u;
            match = jsr_guarded_commit(&shm, now, &use_f, &zp_why);
#if !defined(ZERO_ATTACH) || !ZERO_ATTACH
            if ((match == JSR_TIMED || match == JSR_BUFFER) && g_jsr_identity.resumed &&
                (zp_state & 256u) && !(zp_state & 4u)) zp_state |= 262144u;
            if (match == JSR_TIMED) {
                const unsigned key = jitter_image_key(&shm, use_f);
                if (key && !(zp_proven & (1u << key)) && g_jsr_identity.image[key].hits >= 2)
                    zp_state |= 524288u;
            }
#else
            (void)zp_proven;
#endif
            if (!zp_why) zp_why = (unsigned)match;
        }''')
    text = edit(text, '    g_async_draw = VK_NULL_HANDLE;', '''    zpanel_select(0);
#ifdef JSR_HAS_POST_MOTION
    const uint64_t zpost = g_jsr_post_sources;
#endif
    g_async_draw = VK_NULL_HANDLE;''')
    return edit(text, 'resolved:\n    g_jsr_frames_run++;', '''resolved:
    {
        const uint64_t zid = zp_begin();
        /* A delayed draw can belong to the preceding producer slot. Only
         * associate it with a still matching, active ledger entry. */
        uint64_t producer = 0;
        if (have_shm && shm_active) {
            const struct jitter_shm_slot *p = &shm.slots[draw.frame % JITTER_SHM_RING];
            if (p->frame_idx == draw.frame && p->pid == draw.phase) producer = p->timestamp_ns;
        }
        unsigned match_flags = (is_new ? 1u : 0u) | (locked ? 2u : 0u) |
            (shm_active ? 4u : 0u) | (guarded ? 8u : 0u) | (draw.locked ? 16u : 0u) |
            ((g_jsr_cfg.temporal && g_jsr_cfg.grid_str > 0.0f) ? 32u : 0u);
#ifdef JSR_HAS_POST_MOTION
        if (g_jsr_cfg.post_motion) match_flags |= 64u;
        if (g_jsr_post_sources != zpost) match_flags |= 128u;
#endif
        const unsigned route = g_jsr_cfg.grid_mode == JSR_GRID_NPU && g_jsr_cfg.npu_knots
            ? 5u : (unsigned)g_jsr_cfg.grid_mode;
        zpanel_event('S', zid, draw.source, draw.frame, producer, draw.time, draw.phase, match_flags);
        zpanel_event('R', zid, route, g_async_draw ? 2u : (gside > 0), scene_w, scene_h, cw, ch);
        if (guarded)
            zpanel_event('I', zid, zp_why, zp_state, shm.head_frame_idx, g_jsr_source.serial, zp_last, zp_commit);
    }
    g_jsr_frames_run++;''')


def timeline(text):
    text = edit(text, '''        int hit = !stopping && start < job.deadline &&
            g_vk.WaitForFences(g_dev, 1, &job.ready, VK_TRUE, job.deadline - start) == VK_SUCCESS &&
            jsr_wait_current_claimed(job.source, job.input, job.deadline, 1);''',
                '''        const int prefix = !stopping && start < job.deadline &&
            g_vk.WaitForFences(g_dev, 1, &job.ready, VK_TRUE, job.deadline - start) == VK_SUCCESS;
        const uint64_t prefix_done = jsr_now_ns();
        int hit = prefix && jsr_wait_current_claimed(job.source, job.input, job.deadline, 1);
        zp_publish('U', job.source, start, prefix_done, jsr_now_ns(), prefix, hit, 1);''')
    old = '    if (g_async_pending.publish)\n        zero_live_sr('
    return edit(text, old, '''    if (g_async_pending.publish)
        zpanel_event('A', g_async_pending.source, used, 0, 0, 0, 0, 0);
''' + old)


def grid(text):
    key = '    VkFence ready = vkp_pass_fold_now(tail, draw.locked ? jsr_same_motion : NULL);'
    text = edit(text, key, '''    const uint64_t submitting = jsr_now_ns();
''' + key + '''
    zp_publish('F', draw.source, draw.time, submitting, jsr_now_ns(), deadline, !!ready,
               g_jsr_cfg.async_source && g_async.alive);''')
    key = '    const int hit = prefix && jsr_wait_current(draw.source, wr, deadline);'
    text = edit(text, key, '    const uint64_t prefix_done = jsr_now_ns();\n' + key + '''
    zp_publish('U', draw.source, now, prefix_done, jsr_now_ns(), prefix, hit, 0);''')
    key = '        uint64_t ticket = g_npu_req_source, timestamp = g_npu_req_ns;'
    text = edit(text, key, key + '''
        const uint64_t accepted = jsr_now_ns();
        uint64_t acquiring = 0, acquired = 0, returned = 0;''')
    key = '                if (fge_dsp_begin()) {'
    text = edit(text, key, '                acquiring = jsr_now_ns();\n' + key +
                '\n                    acquired = jsr_now_ns();')
    key = '                    fge_dsp_end();'
    text = edit(text, key, key + '\n                    returned = jsr_now_ns();')
    key = '        g_current_ticket = 0;\n        g_npu_req_pending = 0;'
    return edit(text, key, '''        if (ok)
            zp_publish('H', ticket, accepted, acquiring, acquired, returned, jsr_now_ns(), exec_us);
''' + key)


def neuron(text):
    text = edit(text, '#include "framegen_neuron.h"', '#include "framegen_neuron.h"\n#include "zero_panel.h"')
    text = edit(text, 'struct Job {', '''struct Job {
    uint64_t panel = 0, queued = 0, work = 0, ready = 0, sr = 0, input = 0, done_at = 0;
    uint64_t offered = 0, requesting = 0, acquired = 0, released = 0;
    bool allowed = false;''')
    key = '    job.sr_ticket  = ticket;'
    text = edit(text, key, key + '\n    job.panel = zpanel_current();\n    job.queued = now_ns();')
    key = '        const bool early = job.fold_fence && job.sr_ticket;'
    text = edit(text, key, '        const uint64_t work = now_ns();\n' + key)
    key = '        if (job.sr_ticket) jsr_pair_complete(job.sr_ticket, fence_ok, job.period_ns);'
    text = edit(text, key, '        const uint64_t ready = now_ns();\n' + key + '\n        const uint64_t sr = now_ns();')
    key = '        if (job.input_start_ns) jsr_feedback_ready(job.input_start_ns, fence_ok ? now_ns() : 0);'
    text = edit(text, key, '        const uint64_t input_ready = now_ns();\n' + key)
    key = '            if (!job.sr_ticket && g_conf_pair.load(std::memory_order_relaxed))'
    text = edit(text, key, '            job.offered = now_ns();\n' + key)
    key = '                jsr_before_generation(job.period_ns);'
    text = edit(text, key, key + '\n            job.requesting = now_ns();')
    key = '                if (allowed) rc = zfn_generate(g_sess, &job.pair);'
    text = edit(text, key, '                job.acquired = now_ns();\n' + key + '''
                job.released = now_ns();
                job.allowed = allowed;''')
    key = '                g_jobs[idx % kFlights].done = true;'
    text = edit(text, key, '''                Job &trace = g_jobs[idx % kFlights];
                trace.work = work;
                trace.ready = ready;
                trace.sr = sr;
                trace.input = fence_ok ? input_ready : 0;
                trace.offered = job.offered;
                trace.requesting = job.requesting;
                trace.acquired = job.acquired;
                trace.released = job.released;
                trace.allowed = job.allowed;
                trace.done_at = now_ns();
''' + key)
    key = '    uint32_t gn = job.out_ngen;'
    text = edit(text, key, '''    zpanel_select(job.panel);
    zpanel_event('W', job.panel, job.queued, job.work, job.ready, job.sr, job.input, job.done_at);
    if (job.offered)
        zpanel_event('L', job.panel, job.offered, job.requesting, job.acquired, job.released,
                     job.allowed, job.period_ns);
''' + key)
    key = '    zero_replay_neuron(job.sr_ticket, job.pair.a_id, job.pair.b_id, job.pair.count, gn, job.dsp_ms);\n#endif'
    text = edit(text, key, key + '''
    zpanel_event('N', job.panel, job.sr_ticket, job.pair.a_id, job.pair.b_id,
                 job.pair.count, gn, (uint64_t)(job.dsp_ms * 1000000.0));''')
    if 'vkp_effects_real_commit(' in text:
        text = edit(text, 'struct Job {', """struct Job {
    uint32_t real_mode = 0, real_capable = 0, real_exchange = 0;""")
        key = '    job.flight_idx = flight_idx;'
        text = edit(text, key, key + """
#ifdef VKP_NEURON_REAL_SLOTS
    job.real_mode = exchange_mode;
    job.real_capable = g_real_renderable;
    job.real_exchange = exchange;
#endif""")
        key = '                 job.pair.count, gn, (uint64_t)(job.dsp_ms * 1000000.0));'
        text = edit(text, key, key + """
#ifdef VKP_NEURON_REAL_SLOTS
    zpanel_event('E', job.panel, job.real_mode, job.real_capable, job.real_exchange,
                 job.flight_idx, g_game_w, g_game_h);
#endif""")
    return text


def gpu_plan(text):
    key = '#include "framegen_zerofg.h"'
    text = edit(text, key, key + '\n#include "zero_panel.h"')
    key = '''    if (n_gen > g_ring_n) n_gen = g_ring_n;
    n_gen = take_history_refill(n_gen);'''
    text = edit(text, key, '''    if (n_gen > g_ring_n) n_gen = g_ring_n;
    struct zp_gpu *zp = kind == VKP_FG_ENGINE_ZEROFG && !g_engine_neuron ? zpanel_gpu() : NULL;
    if (zp) {
        zp->requested = n_gen;
        zp->reason = n_gen ? ZP_KEPT : ZP_EMPTY;
    }
    n_gen = take_history_refill(n_gen);
    if (zp && zp->requested && !n_gen) zp->reason = ZP_REFILL;''')
    key = '''        scene_view = vkp_effects_framegen_image_view(scene, w, h, fmt);
        if (!scene_view) {'''
    text = edit(text, key, key + '\n            if (zp) zp->reason = ZP_NO_VIEW;')
    key = '        if (count >= 1 && count - 1 <= n_gen) {'
    text = edit(text, key, key + '\n            if (zp && count - 1 < n_gen) zp->reason = ZP_PACED;')
    key = '        if (!npu && kind == VKP_FG_ENGINE_ZEROFG && !zfg_group_complete(n_gen)) {'
    return edit(text, key, key + '\n            if (zp) zp->reason = ZP_INCOMPLETE;')


def gpu_record(text):
    # The standalone replay compiles this unit without the private compositor.
    key = '#include "framegen_zerofg.h"'
    text = edit(text, key, key + '\n#ifdef DD_ZERO_PRIVATE\n#include "zero_panel.h"\n#endif')
    key = '        ++g_phases_recorded;'
    return edit(text, key, key + '''
#ifdef DD_ZERO_PRIVATE
        zpanel_record(previous.sequence, current.sequence, index, phase);
#endif''')


def gpu_submit(text):
    key = '#include "framegen_zerofg.h"'
    text = edit(text, key, key + '\n#include "zero_panel.h"')
    # Older presenters lack the native plane offer. Their B evidence
    # stays absent even when the test config requests the new route.
    if 'vkp_pass_neuron_blit(' in text:
        key = '        const int r = send_queued_pass(cmd, gpu_wait);'
        text = edit(text, key, """        const uint64_t zb = vkp_zero_output_route() == FGE_FG_NEURON ? zpanel_current() : 0;
        const uint64_t zb_start = zb ? perf_now() : 0;
""" + key + """
        if (zb) zpanel_event('B', zb, g_pass.linear, planes, n, r == 0, zb_start, perf_now());""")
    # CPU bounds around existing calls, including any queue contention.
    # Defer the one event until after the existing completion accounting.
    key = '    if (qr == VK_SUCCESS) qr = zsr_knot_submit(g_queue, &g_knot_queue, &si, g_fence);'
    text = edit(text, key, '''    struct zp_gpu *zp = zpanel_gpu();
    const uint64_t zid = zp->copying ? zp->id : 0;
    const uint64_t zp_submit = zid ? perf_now() : 0;
''' + key + '''
    const uint64_t zp_submitted = zid ? perf_now() : 0;''')
    key = '''    zfg_commit_history_update();
    VkResult fr = timed_wait(g_fence, 1000000000ULL);'''
    text = edit(text, key, '''    zfg_commit_history_update();
    const uint64_t zp_wait = zid ? perf_now() : 0;
    VkResult fr = timed_wait(g_fence, 1000000000ULL);
    const uint64_t zp_waited = zid ? perf_now() : 0;''')
    key = '''    if (post_upscale) vkp_effects_release_generated_sources();
    vkp_framegen_completed();'''
    return edit(text, key, key + '''
    if (zid) zpanel_event('V', zid, zp_submit, zp_submitted, zp_wait, zp_waited, 0, 0);''')


def surface(text):
    key = '#include "sc_layer.h"'
    text = edit(text, key, key + '\n#include "framegen_neuron.h"\n#include "zero_panel.h"')
    key = '    int (*presentFence)(ASurfaceTransactionStats *);'
    text = edit(text, key, key + '\n    int64_t (*latchTime)(ASurfaceTransactionStats *);')
    key = '    SYM(presentFence, "ASurfaceTransactionStats_getPresentFenceFd");'
    text = edit(text, key, key + '\n    SYM(latchTime, "ASurfaceTransactionStats_getLatchTime");')
    text = edit(text, 'struct complete_ctx {', '''static _Thread_local struct zpanel_tx zp_prepared;
struct complete_ctx {
    struct zpanel_tx panel;''')
    key = '    struct complete_ctx *ctx = context;'
    text = edit(text, key, key + '''
    if (ctx->panel.tx) {
        const int64_t latch = stats && api.latchTime ? api.latchTime(stats) : 0;
        const int fd = stats && api.presentFence ? api.presentFence(stats) : -1;
        zpanel_complete(ctx->panel, latch, fd);
    }''')
    key = '    ctx->sc = sc; ctx->layer = (int)(l - g_layers); ctx->prev_slot = prev_slot;'
    text = edit(text, key, key + '''
    if (ctx->layer == SC_LAYER_GAME) ctx->panel = zp_prepared;''')
    key = '    sc_layer_set_planned(planned);'
    text = edit(text, key, key + '\n    zpanel_gpu()->planned = planned > 0 ? (uint64_t)planned : 0;')
    key = '    api.setDesiredPresentTime(tx, target - period / 2);'
    text = edit(text, key, key + '''
    struct zp_gpu *zp = zpanel_gpu();
    if (game && zp_prepared.tx && zp->active && zp->id == zp_prepared.id && target > period / 2) {
        zp->target = target;
        zp->desired = target - period / 2;
    }''')
    key = '''static int show_generated(struct layer *l, const int *idx, int m, int real, const int r[8],
                          const struct droiddeck_color *color) {'''
    text = edit(text, key, '''static int zp_slot(struct layer *l, int idx, const int r[8], const struct droiddeck_color *color,
                   uint64_t panel, int phase, int m) {
    struct zp_gpu *zp = zpanel_gpu();
    zp->target = zp->desired = 0;
    zp_prepared = zpanel_prepare(panel, phase, m);
    int rc = present_slot(l, idx, r, color, 0);
    zpanel_event('D', panel, zp_prepared.tx, rc == 0, zp->target, zp->desired, 0, 0);
    zp_prepared = (struct zpanel_tx){0};
    return rc;
}

''' + key.replace('color) {', 'color, uint64_t panel) {') + '''
    struct zp_gpu *zp = zpanel_gpu();
    const int direct = zp->active && zp->id == panel && !g_showing_queued;
    zpanel_event('G', panel, m, real, g_showing_queued, g_group_cut, direct ? zp->a : 0, direct ? zp->b : 0);''')
    text = edit(text, 'if (present_slot(l, idx[k], r, color, 0) == 0) continue;',
                'if (zp_slot(l, idx[k], r, color, panel, k, m) == 0) continue;')
    text = edit(text, 'if (present_slot(l, idx[VKP_FG_MAX_GENERATIONS], r, color, 0) != 0) {',
                'if (zp_slot(l, idx[VKP_FG_MAX_GENERATIONS], r, color, panel, m, m) != 0) {')
    text = edit(text, 'static struct queued {', 'static struct queued {\n    uint64_t panel;')
    text = edit(text, '        q->m = m;', '        q->m = m;\n        q->panel = zpanel_current();')
    text = edit(text, '        q->m = use_m;', '        q->m = use_m;\n        q->panel = 0;')
    text = edit(text, 'show_generated(l, q.idx, q.m, 1, q.r, NULL)',
                'show_generated(l, q.idx, q.m, 1, q.r, NULL, q.panel)')
    text = edit(text, 'show_generated(l, idx, m, real != NULL, r, color)',
                'show_generated(l, idx, m, real != NULL, r, color, zpanel_current())')
    text = edit(text, 'show_generated(l, idx, use_m, 1, r, NULL)',
                'show_generated(l, idx, use_m, 1, r, NULL, 0)')
    key = '    if (!mapped) n = 0;'
    text = edit(text, key, '    if (!mapped && n) zpanel_gpu()->reason = ZP_UNMAPPED;\n' + key)
    key = '    if (vkp_pass_copy_generated(dst, m, real, first_fd) != 0) {'
    text = edit(text, key, '''    const int route = vkp_zero_output_route();
    struct zp_gpu *zp = zpanel_gpu();
    zp->active = route == FGE_FG_GPU && zp->id && zp->id == zpanel_current();
    if (!n) zp->a = zp->b = 0;
    zpanel_event('Q', zpanel_current(), n, m, real != NULL, route, zp->active ? zp->requested : 0,
                 zp->active ? (zp->reason ? zp->reason : ZP_NO_PLAN) : 0);
    zp->copying = zp->active;
    const int copied = vkp_pass_copy_generated(dst, m, real, first_fd);
    zp->copying = 0;
    if (copied != 0) {''')
    key = '    int n = vkp_pass_begin_generate(scene_w, scene_h, draws, n_draws, hf, &rw, &rh);'
    return edit(text, key, '    zpanel_select(0);\n' + key)


def repatch(tar, patch):
    with tar.open('rb') as f:
        require(hashlib.file_digest(f, 'sha256').hexdigest() == TARBALL, 'need original 5e3228a archive')
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        def git(*args, data=None):
            return subprocess.run(['git', '-c', 'core.autocrlf=false', *args],
                                  input=data, cwd=tmp, capture_output=True, check=True).stdout
        git('init', '-q')
        files = re.findall(r'^--- a/([^\n]+)$', patch.decode(), re.M)
        require(SC in files, 'missing presentation integration')
        with tarfile.open(tar) as archive:
            for name in files:
                item = archive.getmember(name)
                require(item.isfile() and re.fullmatch(r'app/src/main/cpp/waylandcomp/[a-zA-Z0-9_./]+', name)
                        and '..' not in Path(name).parts, 'unexpected patch path')
                path = tmp / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(archive.extractfile(item).read())
        git('add', '-f', '--', *files)
        git('apply', '-', data=patch)
        # Regenerate only the changed units. Never reformat unrelated patches.
        result = patch
        for unit, transform, marker in [('sc_layer.c', surface, b'zpanel_complete('),
                                        ('framegen_bridge.c', gpu_plan, b'ZP_INCOMPLETE'),
                                        ('framegen_zerofg.cpp', gpu_record, b'zpanel_record('),
                                        ('vk_present.c', gpu_submit, b"zpanel_event('V'")]:
            name = str(Path(SC).with_name(unit))
            require(name in files, 'missing probe unit ' + name)
            path = tmp / name
            path.write_text(transform(path.read_text()))
            before = result.index(('diff --git a/' + name + ' ').encode())
            after = result.find(b'diff --git ', before + 1)
            changed = git('diff', '--full-index', '--no-color', '--no-ext-diff', '--', name)
            require(marker in changed and git('show', ':' + name) != path.read_bytes(),
                    'unapplied instrumentation ' + name)
            result = result[:before] + changed + (result[after:] if after >= 0 else b'')
        git('apply', '--check', '--cached', '-', data=result)
        return result


def reserve_exchange(text):
    """Allocate compatible real targets from the first Neuron+ frame."""
    require('neuron_exchange' not in text, 'exchange already configured')
    anchor = '            for (key in compositorKeys) appendLine(key.id + "=" + get(key))\n'
    return edit(text, anchor, anchor +
                '            if (fg == "neuron") appendLine("neuron_exchange=ready")\n')


def instrument(root, tar, *, exchange_ready=False):
    c = root / "zerosr/compositor"
    receipt = root / "EXPORT.json"
    data = json.loads(receipt.read_text())
    require('zero-lab-review/' in (root / 'zerosr/app/native.py').read_text()
            and 'runtime.review' in (root / 'zerosr/app/lab/ZeroRuntime.kt').read_text()
            and not (c / 'zero_panel.h').exists(), 'only a fresh, isolated review carrier')
    files = data["files"]
    for name, sig in files.items():
        require(hashlib.sha256((root / name).read_bytes()).hexdigest() == sig, 'changed input ' + name)
    patch = c / 'droiddeck-5e3228a-jitter-sr.patch'
    changes = {patch: repatch(tar, patch.read_bytes()), c / 'zero_panel.h': (HERE / 'zero_panel.h').read_bytes()}
    if exchange_ready:
        settings = root / "zerosr/app/core/ZeroSettings.kt"
        require(str(settings.relative_to(root)) in files and settings.resolve() == settings.absolute(),
                "need a local, verified settings writer")
        require('"neuron_exchange"' in (c / 'framegen_neuron.cpp').read_text(),
                "this worker cannot reserve exchange targets")
        changes[settings] = reserve_exchange(settings.read_text()).encode()
    for name, transform in [('framegen_neuron.cpp', neuron), ('zero_timeline.h', timeline),
                            ('jitter_npu_grid.h', grid), ('jitter_sr_hook.h', hook)]:
        changes[c / name] = transform((c / name).read_text()).encode()
    for path, image in changes.items():
        path.write_bytes(image)
        files[str(path.relative_to(root))] = hashlib.sha256(image).hexdigest()
    data['files'] = dict(sorted(files.items()))
    receipt.write_text(json.dumps(data, indent=2, ensure_ascii=False) + '\n')
    return changes


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("root", type=Path)
    p.add_argument("archive", type=Path)
    p.add_argument("--exchange-ready", action="store_true",
                   help="provision compatible targets in private Neuron+ sessions, leave exchange off")
    a = p.parse_args()
    for f in instrument(a.root, a.archive, exchange_ready=a.exchange_ready):
        print(f.name)
