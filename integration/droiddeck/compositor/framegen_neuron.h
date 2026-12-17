/*
 * framegen_neuron.h — Async queued ZeroFG Neuron+ (Hexagon v73 HVX) frame-generation
 * backend for DroidDeck (commit c83d4bc).
 *
 * Strictly zero FastRPC / Qualcomm library dependencies inside libdroiddeckwayland.so:
 * communicates with root-owned neuron_npud -> Astra owner720/owner1080 over an abstract
 * AF_UNIX SOCK_SEQPACKET channel using Astra's inline.h C ABI, importing the 9 shared
 * linear RGBA8 AHardwareBuffers into Turnip Vulkan via VK_EXT_external_memory_dma_buf +
 * VK_EXT_image_drm_format_modifier (DRM_FORMAT_MOD_LINEAR).
 *
 * Policy invariant (AGENTS.md): when fg=neuron is active, ZeroFG NEVER falls back to GPU.
 * Any frame the NPU cannot answer for passes through as a real frame only (0 generated).
 */
#ifndef FRAMEGEN_NEURON_H
#define FRAMEGEN_NEURON_H

#include <stdint.h>
#ifndef VK_USE_PLATFORM_ANDROID_KHR
#define VK_USE_PLATFORM_ANDROID_KHR
#endif
#include <vulkan/vulkan.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    FGE_FG_UI     = 0,  /* Follow DroidDeck UI (100% stock behavior) */
    FGE_FG_OFF    = 1,  /* Force Frame Generation OFF via compositor.conf */
    FGE_FG_GPU    = 2,  /* Route ZeroFG to GPU ReallyZero (optional fg_force_mult) */
    FGE_FG_NEURON = 3,  /* Route ZeroFG to Hexagon v73 Neuron+ (NO GPU fallback) */
};

void fge_neuron_poll_conf(void);
int  fge_neuron_conf_mode(void);
int  fge_neuron_force_mult(void);
/* SR worker only. Zero means FG owns VTCM until session close. Call end
 * only on success. Never hold across a Vulkan wait or a queue lock. */
__attribute__((visibility("hidden"))) int fge_dsp_begin(void);
__attribute__((visibility("hidden"))) void fge_dsp_end(void);
/* A claim is issued only after a successful pass submission. The worker
 * consumes it once, after waiting the very same input fence. */
__attribute__((visibility("hidden"))) uint64_t jsr_pair_claim(VkCommandBuffer cmd, uint64_t *display);
__attribute__((visibility("hidden"))) void jsr_pair_complete(uint64_t ticket, int success, uint64_t period_ns);

void fge_neuron_device_ready(PFN_vkGetInstanceProcAddr gipa, VkInstance inst,
                             VkPhysicalDevice pd, VkDevice dev, VkQueue queue, uint32_t qfam);
void fge_neuron_device_lost(void);
int  fge_neuron_caps_ok(void);
const char *fge_neuron_caps_reason(void);
int  fge_neuron_format_ok(VkFormat fmt);

int  fge_neuron_start(void);
void fge_neuron_stop(void);
int  fge_neuron_active(void);
int  fge_neuron_unavailable(void);
void fge_neuron_configure(uint32_t multiplier, float refresh_hz);
int  fge_neuron_prepare(uint32_t w, uint32_t h, VkFormat fmt);
uint32_t fge_neuron_plan(uint32_t capacity, uint64_t source_frames);
const char *fge_neuron_build_info(void);

int  fge_neuron_queues(void);
uint32_t fge_neuron_frame(VkCommandBuffer cmd, VkImage source, uint32_t planned,
                          const VkImage *images, const VkImageView *views,
                          uint32_t capacity, uint32_t serial);
int  fge_neuron_queue_ready(int make_room);
int  fge_neuron_queue_peek(int make_room, uint32_t *w, uint32_t *h, uint32_t *ngen);
uint32_t fge_neuron_queue_out(VkCommandBuffer cmd, const VkImage *images,
                              const VkImageView *views, uint32_t capacity,
                              VkImage *real, uint32_t *w, uint32_t *h);
void fge_neuron_queue_drop(void);
int  fge_neuron_answer_fd(void);

#ifdef __cplusplus
}
#endif
#endif
