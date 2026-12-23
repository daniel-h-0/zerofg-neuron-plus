/*
 * jitter_npu_grid.h — Asynchronous Hexagon HTP ZeroSR15/ZeroSR20 spatial residual lane
 * (`grid=npu`) feeding DroidDeck's unified ow x oh R8_UNORM `g_res_img` bus.
 *
 * Strictly obeys AGENTS.md:
 *   - Explicit opt-in (`grid=npu`), ZERO silent hopping to GPU Grid15/20 if zsr_npud is absent/busy.
 *   - Lazy worker thread + zero-copy rpcmem client (`zsr_npu_proto.h`): zero Qualcomm libs in compositor.
 *   - GPU compute luma_fold.comp (~0.04 ms) packs 2x2 BT.709 luma into double-buffered HOST_VISIBLE SSBO;
 *     background thread feeds @thor_jitter_zsr_npu and publishes 1920x1080 R8 residual into ping-pong
 *     staging VkBuffer for 1-call vkCmdCopyBufferToImage (~0.08 ms) into `g_res_img`.
 */
#ifndef THOR_JITTER_NPU_GRID_H
#define THOR_JITTER_NPU_GRID_H

#include <pthread.h>
#include "luma_fold_comp.h"
#include "zsr_npu_proto.h"
#include "zsr_unfold.h"
#include "framegen_neuron.h"

struct pc_luma_fold {
    int32_t in_size[2];
};

static VkDescriptorSetLayout g_fold_dsl = VK_NULL_HANDLE;
static VkPipelineLayout g_fold_pl = VK_NULL_HANDLE;
static VkPipeline g_fold_pipe = VK_NULL_HANDLE;
static VkDescriptorSet g_fold_ds[JSR_HIST_N][2];

