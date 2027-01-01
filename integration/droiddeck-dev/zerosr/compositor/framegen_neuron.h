/*
 * framegen_neuron.h — Async queued ZeroFG Neuron+ (Hexagon HVX) frame-generation
 * backend for DroidDeck.
 *
 * Strictly zero FastRPC / Qualcomm library dependencies inside libdroiddeckwayland.so:
 * communicates with a private child or standalone daemon over an
 * AF_UNIX SOCK_SEQPACKET channel using Astra's inline.h C ABI, importing the 9 shared
 * linear RGBA8 AHardwareBuffers via VK_EXT_external_memory_dma_buf +
 * VK_EXT_image_drm_format_modifier (DRM_FORMAT_MOD_LINEAR) where the driver has
 * them (Turnip), and as Android images where it does not (Qualcomm's own driver).
 * neuron_ahb.h probes for the second and checks how each session's planes are stored.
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
#ifdef DD_ZERO_PRIVATE
#include "zero_metrics.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

enum {
    FGE_FG_UI     = 0,  /* Follow DroidDeck UI (100% stock behavior) */
    FGE_FG_OFF    = 1,  /* Force Frame Generation OFF via compositor.conf */
    FGE_FG_GPU    = 2,  /* Route ZeroFG to GPU ReallyZero (optional fg_force_mult) */
    FGE_FG_NEURON = 3,  /* Route ZeroFG to Hexagon Neuron+ (NO GPU fallback) */
};

void fge_neuron_poll_conf(void);
int  fge_neuron_conf_mode(void);
int  fge_neuron_force_mult(void);
/* SR worker only. Zero means FG owns VTCM until session close. Call end
 * only on success. Never hold across a Vulkan wait or a queue lock. */
__attribute__((visibility("hidden"))) int fge_dsp_begin(void);
/* If a submitted HTP request has no confirmed response, transfer the live
 * descriptor to this function before calling fge_dsp_end. */
__attribute__((visibility("hidden"))) void fge_dsp_retire(int fd);
__attribute__((visibility("hidden"))) void fge_dsp_end(void);
/* The presenter can record the remaining work in a second command buffer.
 * A split submission returns a fold fence and the original full input fence.
 * Only a successfully submitted pair of buffers can produce a fold fence. */
__attribute__((visibility("hidden"))) VkCommandBuffer vkp_pass_fold(VkCommandBuffer cmd);
/* The presenter owns both command buffers and all submissions. */
__attribute__((visibility("hidden"))) VkFence vkp_pass_fold_now(
    VkCommandBuffer tail, void (*motion)(VkCommandBuffer));
/* Reserve an idle host-source destination on this flight. Refusal leaves
 * both the pass and the caller's completion serial untouched. */
__attribute__((visibility("hidden"))) int vkp_pass_wait_source(
    VkCommandBuffer tail, VkSemaphore semaphore, uint64_t value, uint64_t *reader);
__attribute__((visibility("hidden"))) VkResult vkp_effects_source_drain(void);
__attribute__((visibility("hidden"))) VkFence vkp_pass_queue_neuron(VkFence *fold);
/* Submit thread and worker respectively. No extra fence or wait. */
__attribute__((visibility("hidden"))) int jsr_feedback_arm(VkCommandBuffer cmd);
__attribute__((visibility("hidden"))) void jsr_feedback_ready(uint64_t start_ns, uint64_t ready_ns);
/* A claim is issued only after successful submission. Consume it exactly
 * once, after the fence covering the submitted input's luma fold. */
__attribute__((visibility("hidden"))) uint64_t jsr_pair_claim(VkCommandBuffer cmd, uint64_t *display);
__attribute__((visibility("hidden"))) void jsr_pair_complete(uint64_t ticket, int success, uint64_t period_ns);
/* The generation worker may yield before taking the DSP lock. No queue
 * or DSP lock may be held while waiting for the SR thread. */
__attribute__((visibility("hidden"))) void jsr_before_generation(uint64_t period_ns);

void fge_neuron_device_ready(PFN_vkGetInstanceProcAddr gipa, VkInstance inst,
                             VkPhysicalDevice pd, VkDevice dev, VkQueue queue, uint32_t qfam);
void fge_neuron_device_lost(void);
int  fge_neuron_caps_ok(void);
const char *fge_neuron_caps_reason(void);
int  fge_neuron_format_ok(VkFormat fmt);

int  fge_neuron_start(void);
void fge_neuron_stop(void);
int  fge_neuron_active(void);
/* Session telemetry. Prepare may succeed while the transport is still
 * opening. Only a completed generation request counts as a job. */
enum {
    FGE_NEURON_STOPPED = 0,
    FGE_NEURON_READY = 1,
    FGE_NEURON_OPENING = 2,
    FGE_NEURON_UNAVAILABLE = 3,
    FGE_NEURON_UNSUPPORTED = 4
};
int  fge_neuron_session_state(void);
/* Does this geometry have an eligible Neuron+ canvas? Does not open a
 * session or predict worker readiness. Call on the presenter thread. */
int  fge_neuron_accepts_size(uint32_t width, uint32_t height);
/* Presenter only. Skip a paired fold until HVX can claim its exact ticket. */
int  fge_neuron_can_pair(void);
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
uint32_t fge_neuron_queue_out(VkCommandBuffer cmd, const VkImage *images,
                              const VkImageView *views, uint32_t capacity,
                              VkImage *real, uint32_t *w, uint32_t *h);
void fge_neuron_queue_drop(void);
int  fge_neuron_answer_fd(void);

#ifdef __cplusplus
}
#endif
#endif