static VkBuffer g_npu_in_buf[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
static VkDeviceMemory g_npu_in_mem[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
static uint8_t *g_npu_in_ptr[2] = { NULL, NULL };
static int g_npu_in_armed[2] = { 0, 0 };
static int g_npu_in_wr = 0;

static VkBuffer g_npu_out_buf[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
static VkDeviceMemory g_npu_out_mem[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
static uint8_t *g_npu_out_ptr[2] = { NULL, NULL };
static int g_npu_buf_iw = 0, g_npu_buf_ih = 0, g_npu_buf_ow = 0, g_npu_buf_oh = 0;

/* Worker thread state */
static pthread_mutex_t g_npu_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_npu_cv = PTHREAD_COND_INITIALIZER;
static pthread_cond_t g_npu_done_cv = PTHREAD_COND_INITIALIZER;
static pthread_t g_npu_thr;
static int g_npu_thr_alive = 0;
static int g_npu_thr_stop = 0;

static uint8_t *g_npu_req_buf = NULL;
static size_t g_npu_req_cap = 0;
static int g_npu_req_pending = 0;
static int g_npu_req_iw = 0, g_npu_req_ih = 0, g_npu_req_ow = 0, g_npu_req_oh = 0;

static int g_npu_out_ready_idx = 0;
static int g_npu_out_valid = 0;
static int g_npu_out_iw = 0, g_npu_out_ih = 0, g_npu_out_ow = 0, g_npu_out_oh = 0;
static uint32_t g_npu_out_side = 0;
static uint32_t g_npu_last_exec_us = 0;
static uint64_t g_npu_frames_ok = 0;
static uint64_t g_npu_last_conn_ns = 0;
static uint64_t g_npu_source, g_npu_fold_ns[2];
static uint64_t g_npu_req_source, g_npu_req_ns, g_npu_out_source, g_npu_out_ns;
static uint64_t g_npu_uploaded;
static struct jsr_delay g_npu_delay;
static VkCommandBuffer g_npu_command;
static uint64_t g_npu_recorded;
static int g_npu_paired;
/* Protected by g_npu_mu. An input slot cannot be recorded again while
 * a submitted Neuron job or an HTP reader still owns it. */
static uint64_t g_npu_claimed[2];
static uint64_t g_budget_ticket;
static uint32_t g_budget_pid, g_budget_us;
static uint64_t g_npu_dsp_returned;
static int g_npu_missed[2];
static uint64_t g_npu_last_skip, g_npu_skips;
static int g_npu_req_slot = -1;
static int g_npu_in_cached[2], g_npu_in_invalidate[2];
static PFN_vkInvalidateMappedMemoryRanges g_npu_invalidate;

/* Render thread only. Advance past the entire eligibility window, even
 * for an in-flight request which may still complete after invalidation. */
static void jsr_npu_discontinuity(void) {
    g_npu_source += 3;
    g_npu_uploaded = 0;
    g_npu_in_armed[0] = g_npu_in_armed[1] = 0;
    g_npu_delay = (struct jsr_delay){0};
    g_npu_command = VK_NULL_HANDLE;
    g_npu_recorded = 0;
}

uint64_t jsr_pair_claim(VkCommandBuffer cmd, uint64_t *display) {
    if (!cmd || cmd != g_npu_command) return 0;
    g_npu_command = VK_NULL_HANDLE;
    *display = g_npu_delay.display.source;
    uint64_t ticket = g_npu_recorded;
    g_npu_recorded = 0;
    if (ticket) {
        /* Acknowledge the incoming fold, never the older display slot. The
         * producer may now submit more work even while the GPU fence is live. */
        int receipt = g_jsr_receipt.seq && g_npu_delay.pending.frame == g_jsr_receipt.frame &&
                      ticket == g_npu_delay.pending.source;
        pthread_mutex_lock(&g_npu_mu);
        g_npu_claimed[ticket & 1] = ticket;
        g_npu_missed[ticket & 1] = *display && *display != ticket && *display != g_npu_uploaded;
        if (receipt) {
            if (g_budget_pid != g_jsr_receipt.game_pid) g_budget_us = 20833;
            g_budget_pid = g_jsr_receipt.game_pid;
            g_jsr_receipt.interval_us = g_budget_us;
            g_budget_ticket = ticket;
        } else {
            g_budget_pid = 0;
            g_budget_ticket = 0;
        }
        pthread_mutex_unlock(&g_npu_mu);
        if (receipt) {
            int fd = open(JSR_SHM_DEFAULT, O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
            if (fd >= 0) {
                ssize_t n = pwrite(fd, &g_jsr_receipt, sizeof(g_jsr_receipt), sizeof(struct jitter_shm_state));
                (void)n;
                close(fd);
            }
        }
    }
    return ticket;
}

/* Called outside the Neuron queue and DSP locks. The service thread owns
 * the connection. It reads this slot directly after the input fence, then
 * returns the VTCM loan before the same job can enter zfn_generate. */
void jsr_pair_complete(uint64_t ticket, int success, uint64_t period_ns) {
    if (!ticket) return;
    const int slot = (int)(ticket & 1);
    pthread_mutex_lock(&g_npu_mu);
    if (g_npu_claimed[slot] == ticket) {
        if (success && g_budget_ticket && ticket <= g_budget_ticket && g_budget_ticket - ticket <= 1)
            g_budget_us = jsr_queue_interval(g_budget_us, jsr_now_ns() - g_npu_fold_ns[slot]);
        if (success && jsr_pair_too_late(ticket, g_npu_last_skip, g_npu_missed[slot],
                                         jsr_now_ns()-g_npu_fold_ns[slot], period_ns)) {
            g_npu_last_skip = ticket;
            ++g_npu_skips;
        } else if (success && !g_npu_thr_stop && !g_npu_req_pending) {
            g_npu_req_slot = slot;
            g_npu_req_source = ticket;
            g_npu_req_ns = g_npu_fold_ns[slot];
            g_npu_req_iw = g_npu_buf_iw; g_npu_req_ih = g_npu_buf_ih;
            g_npu_req_ow = g_npu_buf_ow; g_npu_req_oh = g_npu_buf_oh;
            g_npu_req_pending = 1;
            pthread_cond_signal(&g_npu_cv);
            while (g_npu_req_pending && g_npu_req_source == ticket && g_npu_dsp_returned != ticket && !g_npu_thr_stop)
                pthread_cond_wait(&g_npu_done_cv, &g_npu_mu);
        }
        if (g_npu_claimed[slot] == ticket) g_npu_claimed[slot] = 0;
    }
    pthread_mutex_unlock(&g_npu_mu);
}

static int jsr_npu_want_side(int iw, int ih, int ow, int oh) {
    if (iw == 1280 && ih == 720 && ow == 1920 && oh == 1080) return 3;
    if (iw == 960 && ih == 540 && ow == 1920 && oh == 1080) return 4;
    return 0;
}

static void *jsr_npu_worker_main(void *arg) {
    (void)arg;
    struct zsr_npu_client *cli = NULL;
    int cli_iw = 0, cli_ih = 0, cli_ow = 0, cli_oh = 0;
    int logged_unavail = 0;

    for (;;) {
        pthread_mutex_lock(&g_npu_mu);
        while (!g_npu_thr_stop && !g_npu_req_pending) {
            pthread_cond_wait(&g_npu_cv, &g_npu_mu);
        }
        if (g_npu_thr_stop) {
            pthread_mutex_unlock(&g_npu_mu);
            break;
        }
        int iw = g_npu_req_iw, ih = g_npu_req_ih, ow = g_npu_req_ow, oh = g_npu_req_oh;
        int out_wr = 1 - g_npu_out_ready_idx;
        uint8_t *dst_out = g_npu_out_ptr[out_wr];
        size_t in_bytes = (size_t)iw * (size_t)ih;
        size_t out_bytes = (size_t)ow * (size_t)oh;
        int slot = g_npu_req_slot;
        const uint8_t *input = slot < 0 ? g_npu_req_buf : g_npu_in_ptr[slot];
        pthread_mutex_unlock(&g_npu_mu);

        if (slot >= 0 && g_npu_in_invalidate[slot]) {
            VkMappedMemoryRange range = {.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                .memory = g_npu_in_mem[slot], .offset = 0, .size = VK_WHOLE_SIZE};
            if (g_npu_invalidate(g_dev, 1, &range) != VK_SUCCESS) input = NULL;
        }
        int held = fge_dsp_begin();
        if (!held) {
            // A profile change can leave one last ticket on the old route.
            // Retire it without calling HTP or publishing an old residual.
            pthread_mutex_lock(&g_npu_mu);
            g_npu_out_valid = 0;
            g_npu_req_pending = 0;
            pthread_cond_broadcast(&g_npu_done_cv);
            pthread_mutex_unlock(&g_npu_mu);
            continue;
        }
        /* Reconnect on geometry change or if disconnected (1s backoff) */
        if (cli && (cli_iw != iw || cli_ih != ih || cli_ow != ow || cli_oh != oh)) {
            zsr_npu_close(cli); cli = NULL;
        }
        if (!cli) {
            uint64_t now = jsr_now_ns();
            if (g_npu_last_conn_ns == 0 || (now - g_npu_last_conn_ns) >= 1000000000ull) {
                g_npu_last_conn_ns = now;
                cli = zsr_npu_adopt(zero_spawn(0, NULL), (uint32_t)iw, (uint32_t)ih, (uint32_t)ow, (uint32_t)oh);
                cli_iw = iw; cli_ih = ih; cli_ow = ow; cli_oh = oh;
                if (!cli && !logged_unavail) {
                    droiddeck_log("effects", "thor-jitter-sr: grid=npu waiting for @%s (no silent GPU hop)", ZSR_NPU_SOCKET);
                    logged_unavail = 1;
                }
            }
        }
        int ok = 0;
        uint32_t exec_us = 0, unfold_us = 0, side = 0;
        if (cli) {
            int rdy = zsr_npu_poll_ready(cli);
            if (rdy == 0) {
                /* Wait briefly on first HELLO -> READY (cached ctx loads in ~10 ms) */
                for (int w = 0; w < 20 && rdy == 0; w++) {
                    usleep(2000);
                    rdy = zsr_npu_poll_ready(cli);
                }
            }
            if (rdy < 0) {
                if (!logged_unavail) {
                    droiddeck_log("effects", "thor-jitter-sr: grid=npu daemon refused/closed err=%u (no silent GPU hop)", cli->last_err);
                    logged_unavail = 1;
                }
                zsr_npu_close(cli); cli = NULL;
            } else if (rdy == 1 && input && dst_out) {
                uint8_t *nin = zsr_npu_in_ptr(cli);
                if (nin) {
                    memcpy(nin, input, in_bytes);
                    if (zsr_npu_submit_layout(cli, slot >= 0) &&
                        zsr_npu_finish(cli, 45, &exec_us, &unfold_us)) {
                        side = cli->lay.side;
                        if (slot >= 0) {
                            /* HTP has finished with VTCM and the input. HVX can
                             * start now. Keep the output private until all rows
                             * are ready and keep this RPC buffer busy until then. */
                            fge_dsp_end();
                            held = 0;
                            pthread_mutex_lock(&g_npu_mu);
                            g_npu_dsp_returned = g_npu_req_source;
                            pthread_cond_broadcast(&g_npu_done_cv);
                            pthread_mutex_unlock(&g_npu_mu);
                        }
                        if (cli->returned_cells) {
                            const uint8_t *cells = cli->mem + cli->lay.raw_out_off;
                            if (side == 3) unfold_zsr15(cells, ih/2, iw/2, dst_out);
                            else unfold_zsr20(cells, ih/2, iw/2, dst_out);
                        } else memcpy(dst_out, zsr_npu_out_ptr(cli), out_bytes);
                        ok = 1;
                        if (logged_unavail) {
                            droiddeck_log("effects", "thor-jitter-sr: grid=npu connected to @%s (%ux%u->%ux%u side=%u, HTP=%.2fms)",
                                          ZSR_NPU_SOCKET, iw, ih, ow, oh, side, exec_us * 1e-3);
                            logged_unavail = 0;
                        }
                    } else {
                        droiddeck_log("effects", "thor-jitter-sr: grid=npu run failed err=%u; reconnecting", cli->last_err);
                        zsr_npu_close(cli); cli = NULL;
                    }
                }
            }
        }

        if (held) fge_dsp_end();
        pthread_mutex_lock(&g_npu_mu);
        if (ok && g_npu_buf_iw == iw && g_npu_buf_ih == ih && g_npu_buf_ow == ow && g_npu_buf_oh == oh) {
            g_npu_out_source = g_npu_req_source;
            g_npu_out_ns = g_npu_req_ns;
            g_npu_out_ready_idx = out_wr;
            g_npu_out_valid = 1;
            g_npu_out_iw = iw; g_npu_out_ih = ih; g_npu_out_ow = ow; g_npu_out_oh = oh;
            g_npu_out_side = side;
            g_npu_last_exec_us = exec_us;
            g_npu_frames_ok++;
        } else if (!cli) {
            g_npu_out_valid = 0;
        }
        g_npu_req_pending = 0;
        pthread_cond_broadcast(&g_npu_done_cv);
        pthread_mutex_unlock(&g_npu_mu);
    }

    if (cli) zsr_npu_close(cli);
    return NULL;
}

static void jsr_npu_stop(void) {
    if (g_npu_thr_alive) {
        pthread_mutex_lock(&g_npu_mu);
        g_npu_thr_stop = 1;
        pthread_cond_broadcast(&g_npu_cv);
        pthread_cond_broadcast(&g_npu_done_cv);
        pthread_mutex_unlock(&g_npu_mu);
        pthread_join(g_npu_thr, NULL);
        g_npu_thr_alive = 0;
    }
    pthread_mutex_lock(&g_npu_mu);
    g_npu_thr_stop = 0;
    g_npu_claimed[0] = g_npu_claimed[1] = 0;
    g_npu_req_slot = -1;
    g_npu_req_pending = 0;
    pthread_cond_broadcast(&g_npu_done_cv);
    g_npu_out_valid = 0;
    jsr_npu_discontinuity();
    free(g_npu_req_buf);
    g_npu_req_buf = NULL;
    g_npu_req_cap = 0;
    pthread_mutex_unlock(&g_npu_mu);
}

static void jsr_npu_buffers_destroy(void) {
    jsr_npu_stop();
    for (int i = 0; i < 2; i++) {
        if (g_npu_in_ptr[i] && g_npu_in_mem[i]) g_vk.UnmapMemory(g_dev, g_npu_in_mem[i]);
        if (g_npu_in_buf[i]) g_vk.DestroyBuffer(g_dev, g_npu_in_buf[i], NULL);
        if (g_npu_in_mem[i]) g_vk.FreeMemory(g_dev, g_npu_in_mem[i], NULL);
        g_npu_in_buf[i] = VK_NULL_HANDLE; g_npu_in_mem[i] = VK_NULL_HANDLE; g_npu_in_ptr[i] = NULL;

        if (g_npu_out_ptr[i] && g_npu_out_mem[i]) g_vk.UnmapMemory(g_dev, g_npu_out_mem[i]);
        if (g_npu_out_buf[i]) g_vk.DestroyBuffer(g_dev, g_npu_out_buf[i], NULL);
        if (g_npu_out_mem[i]) g_vk.FreeMemory(g_dev, g_npu_out_mem[i], NULL);
        g_npu_out_buf[i] = VK_NULL_HANDLE; g_npu_out_mem[i] = VK_NULL_HANDLE; g_npu_out_ptr[i] = NULL;
    }
    g_npu_buf_iw = g_npu_buf_ih = g_npu_buf_ow = g_npu_buf_oh = 0;
}

/* Turnip may expose host coherent memory that is write-combined. Reading
 * 900 KiB of it on a small core can take longer than the inference. Only
 * the fence-qualified path can opt into non-coherent cached memory. */
static uint8_t *jsr_readback_buffer(VkBuffer *buf, VkDeviceMemory *mem, VkDeviceSize size,
                                    VkBufferUsageFlags usage, int paired, int *is_cached, int *invalidate) {
    VkBufferCreateInfo bc = {.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size=size,
        .usage=usage, .sharingMode=VK_SHARING_MODE_EXCLUSIVE};
    if (g_vk.CreateBuffer(g_dev, &bc, NULL, buf) != VK_SUCCESS) return NULL;
    VkMemoryRequirements req;
    g_vk.GetBufferMemoryRequirements(g_dev, *buf, &req);
    const VkMemoryPropertyFlags cached = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    int idx = memtype(req.memoryTypeBits, cached | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (idx < 0 && paired && g_npu_invalidate) idx = memtype(req.memoryTypeBits, cached);
    if (idx < 0) idx = memtype(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (idx < 0) return NULL;
    VkMemoryPropertyFlags flags = g_mp.memoryTypes[idx].propertyFlags;
    if (is_cached) *is_cached = !!(flags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    if (invalidate) *invalidate = !(flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkMemoryAllocateInfo ma = {.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize=req.size, .memoryTypeIndex=(uint32_t)idx};
    if (g_vk.AllocateMemory(g_dev, &ma, NULL, mem) != VK_SUCCESS ||
        g_vk.BindBufferMemory(g_dev, *buf, *mem, 0) != VK_SUCCESS) return NULL;
    void *ptr = NULL;
    return g_vk.MapMemory(g_dev, *mem, 0, VK_WHOLE_SIZE, 0, &ptr)==VK_SUCCESS ? ptr : NULL;
}

static int jsr_npu_buffers_ensure(int iw, int ih, int ow, int oh, int paired) {
    if (g_npu_buf_iw == iw && g_npu_buf_ih == ih && g_npu_buf_ow == ow && g_npu_buf_oh == oh &&
        g_npu_in_buf[0] && g_npu_out_buf[0] && paired == g_npu_paired) return 0;
    if (g_npu_in_buf[0]) {
        vkp_queue_settle();
        if (vkp_completion_unknown()) return -1;
    }
    jsr_npu_buffers_destroy();
    g_npu_paired = paired;
    g_npu_invalidate = (PFN_vkInvalidateMappedMemoryRanges)g_vk.GetDeviceProcAddr(g_dev, "vkInvalidateMappedMemoryRanges");
    VkDeviceSize in_sz = (VkDeviceSize)iw * (VkDeviceSize)ih;
    VkDeviceSize out_sz = (VkDeviceSize)ow * (VkDeviceSize)oh;
    for (int i = 0; i < 2; i++) {
        g_npu_in_ptr[i] = jsr_readback_buffer(&g_npu_in_buf[i], &g_npu_in_mem[i], in_sz,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, paired, &g_npu_in_cached[i], &g_npu_in_invalidate[i]);
        g_npu_out_ptr[i] = (uint8_t *)host_buffer(out_sz, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &g_npu_out_buf[i], &g_npu_out_mem[i]);
        if (!g_npu_in_ptr[i] || !g_npu_out_ptr[i]) { jsr_npu_buffers_destroy(); return -1; }
        memset(g_npu_out_ptr[i], 128, (size_t)out_sz);
    }
    droiddeck_log("effects", "ZeroSR paired=%d cached=%d invalidate=%d", paired,
                  g_npu_in_cached[0], g_npu_in_invalidate[0]);
    /* Update g_fold_ds[head][slot] */
    for (int head = 0; head < JSR_HIST_N; head++) {
        for (int s = 0; s < 2; s++) {
            VkDescriptorImageInfo ii = {.sampler = g_sampler, .imageView = g_jsr_hist[head].view, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkDescriptorBufferInfo bi = {.buffer = g_npu_in_buf[s], .offset = 0, .range = in_sz};
            VkWriteDescriptorSet wr[2] = {
                {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_fold_ds[head][s], .dstBinding = 0,
                 .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ii},
                {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_fold_ds[head][s], .dstBinding = 1,
                 .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi}
            };
            g_vk.UpdateDescriptorSets(g_dev, 2, wr, 0, NULL);
        }
    }
    g_npu_buf_iw = iw; g_npu_buf_ih = ih; g_npu_buf_ow = ow; g_npu_buf_oh = oh;
    return 0;
}

static int jsr_npu_step(VkCommandBuffer cmd, int head, int iw, int ih, int ow, int oh, int is_new, int npu_sync,
                        struct jsr_sample *draw) {
    if (g_npu_command) jsr_npu_discontinuity(); /* preceding pass was never queued */
    int want_side = jsr_npu_want_side(iw, ih, ow, oh);
    int paired = fge_neuron_conf_mode() == FGE_FG_NEURON;
    if (!want_side || !g_fold_pipe || (paired && !vkp_pass_can_queue())) {
        jsr_npu_discontinuity();
        return 0;
    }
    if (jsr_npu_buffers_ensure(iw, ih, ow, oh, paired) != 0) return 0;

    if (!g_npu_thr_alive) {
        g_npu_thr_stop = 0;
        if (pthread_create(&g_npu_thr, NULL, jsr_npu_worker_main, NULL) == 0) g_npu_thr_alive = 1;
        else return 0;
    }

    if (is_new) {
        /* Standalone SR has no Neuron input fence. */
        if (!paired) vkp_queue_settle();
        if (vkp_completion_unknown()) return 0;
        ++g_npu_source;
        int wr = paired ? (int)(g_npu_source & 1) : g_npu_in_wr;
        int prev = 1 - wr;
        if (paired) {
            draw->time = jsr_now_ns();
            draw->source = g_npu_source;
            jsr_delay_push(&g_npu_delay, *draw);
            pthread_mutex_lock(&g_npu_mu);
            int busy = g_npu_claimed[wr] != 0;
            pthread_mutex_unlock(&g_npu_mu);
            if (busy) goto select_output;
            g_npu_recorded = g_npu_source;
        }

        /* Submit the previous completed GPU fold. */
        if (!paired && g_npu_in_armed[prev] && g_npu_in_ptr[prev]) {
            size_t in_bytes = (size_t)iw * (size_t)ih;
            pthread_mutex_lock(&g_npu_mu);
            if (!g_npu_req_pending) {
                if (g_npu_req_cap < in_bytes) {
                    uint8_t *nb = (uint8_t *)realloc(g_npu_req_buf, in_bytes);
                    if (nb) { g_npu_req_buf = nb; g_npu_req_cap = in_bytes; }
                }
                if (g_npu_req_buf && g_npu_req_cap >= in_bytes) {
                    memcpy(g_npu_req_buf, g_npu_in_ptr[prev], in_bytes);
                    g_npu_req_source = g_npu_source - 1;
                    g_npu_req_ns = g_npu_fold_ns[prev];
                    g_npu_req_iw = iw; g_npu_req_ih = ih; g_npu_req_ow = ow; g_npu_req_oh = oh;
                    g_npu_req_pending = 1;
                    pthread_cond_signal(&g_npu_cv);
                }
            }
            if (npu_sync && g_npu_req_pending) {
                struct timespec ts;
                clock_gettime(CLOCK_REALTIME, &ts);
                ts.tv_nsec += 12000000l; /* 12 ms cap */
                if (ts.tv_nsec >= 1000000000l) { ts.tv_sec++; ts.tv_nsec -= 1000000000l; }
                while (g_npu_req_pending) {
                    if (pthread_cond_timedwait(&g_npu_done_cv, &g_npu_mu, &ts) != 0) break;
                }
            }
            pthread_mutex_unlock(&g_npu_mu);
        }

        /* Record tiny 0.04 ms compute luma fold for the current frame into slot `wr` */
        struct pc_luma_fold pcf = {{iw, ih}};
        g_vk.CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_fold_pipe);
        g_vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_fold_pl, 0, 1, &g_fold_ds[head][wr], 0, NULL);
        g_vk.CmdPushConstants(cmd, g_fold_pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pcf), &pcf);
        uint32_t gx = (uint32_t)((iw / 2 + 7) / 8);
        uint32_t gy = (uint32_t)((ih / 2 + 7) / 8);
        g_vk_cmd_dispatch(cmd, gx, gy, 1);
        VkMemoryBarrier host = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
        g_vk.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                                0, 1, &host, 0, NULL, 0, NULL);
        g_npu_fold_ns[wr] = paired ? draw->time : jsr_now_ns();
        g_npu_in_armed[wr] = !paired;
        g_npu_in_wr = prev;
    }

select_output:
    if (paired) {
        g_npu_command = cmd;
        if (g_npu_delay.display.source) *draw = g_npu_delay.display;
    }
    int ready_idx = -1, valid_side = 0;
    uint64_t source = 0;
    pthread_mutex_lock(&g_npu_mu);
    if (g_npu_out_valid && g_npu_out_iw == iw && g_npu_out_ih == ih &&
        (paired ? jsr_pair_valid(*draw, g_npu_out_source, jsr_now_ns(), g_npu_out_ns)
                : jsr_residual_valid(g_npu_source, g_npu_out_source, jsr_now_ns(), g_npu_out_ns)) &&
        g_npu_out_ow == ow && g_npu_out_oh == oh && g_npu_out_side == (uint32_t)want_side) {
        source = g_npu_out_source;
        ready_idx = g_npu_out_ready_idx;
        valid_side = (int)g_npu_out_side;
    }
    pthread_mutex_unlock(&g_npu_mu);

    if (ready_idx < 0 || !g_npu_out_buf[ready_idx]) return 0;
    if (g_res_img.initialized && g_npu_uploaded == source) return valid_side;
    g_npu_uploaded = source;

    /* Copy 1920x1080 R8_UNORM NPU residual (~0.08 ms) into unified g_res_img */
    barrier(cmd, g_res_img.img,
            g_res_img.initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            g_res_img.initialized ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            g_res_img.initialized ? VK_ACCESS_SHADER_READ_BIT : 0,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkBufferImageCopy cp = {
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageExtent = {(uint32_t)ow, (uint32_t)oh, 1}
    };
    g_vk.CmdCopyBufferToImage(cmd, g_npu_out_buf[ready_idx], g_res_img.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
    barrier(cmd, g_res_img.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    g_res_img.initialized = 1;
    return valid_side;
}

#endif
