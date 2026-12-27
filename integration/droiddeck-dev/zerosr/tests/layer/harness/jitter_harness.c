/*
 * jitter_harness.c — Zero-cooperation multi-pass 3D Vulkan stress renderer for VK_LAYER_THOR_jitter_trial.
 *
 * Renders a normal, unjittered 5-pass 3D game frame graph with ZERO jitter code of its own:
 *   Pass 1: 1024x1024 depth-only directional shadow map (orthographic)
 *   Pass 2: WxH depth prepass (opaque 3D geometry)
 *   Pass 3: WxH HDR G-buffer pass (RGBA16F albedo + RGBA16F normal + D32 depth, depthCompare=EQUAL for opaque,
 *           LEQUAL for alpha-cutout, plus same-pass 2D HUD with depthTest=OFF and a Z-sorted 2D HUD with depthTest=ON)
 *   Pass 4: WxH fullscreen deferred lighting + shadow lookup (3-vertex triangle w=1.0, reconstructs world pos from depth)
 *   Pass 5: WxH LDR separate-pass 2D HUD (RGBA8_UNORM, no depth, crisp 1px crosshair/bars/ticks)
 *
 * Supports:
 *   --gpu <idx>          physical device index in the order vkEnumeratePhysicalDevices gives
 *   --width <W> --height <H>
 *   --frames <N>         number of frames to render and write to <out.rgba>
 *   --scene <name>       still | pan_slow | turn_fast | pan_stop | menu2d | ortho3d
 *   --flip-y             use DXVK/vkd3d-proton negative-height viewport (y=H, height=-H)
 *   --secondary          record Pass 3 draws in a secondary command buffer (DXVK tiler mode)
 *   --static-vp          use static VkViewport in pipeline state
 *   --viewport-count     use dynamic viewport and scissor counts (Vulkan 1.3)
 *   --reuse-vp           keep dynamic viewport state from the depth pass through the HUD
 *   --submit2            submit through vkQueueSubmit2 (Vulkan 1.3)
 *   --dynamic            dynamic rendering for the HDR G-buffer (Vulkan 1.3)
 *   --ldr                light the scene in RGBA8 instead of RGBA16F
 *   --dxvk-features      declare the device features the way DXVK does (Vulkan 1.3)
 *   --ssaa <N>           render at N*W x N*H and box-downsample to WxH in linear/sRGB for ground truth (1 or 2 or 4)
 *   --out <path.rgba>    output tightly-packed RGBA8 frame stream (ZeroSR input.rgba format)
 */
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include <vulkan/vulkan.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

static const uint32_t spv_geom_vert[]     = {
#include "geom.vert.inc"
};
static const uint32_t spv_geom_frag[]     = {
#include "geom.frag.inc"
};
static const uint32_t spv_deferred_vert[] = {
#include "deferred.vert.inc"
};
static const uint32_t spv_deferred_frag[] = {
#include "deferred.frag.inc"
};
static const uint32_t spv_hud_vert[]      = {
#include "hud.vert.inc"
};
static const uint32_t spv_hud_frag[]      = {
#include "hud.frag.inc"
};
static const uint32_t spv_hud_ldr_frag[]  = {
#include "hud_ldr.frag.inc"
};

#define VK_CHECK(x) do { VkResult _r = (x); if (_r != VK_SUCCESS) { fprintf(stderr, "VK FAIL %d at line %d: %s\n", (int)_r, __LINE__, #x); exit(1); } } while (0)

/* Dynamic Vulkan loader (avoids needing vulkan-1.lib; supports Linux/Android via dlopen) */
#if defined(JITTER_TEST_CHAIN)
PFN_vkGetInstanceProcAddr jitter_test_chain(void);
#elif defined(_WIN32)
static HMODULE g_vklib;
#else
static void *g_vklib;
#endif
static PFN_vkGetInstanceProcAddr p_vkGetInstanceProcAddr;
#define DECL_G(fn) static PFN_##fn p_##fn
DECL_G(vkCreateInstance);
DECL_G(vkDestroyInstance);
DECL_G(vkEnumeratePhysicalDevices);
DECL_G(vkGetPhysicalDeviceProperties);
DECL_G(vkGetPhysicalDeviceFeatures2);
DECL_G(vkEnumerateDeviceExtensionProperties);
DECL_G(vkGetPhysicalDeviceMemoryProperties);
DECL_G(vkGetPhysicalDeviceQueueFamilyProperties);
DECL_G(vkCreateDevice);
DECL_G(vkGetDeviceProcAddr);
DECL_G(vkDestroyDevice);
DECL_G(vkGetDeviceQueue);
DECL_G(vkCreateCommandPool);
DECL_G(vkDestroyCommandPool);
DECL_G(vkAllocateCommandBuffers);
DECL_G(vkResetCommandBuffer);
DECL_G(vkBeginCommandBuffer);
DECL_G(vkEndCommandBuffer);
DECL_G(vkQueueSubmit);
DECL_G(vkQueueSubmit2);
DECL_G(vkQueueWaitIdle);
DECL_G(vkCreateBuffer);
DECL_G(vkDestroyBuffer);
DECL_G(vkGetBufferMemoryRequirements);
DECL_G(vkCreateImage);
DECL_G(vkDestroyImage);
DECL_G(vkGetImageMemoryRequirements);
DECL_G(vkAllocateMemory);
DECL_G(vkFreeMemory);
DECL_G(vkBindBufferMemory);
DECL_G(vkBindImageMemory);
DECL_G(vkMapMemory);
DECL_G(vkUnmapMemory);
DECL_G(vkCreateImageView);
DECL_G(vkDestroyImageView);
DECL_G(vkCreateSampler);
DECL_G(vkDestroySampler);
DECL_G(vkCreateRenderPass);
DECL_G(vkDestroyRenderPass);
DECL_G(vkCreateFramebuffer);
DECL_G(vkDestroyFramebuffer);
DECL_G(vkCreateDescriptorSetLayout);
DECL_G(vkDestroyDescriptorSetLayout);
DECL_G(vkCreateDescriptorPool);
DECL_G(vkDestroyDescriptorPool);
DECL_G(vkAllocateDescriptorSets);
DECL_G(vkUpdateDescriptorSets);
DECL_G(vkCreatePipelineLayout);
DECL_G(vkDestroyPipelineLayout);
DECL_G(vkCreateShaderModule);
DECL_G(vkDestroyShaderModule);
DECL_G(vkCreateGraphicsPipelines);
DECL_G(vkDestroyPipeline);
DECL_G(vkCmdBeginRenderPass);
DECL_G(vkCmdEndRenderPass);
DECL_G(vkCmdBeginRendering);
DECL_G(vkCmdEndRendering);
DECL_G(vkCmdExecuteCommands);
DECL_G(vkCmdBindPipeline);
DECL_G(vkCmdBindDescriptorSets);
DECL_G(vkCmdBindVertexBuffers);
DECL_G(vkCmdPushConstants);
DECL_G(vkCmdSetViewport);
DECL_G(vkCmdSetScissor);
DECL_G(vkCmdSetViewportWithCount);
DECL_G(vkCmdSetScissorWithCount);
DECL_G(vkCmdDraw);
DECL_G(vkCmdPipelineBarrier);
DECL_G(vkCmdCopyBufferToImage);
DECL_G(vkCmdCopyImageToBuffer);
DECL_G(vkCreateQueryPool);
DECL_G(vkDestroyQueryPool);
DECL_G(vkCmdResetQueryPool);
DECL_G(vkCmdWriteTimestamp);
DECL_G(vkGetQueryPoolResults);

static void load_global_vk(void) {
#if defined(JITTER_TEST_CHAIN)
    p_vkGetInstanceProcAddr = jitter_test_chain();
#elif defined(_WIN32)
    g_vklib = LoadLibraryA("vulkan-1.dll");
    if (!g_vklib) { fprintf(stderr, "cannot load vulkan-1.dll\n"); exit(1); }
    p_vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)GetProcAddress(g_vklib, "vkGetInstanceProcAddr");
#else
    const char *lib = getenv("JITTER_HARNESS_VK_LIB");
    if (!lib || !*lib) lib = "libvulkan.so.1";
    g_vklib = dlopen(lib, RTLD_NOW | RTLD_LOCAL);
    if (!g_vklib) g_vklib = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!g_vklib) { fprintf(stderr, "cannot load %s: %s\n", lib, dlerror()); exit(1); }
    p_vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)dlsym(g_vklib, "vkGetInstanceProcAddr");
#endif
    if (!p_vkGetInstanceProcAddr) { fprintf(stderr, "missing vkGetInstanceProcAddr\n"); exit(1); }
    p_vkCreateInstance = (PFN_vkCreateInstance)p_vkGetInstanceProcAddr(VK_NULL_HANDLE, "vkCreateInstance");
}
static void load_inst_vk(VkInstance inst) {
#define L_I(fn) p_##fn = (PFN_##fn)p_vkGetInstanceProcAddr(inst, #fn)
    L_I(vkDestroyInstance); L_I(vkEnumeratePhysicalDevices); L_I(vkGetPhysicalDeviceProperties);
    L_I(vkGetPhysicalDeviceMemoryProperties); L_I(vkGetPhysicalDeviceQueueFamilyProperties);
    L_I(vkGetPhysicalDeviceFeatures2); L_I(vkEnumerateDeviceExtensionProperties);
    L_I(vkCreateDevice); L_I(vkGetDeviceProcAddr);
#undef L_I
}
static void load_dev_vk(VkDevice dev) {
#define L_D(fn) p_##fn = (PFN_##fn)p_vkGetDeviceProcAddr(dev, #fn)
    L_D(vkDestroyDevice); L_D(vkGetDeviceQueue); L_D(vkCreateCommandPool); L_D(vkDestroyCommandPool);
    L_D(vkAllocateCommandBuffers); L_D(vkResetCommandBuffer);
    L_D(vkBeginCommandBuffer); L_D(vkEndCommandBuffer); L_D(vkQueueSubmit); L_D(vkQueueWaitIdle);
    L_D(vkCreateBuffer); L_D(vkDestroyBuffer); L_D(vkGetBufferMemoryRequirements);
    L_D(vkCreateImage); L_D(vkDestroyImage); L_D(vkGetImageMemoryRequirements);
    L_D(vkAllocateMemory); L_D(vkFreeMemory); L_D(vkBindBufferMemory); L_D(vkBindImageMemory);
    L_D(vkMapMemory); L_D(vkUnmapMemory); L_D(vkCreateImageView); L_D(vkDestroyImageView);
    L_D(vkCreateSampler); L_D(vkDestroySampler); L_D(vkCreateRenderPass); L_D(vkDestroyRenderPass);
    L_D(vkCreateFramebuffer); L_D(vkDestroyFramebuffer); L_D(vkCreateDescriptorSetLayout);
    L_D(vkDestroyDescriptorSetLayout); L_D(vkCreateDescriptorPool); L_D(vkDestroyDescriptorPool);
    L_D(vkAllocateDescriptorSets); L_D(vkUpdateDescriptorSets); L_D(vkCreatePipelineLayout);
    L_D(vkDestroyPipelineLayout); L_D(vkCreateShaderModule); L_D(vkDestroyShaderModule);
    L_D(vkCreateGraphicsPipelines); L_D(vkDestroyPipeline); L_D(vkCmdBeginRenderPass);
    L_D(vkCmdEndRenderPass); L_D(vkCmdExecuteCommands); L_D(vkCmdBindPipeline);
    L_D(vkCmdBeginRendering); L_D(vkCmdEndRendering);
    L_D(vkCmdBindDescriptorSets); L_D(vkCmdBindVertexBuffers); L_D(vkCmdPushConstants);
    L_D(vkCmdSetViewport); L_D(vkCmdSetScissor); L_D(vkCmdDraw); L_D(vkCmdPipelineBarrier);
    L_D(vkCmdSetViewportWithCount); L_D(vkCmdSetScissorWithCount); L_D(vkQueueSubmit2);
    L_D(vkCmdCopyBufferToImage); L_D(vkCmdCopyImageToBuffer);
    L_D(vkCreateQueryPool); L_D(vkDestroyQueryPool); L_D(vkCmdResetQueryPool);
    L_D(vkCmdWriteTimestamp); L_D(vkGetQueryPoolResults);
#undef L_D
}

/* ---------------------------------------------------------------- minimal 3D math (column-major) */

typedef struct { float m[16]; } mat4;
typedef struct { float x, y, z; } v3;

static v3 v3_sub(v3 a, v3 b) { return (v3){ a.x - b.x, a.y - b.y, a.z - b.z }; }
static v3 v3_cross(v3 a, v3 b) { return (v3){ a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x }; }
static float v3_dot(v3 a, v3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
static v3 v3_norm(v3 a) { float l = sqrtf(v3_dot(a, a)); return l > 1e-8f ? (v3){ a.x/l, a.y/l, a.z/l } : (v3){ 0, 1, 0 }; }

static mat4 m4_mul(mat4 a, mat4 b) {
    mat4 r;
    for (int c = 0; c < 4; c++)
        for (int row = 0; row < 4; row++) {
            float s = 0;
            for (int k = 0; k < 4; k++) s += a.m[k*4 + row] * b.m[c*4 + k];
            r.m[c*4 + row] = s;
        }
    return r;
}

static mat4 m4_lookat(v3 eye, v3 at, v3 up) {
    v3 f = v3_norm(v3_sub(at, eye));
    v3 s = v3_norm(v3_cross(f, up));
    v3 u = v3_cross(s, f);
    mat4 r = {0};
    r.m[0] = s.x;  r.m[4] = s.y;  r.m[8]  = s.z;  r.m[12] = -v3_dot(s, eye);
    r.m[1] = u.x;  r.m[5] = u.y;  r.m[9]  = u.z;  r.m[13] = -v3_dot(u, eye);
    r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z; r.m[14] =  v3_dot(f, eye);
    r.m[15] = 1.0f;
    return r;
}

/* Vulkan perspective [0, 1] depth; flip_y=0 uses y-down Vulkan clip, flip_y=1 uses y-up DXVK clip (paired with height=-H) */
static mat4 m4_persp(float fovy_deg, float aspect, float zn, float zf, int flip_y) {
    float f = 1.0f / tanf(fovy_deg * 0.5f * 3.1415926535f / 180.0f);
    mat4 r = {0};
    r.m[0] = f / aspect;
    r.m[5] = flip_y ? f : -f;
    r.m[10] = zf / (zn - zf);
    r.m[11] = -1.0f;
    r.m[14] = (zf * zn) / (zn - zf);
    return r;
}

static mat4 m4_ortho(float l, float r_, float b, float t, float zn, float zf, int flip_y) {
    mat4 r = {0};
    r.m[0] = 2.0f / (r_ - l);
    r.m[5] = flip_y ? (2.0f / (t - b)) : (-2.0f / (t - b));
    r.m[10] = 1.0f / (zn - zf);
    r.m[12] = -(r_ + l) / (r_ - l);
    r.m[13] = flip_y ? (-(t + b) / (t - b)) : ((t + b) / (t - b));
    r.m[14] = zn / (zn - zf);
    r.m[15] = 1.0f;
    return r;
}

/* Gauss-Jordan 4x4 inverse */
static mat4 m4_inv(mat4 a) {
    double M[4][8];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) {
            M[r][c] = a.m[c*4 + r];
            M[r][4 + c] = (r == c) ? 1.0 : 0.0;
        }
    for (int i = 0; i < 4; i++) {
        int piv = i;
        for (int r = i + 1; r < 4; r++) if (fabs(M[r][i]) > fabs(M[piv][i])) piv = r;
        if (piv != i) for (int c = 0; c < 8; c++) { double t = M[i][c]; M[i][c] = M[piv][c]; M[piv][c] = t; }
        double d = M[i][i];
        if (fabs(d) < 1e-12) d = 1.0;
        for (int c = 0; c < 8; c++) M[i][c] /= d;
        for (int r = 0; r < 4; r++) if (r != i) {
            double f = M[r][i];
            for (int c = 0; c < 8; c++) M[r][c] -= f * M[i][c];
        }
    }
    mat4 res;
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) res.m[c*4 + r] = (float)M[r][4 + c];
    return res;
}

/* ---------------------------------------------------------------- scene geometry builder */

typedef struct { float px, py, pz, nx, ny, nz, u, v, r, g, b, a; } Vtx3D;
typedef struct { float x, y, r, g, b, a; } Vtx2D;

struct mesh {
    Vtx3D *v; uint32_t n, cap;
};
static void mesh_push(struct mesh *m, Vtx3D x) {
    if (m->n >= m->cap) { m->cap = m->cap ? m->cap * 2 : 1024; m->v = (Vtx3D *)realloc(m->v, m->cap * sizeof(Vtx3D)); }
    m->v[m->n++] = x;
}
static void mesh_quad(struct mesh *m, v3 p0, v3 p1, v3 p2, v3 p3, v3 nrm, float r, float g, float b, float a) {
    Vtx3D a0 = { p0.x,p0.y,p0.z, nrm.x,nrm.y,nrm.z, 0,0, r,g,b,a };
    Vtx3D a1 = { p1.x,p1.y,p1.z, nrm.x,nrm.y,nrm.z, 1,0, r,g,b,a };
    Vtx3D a2 = { p2.x,p2.y,p2.z, nrm.x,nrm.y,nrm.z, 1,1, r,g,b,a };
    Vtx3D a3 = { p3.x,p3.y,p3.z, nrm.x,nrm.y,nrm.z, 0,1, r,g,b,a };
    mesh_push(m, a0); mesh_push(m, a1); mesh_push(m, a2);
    mesh_push(m, a0); mesh_push(m, a2); mesh_push(m, a3);
}
static void mesh_wire(struct mesh *m, v3 a, v3 b, float width, float r, float g, float bl) {
    v3 d = v3_norm(v3_sub(b, a));
    v3 perp = v3_norm(v3_cross(d, (v3){ 0, 0, 1 }));
    float hw = width * 0.5f;
    v3 p0 = { a.x - perp.x*hw, a.y - perp.y*hw, a.z };
    v3 p1 = { b.x - perp.x*hw, b.y - perp.y*hw, b.z };
    v3 p2 = { b.x + perp.x*hw, b.y + perp.y*hw, b.z };
    v3 p3 = { a.x + perp.x*hw, a.y + perp.y*hw, a.z };
    mesh_quad(m, p0, p1, p2, p3, (v3){ 0, 0, 1 }, r, g, bl, 1.0f);
}
static void mesh_box(struct mesh *m, v3 lo, v3 hi, float r, float g, float b) {
    /* Front (+Z) */
    mesh_quad(m, (v3){lo.x,lo.y,hi.z},(v3){hi.x,lo.y,hi.z},(v3){hi.x,hi.y,hi.z},(v3){lo.x,hi.y,hi.z},(v3){0,0,1}, r,g,b,1);
    /* Top (+Y) */
    mesh_quad(m, (v3){lo.x,hi.y,hi.z},(v3){hi.x,hi.y,hi.z},(v3){hi.x,hi.y,lo.z},(v3){lo.x,hi.y,lo.z},(v3){0,1,0}, r,g,b,1);
    /* Right (+X) */
    mesh_quad(m, (v3){hi.x,lo.y,hi.z},(v3){hi.x,lo.y,lo.z},(v3){hi.x,hi.y,lo.z},(v3){hi.x,hi.y,hi.z},(v3){1,0,0}, r,g,b,1);
    /* Left (-X) */
    mesh_quad(m, (v3){lo.x,lo.y,lo.z},(v3){lo.x,lo.y,hi.z},(v3){lo.x,hi.y,hi.z},(v3){lo.x,hi.y,lo.z},(v3){-1,0,0}, r,g,b,1);
}

struct hud_mesh { Vtx2D *v; uint32_t n, cap; };
static void hud_rect(struct hud_mesh *m, float x0, float y0, float x1, float y1, float r, float g, float b) {
    if (m->n + 6 > m->cap) { m->cap = m->cap ? m->cap * 2 : 512; m->v = (Vtx2D *)realloc(m->v, m->cap * sizeof(Vtx2D)); }
    Vtx2D q[6] = { {x0,y0,r,g,b,1}, {x1,y0,r,g,b,1}, {x1,y1,r,g,b,1},
                   {x0,y0,r,g,b,1}, {x1,y1,r,g,b,1}, {x0,y1,r,g,b,1} };
    memcpy(m->v + m->n, q, sizeof(q));
    m->n += 6;
}

static void hud_diag(struct hud_mesh *m, float x0, float y0, float x1, float y1, float hw, float r, float g, float b) {
    float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx*dx + dy*dy);
    float nx = -dy / len * hw, ny = dx / len * hw;
    if (m->n + 6 > m->cap) { m->cap = m->cap ? m->cap * 2 : 512; m->v = (Vtx2D *)realloc(m->v, m->cap * sizeof(Vtx2D)); }
    Vtx2D q[6] = { {x0-nx,y0-ny,r,g,b,1}, {x1-nx,y1-ny,r,g,b,1}, {x1+nx,y1+ny,r,g,b,1},
                   {x0-nx,y0-ny,r,g,b,1}, {x1+nx,y1+ny,r,g,b,1}, {x0+nx,y0+ny,r,g,b,1} };
    memcpy(m->v + m->n, q, sizeof(q));
    m->n += 6;
}

/* Crisp procedural 1024x1024 texture: top half = painted thin lines, bottom half = alpha-cutout chainlink */
static uint8_t *make_test_texture(uint32_t sz) {
    uint8_t *p = (uint8_t *)calloc((size_t)sz * sz * 4, 1);
    for (uint32_t y = 0; y < sz; y++) {
        for (uint32_t x = 0; x < sz; x++) {
            float u = (float)x / (float)sz, v = (float)y / (float)sz;
            uint8_t *o = p + ((size_t)y * sz + x) * 4;
            /* Fine diagonal + horizontal + vertical lines (widths ~ 1.5..3.5 texels -> 0.3..0.8 px at 540p) */
            float d1 = fabsf(fmodf(u * 28.0f + v * 6.0f + 10.0f, 1.0f) - 0.5f);
            float d2 = fabsf(fmodf(v * 22.0f - u * 5.0f + 10.0f, 1.0f) - 0.5f);
            float d3 = fabsf(fmodf(u * 18.0f + v * 18.0f + 10.0f, 1.0f) - 0.5f);
            int hit_paint = (d1 < 0.045f) || (d2 < 0.045f);
            int hit_cut   = (d1 < 0.055f) || (d3 < 0.055f);
            /* RGB = crisp dark lines on warm stucco; Alpha = crisp wire mesh for mat 2 */
            if (hit_paint) { o[0] = 28; o[1] = 32; o[2] = 44; }
            else           { o[0] = 218; o[1] = 212; o[2] = 198; }
            o[3] = hit_cut ? 255 : 0;
        }
    }
    return p;
}

/* ---------------------------------------------------------------- Vulkan helper structs */

struct img_res { VkImage img; VkDeviceMemory mem; VkImageView view; };
struct buf_res { VkBuffer buf; VkDeviceMemory mem; void *mapped; };

static uint32_t find_mem(const VkPhysicalDeviceMemoryProperties *mp, uint32_t bits, VkMemoryPropertyFlags flags) {
    for (uint32_t i = 0; i < mp->memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp->memoryTypes[i].propertyFlags & flags) == flags) return i;
    fprintf(stderr, "no matching memory type\n"); exit(1);
}

static struct buf_res make_buf(VkDevice dev, const VkPhysicalDeviceMemoryProperties *mp, VkDeviceSize sz,
                               VkBufferUsageFlags usage, VkMemoryPropertyFlags memf, int map) {
    struct buf_res r = {0};
    VkBufferCreateInfo bci = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, sz, usage, VK_SHARING_MODE_EXCLUSIVE, 0, NULL };
    VK_CHECK(p_vkCreateBuffer(dev, &bci, NULL, &r.buf));
    VkMemoryRequirements mr;
    p_vkGetBufferMemoryRequirements(dev, r.buf, &mr);
    VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, find_mem(mp, mr.memoryTypeBits, memf) };
    VK_CHECK(p_vkAllocateMemory(dev, &mai, NULL, &r.mem));
    VK_CHECK(p_vkBindBufferMemory(dev, r.buf, r.mem, 0));
    if (map) VK_CHECK(p_vkMapMemory(dev, r.mem, 0, sz, 0, &r.mapped));
    return r;
}

static struct img_res make_img(VkDevice dev, const VkPhysicalDeviceMemoryProperties *mp, uint32_t w, uint32_t h,
                               VkFormat fmt, VkImageUsageFlags usage, VkImageAspectFlags asp) {
    struct img_res r = {0};
    VkImageCreateInfo ici = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ici.imageType = VK_IMAGE_TYPE_2D; ici.format = fmt;
    ici.extent = (VkExtent3D){ w, h, 1 }; ici.mipLevels = 1; ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT; ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = usage; ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VK_CHECK(p_vkCreateImage(dev, &ici, NULL, &r.img));
    VkMemoryRequirements mr;
    p_vkGetImageMemoryRequirements(dev, r.img, &mr);
    VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size,
                                 find_mem(mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
    VK_CHECK(p_vkAllocateMemory(dev, &mai, NULL, &r.mem));
    VK_CHECK(p_vkBindImageMemory(dev, r.img, r.mem, 0));
    VkImageViewCreateInfo vci = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    vci.image = r.img; vci.viewType = VK_IMAGE_VIEW_TYPE_2D; vci.format = fmt;
    vci.subresourceRange = (VkImageSubresourceRange){ asp, 0, 1, 0, 1 };
    VK_CHECK(p_vkCreateImageView(dev, &vci, NULL, &r.view));
    return r;
}

static VkShaderModule make_sm(VkDevice dev, const uint32_t *words, size_t bytes) {
    VkShaderModuleCreateInfo ci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, bytes, words };
    VkShaderModule m = VK_NULL_HANDLE;
    VK_CHECK(p_vkCreateShaderModule(dev, &ci, NULL, &m));
    return m;
}

static void img_barrier(VkCommandBuffer cb, VkImage img, VkImageAspectFlags asp,
                        VkImageLayout oldL, VkImageLayout newL,
                        VkAccessFlags srcA, VkAccessFlags dstA,
                        VkPipelineStageFlags srcS, VkPipelineStageFlags dstS) {
    VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    b.srcAccessMask = srcA; b.dstAccessMask = dstA;
    b.oldLayout = oldL; b.newLayout = newL;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img; b.subresourceRange = (VkImageSubresourceRange){ asp, 0, 1, 0, 1 };
    p_vkCmdPipelineBarrier(cb, srcS, dstS, 0, 0, NULL, 0, NULL, 1, &b);
}

static void set_view(VkCommandBuffer cb, int with_count, const VkViewport *vp, const VkRect2D *sc) {
    if (with_count) {
        p_vkCmdSetViewportWithCount(cb, 1, vp);
        p_vkCmdSetScissorWithCount(cb, 1, sc);
    } else {
        p_vkCmdSetViewport(cb, 0, 1, vp);
        p_vkCmdSetScissor(cb, 0, 1, sc);
    }
}

static VkFormat gbuffer_formats[2] = {VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT};

static void begin_gbuffer(VkCommandBuffer cb, const struct img_res *colors[2], const struct img_res *depth,
                          VkRect2D area, const VkClearValue *clear, int secondary) {
    VkRenderingAttachmentInfo targets[2] = {0};
    for (unsigned i = 0; i < 2; ++i) {
        img_barrier(cb, colors[i]->img, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        targets[i].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        targets[i].imageView = colors[i]->view;
        targets[i].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        targets[i].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        targets[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        targets[i].clearValue = clear[i];
    }
    /* The depth prepass already made writes available to early and late
     * fragment tests and left the image in attachment layout. */
    VkRenderingAttachmentInfo z = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    z.imageView = depth->view;
    z.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    z.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    z.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo info = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    if (secondary) info.flags = VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT;
    info.renderArea = area;
    info.layerCount = 1;
    info.colorAttachmentCount = 2;
    info.pColorAttachments = targets;
    info.pDepthAttachment = &z;
    p_vkCmdBeginRendering(cb, &info);
}

static void end_gbuffer(VkCommandBuffer cb, const struct img_res *colors[2], const struct img_res *depth) {
    p_vkCmdEndRendering(cb);
    for (unsigned i = 0; i < 2; ++i)
        img_barrier(cb, colors[i]->img, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    img_barrier(cb, depth->img, VK_IMAGE_ASPECT_DEPTH_BIT,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
}

/* ---------------------------------------------------------------- DXVK-shaped device features */

/* --dxvk-features declares the device's features the way DXVK does for a
 * Direct3D 11 game: VkPhysicalDeviceFeatures2, then the extension feature
 * structures DXVK inserts right after it (only those whose extension the
 * device offers, each with that extension enabled and every feature off),
 * then the Vulkan 1.1, 1.2 and 1.3 structures. The 1.2 structure leaves
 * bufferDeviceAddress off explicitly while other 1.2 features are on. */
struct dxvk_ext { const char *name; VkStructureType type; size_t size; };
static const struct dxvk_ext DXVK_EXTS[] = {
    { VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT, sizeof(VkPhysicalDeviceCustomBorderColorFeaturesEXT) },
    { VK_EXT_DEPTH_CLIP_ENABLE_EXTENSION_NAME, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_ENABLE_FEATURES_EXT, sizeof(VkPhysicalDeviceDepthClipEnableFeaturesEXT) },
    { VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT, sizeof(VkPhysicalDeviceExtendedDynamicState3FeaturesEXT) },
    { VK_EXT_LINE_RASTERIZATION_EXTENSION_NAME, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LINE_RASTERIZATION_FEATURES_EXT, sizeof(VkPhysicalDeviceLineRasterizationFeaturesEXT) },
    { VK_EXT_MEMORY_PRIORITY_EXTENSION_NAME, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PRIORITY_FEATURES_EXT, sizeof(VkPhysicalDeviceMemoryPriorityFeaturesEXT) },
    { VK_EXT_NON_SEAMLESS_CUBE_MAP_EXTENSION_NAME, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_NON_SEAMLESS_CUBE_MAP_FEATURES_EXT, sizeof(VkPhysicalDeviceNonSeamlessCubeMapFeaturesEXT) },
    { VK_EXT_ROBUSTNESS_2_EXTENSION_NAME, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT, sizeof(VkPhysicalDeviceRobustness2FeaturesEXT) },
    { VK_EXT_TRANSFORM_FEEDBACK_EXTENSION_NAME, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT, sizeof(VkPhysicalDeviceTransformFeedbackFeaturesEXT) },
    { VK_EXT_VERTEX_ATTRIBUTE_DIVISOR_EXTENSION_NAME, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT, sizeof(VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT) },
};
#define DXVK_EXT_COUNT (sizeof(DXVK_EXTS) / sizeof(DXVK_EXTS[0]))
struct dxvk_chain {
    VkPhysicalDeviceFeatures2 f2;
    VkPhysicalDeviceVulkan11Features v11;
    VkPhysicalDeviceVulkan12Features v12;
    VkPhysicalDeviceVulkan13Features v13;
    VkBaseOutStructure *ext[DXVK_EXT_COUNT];
    const char *exts[DXVK_EXT_COUNT];
    uint32_t n_exts;
};
static int dxvk_feature_chain(VkPhysicalDevice pd, struct dxvk_chain *c, int submit2, int dynamic) {
    memset(c, 0, sizeof(*c));
    VkPhysicalDeviceFeatures2 qf = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
    VkPhysicalDeviceVulkan11Features q11 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES };
    VkPhysicalDeviceVulkan12Features q12 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
    VkPhysicalDeviceVulkan13Features q13 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
    qf.pNext = &q11; q11.pNext = &q12; q12.pNext = &q13;
    p_vkGetPhysicalDeviceFeatures2(pd, &qf);
    if ((submit2 && !q13.synchronization2) || (dynamic && !q13.dynamicRendering)) return 0;

    uint32_t n = 0;
    p_vkEnumerateDeviceExtensionProperties(pd, NULL, &n, NULL);
    VkExtensionProperties *list = (VkExtensionProperties *)calloc(n ? n : 1, sizeof(*list));
    if (list) p_vkEnumerateDeviceExtensionProperties(pd, NULL, &n, list);
    void *head = NULL;
    for (size_t i = 0; list && i < DXVK_EXT_COUNT; i++) {
        int found = 0;
        for (uint32_t k = 0; k < n && !found; k++) found = !strcmp(list[k].extensionName, DXVK_EXTS[i].name);
        if (!found) continue;
        VkBaseOutStructure *s = (VkBaseOutStructure *)calloc(1, DXVK_EXTS[i].size);
        if (!s) continue;
        s->sType = DXVK_EXTS[i].type;
        s->pNext = (VkBaseOutStructure *)head; /* DXVK inserts each one right after Features2 */
        head = s;
        c->ext[c->n_exts] = s;
        c->exts[c->n_exts++] = DXVK_EXTS[i].name;
    }
    free(list);

    c->f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    c->f2.features.independentBlend = qf.features.independentBlend;
    c->f2.features.depthClamp = qf.features.depthClamp;
    c->f2.features.depthBiasClamp = qf.features.depthBiasClamp;
    c->f2.features.fillModeNonSolid = qf.features.fillModeNonSolid;
    c->f2.features.shaderClipDistance = qf.features.shaderClipDistance;
    c->v11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
    c->v11.shaderDrawParameters = q11.shaderDrawParameters;
    c->v12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    c->v12.timelineSemaphore = q12.timelineSemaphore;
    c->v12.hostQueryReset = q12.hostQueryReset;
    c->v12.samplerMirrorClampToEdge = q12.samplerMirrorClampToEdge;
    c->v12.descriptorIndexing = q12.descriptorIndexing;
    c->v12.shaderOutputViewportIndex = q12.shaderOutputViewportIndex;
    c->v12.shaderOutputLayer = q12.shaderOutputLayer;
    c->v12.vulkanMemoryModel = q12.vulkanMemoryModel;
    c->v12.bufferDeviceAddress = VK_FALSE; /* declared and left off, as DXVK does */
    c->v13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    c->v13.synchronization2 = q13.synchronization2 && submit2;
    c->v13.dynamicRendering = q13.dynamicRendering && dynamic;
    c->v13.maintenance4 = q13.maintenance4;
    c->f2.pNext = head ? head : (void *)&c->v11;
    if (head) c->ext[0]->pNext = (VkBaseOutStructure *)&c->v11; /* first inserted is last before 1.1 */
    c->v11.pNext = &c->v12;
    c->v12.pNext = &c->v13;
    printf("harness dxvk-features: %u extension feature structures before Vulkan 1.1/1.2/1.3, bufferDeviceAddress=VK_FALSE\n", c->n_exts);
    return 1;
}
static void dxvk_feature_free(struct dxvk_chain *c) {
    for (uint32_t i = 0; i < c->n_exts; i++) free(c->ext[i]);
}

/* ---------------------------------------------------------------- main */

int main(int argc, char **argv) {
    uint32_t gpu_idx = 0, out_w = 960, out_h = 540, frames = 24, ssaa = 1;
    int flip_y = 0, use_secondary = 0, use_static_vp = 0;
    int with_count = 0, submit2 = 0, reuse_vp = 0, dynamic = 0, dxvk_features = 0;
    const char *scene = "still";
    const char *out_path = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--gpu") && i + 1 < argc) gpu_idx = (uint32_t)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--width") && i + 1 < argc) out_w = (uint32_t)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--height") && i + 1 < argc) out_h = (uint32_t)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = (uint32_t)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--scene") && i + 1 < argc) scene = argv[++i];
        else if (!strcmp(argv[i], "--ssaa") && i + 1 < argc) ssaa = (uint32_t)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--flip-y")) flip_y = 1;
        else if (!strcmp(argv[i], "--secondary")) use_secondary = 1;
        else if (!strcmp(argv[i], "--static-vp")) use_static_vp = 1;
        else if (!strcmp(argv[i], "--viewport-count")) with_count = 1;
        else if (!strcmp(argv[i], "--submit2")) submit2 = 1;
        else if (!strcmp(argv[i], "--reuse-vp")) reuse_vp = 1;
        else if (!strcmp(argv[i], "--dynamic")) dynamic = 1;
        else if (!strcmp(argv[i], "--ldr")) gbuffer_formats[0] = gbuffer_formats[1] = VK_FORMAT_R8G8B8A8_UNORM; /* a scene lit in 8 bits */
        else if (!strcmp(argv[i], "--dxvk-features")) dxvk_features = 1;
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out_path = argv[++i];
        else { fprintf(stderr, "unknown option or missing value: %s\n", argv[i]); return 2; }
    }
    static const char *const scenes[] = { "still", "pan_slow", "turn_fast", "pan_stop", "menu2d", "ortho3d" };
    size_t known = 0;
    while (known < sizeof(scenes) / sizeof(*scenes) && strcmp(scene, scenes[known])) known++;
    if (known == sizeof(scenes) / sizeof(*scenes)) { fprintf(stderr, "unknown scene: %s\n", scene); return 2; }
    if (with_count && use_static_vp) {
        fprintf(stderr, "choose either --viewport-count or --static-vp\n"); return 2;
    }
    if (reuse_vp && (use_static_vp || use_secondary)) {
        fprintf(stderr, "--reuse-vp needs dynamic viewports on the primary command buffer\n"); return 2;
    }
    if (!out_w || !out_h || !frames || (ssaa != 1 && ssaa != 2 && ssaa != 4) ||
        out_w > 16384 / ssaa || out_h > 16384 / ssaa) {
        fprintf(stderr, "invalid frame dimensions, count or SSAA factor\n"); return 2;
    }
    uint32_t W = out_w * ssaa, H = out_h * ssaa;
    const uint32_t SHADOW_SZ = 1024;
    int is_menu = !strcmp(scene, "menu2d");
    int is_ortho = !strcmp(scene, "ortho3d");

    load_global_vk();
    VkApplicationInfo ai = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "jitter_harness", 1, "thor", 1, VK_API_VERSION_1_2 };
    if (with_count || submit2 || dynamic || dxvk_features) ai.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &ai, 0, NULL, 0, NULL };
    VkInstance inst = VK_NULL_HANDLE;
    VK_CHECK(p_vkCreateInstance(&ici, NULL, &inst));
    load_inst_vk(inst);

    uint32_t ndev = 0;
    VK_CHECK(p_vkEnumeratePhysicalDevices(inst, &ndev, NULL));
    VkPhysicalDevice *pds = (VkPhysicalDevice *)calloc(ndev, sizeof(*pds));
    VK_CHECK(p_vkEnumeratePhysicalDevices(inst, &ndev, pds));
    if (gpu_idx >= ndev) { fprintf(stderr, "gpu %u out of range (%u)\n", gpu_idx, ndev); return 1; }
    VkPhysicalDevice pd = pds[gpu_idx];
    VkPhysicalDeviceProperties props; p_vkGetPhysicalDeviceProperties(pd, &props);
    if ((with_count || submit2 || dynamic || dxvk_features) && props.apiVersion < ai.apiVersion) {
        fprintf(stderr, "GPU does not support the requested Vulkan version\n");
        free(pds); p_vkDestroyInstance(inst, NULL); return 1;
    }
    VkPhysicalDeviceMemoryProperties mp; p_vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    if (props.limits.maxPushConstantsSize < 144 ||
        W > props.limits.maxFramebufferWidth || H > props.limits.maxFramebufferHeight) {
        fprintf(stderr, "unsupported framebuffer or deferred push constant size\n");
        free(pds);
        p_vkDestroyInstance(inst, NULL);
        return 1;
    }
    printf("harness GPU[%u]: %s (%ux%u, ssaa=%u, scene=%s, flip_y=%d, sec=%d, static_vp=%d)\n",
           gpu_idx, props.deviceName, out_w, out_h, ssaa, scene, flip_y, use_secondary, use_static_vp);

    uint32_t qn = 0; p_vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, NULL);
    VkQueueFamilyProperties *qps = (VkQueueFamilyProperties *)calloc(qn, sizeof(*qps));
    p_vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, qps);
    uint32_t qf = 0;
    for (uint32_t i = 0; i < qn; i++) if (qps[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { qf = i; break; }
    float qprio = 1.0f;
    VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, qf, 1, &qprio };
    VkDeviceCreateInfo dci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, NULL, 0, 1, &qci, 0, NULL, 0, NULL, NULL };
    VkPhysicalDeviceSynchronization2Features sync2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES };
    VkPhysicalDeviceDynamicRenderingFeatures dr = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES };
    struct dxvk_chain dxvk = { 0 };
    if (dxvk_features) {
        if (!dxvk_feature_chain(pd, &dxvk, submit2, dynamic)) {
            fprintf(stderr, "requested synchronization2 or dynamic rendering feature missing\n");
            free(qps); free(pds); p_vkDestroyInstance(inst, NULL); return 1;
        }
        dci.pNext = &dxvk.f2;
        dci.enabledExtensionCount = dxvk.n_exts;
        dci.ppEnabledExtensionNames = dxvk.exts;
    } else if (submit2 || dynamic) {
        VkPhysicalDeviceFeatures2 features = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
        if (submit2) features.pNext = &sync2;
        if (dynamic) { dr.pNext = features.pNext; features.pNext = &dr; }
        p_vkGetPhysicalDeviceFeatures2(pd, &features);
        if ((submit2 && !sync2.synchronization2) || (dynamic && !dr.dynamicRendering)) {
            fprintf(stderr, "requested synchronization2 or dynamic rendering feature missing\n");
            free(qps); free(pds); p_vkDestroyInstance(inst, NULL); return 1;
        }
        dci.pNext = features.pNext;
    }
    VkDevice dev = VK_NULL_HANDLE;
    VK_CHECK(p_vkCreateDevice(pd, &dci, NULL, &dev));
    dxvk_feature_free(&dxvk);
    load_dev_vk(dev);
    if ((submit2 && !p_vkQueueSubmit2) || (with_count && (!p_vkCmdSetViewportWithCount || !p_vkCmdSetScissorWithCount)) ||
        (dynamic && (!p_vkCmdBeginRendering || !p_vkCmdEndRendering))) {
        fprintf(stderr, "required Vulkan 1.3 entry points missing\n");
        p_vkDestroyDevice(dev, NULL); free(qps); free(pds); p_vkDestroyInstance(inst, NULL); return 1;
    }
    VkQueue queue = VK_NULL_HANDLE;
    p_vkGetDeviceQueue(dev, qf, 0, &queue);

    VkCommandPoolCreateInfo cpci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, NULL, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, qf };
    VkCommandPool pool = VK_NULL_HANDLE;
    VK_CHECK(p_vkCreateCommandPool(dev, &cpci, NULL, &pool));
    VkCommandBufferAllocateInfo cbai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 };
    VkCommandBuffer cb = VK_NULL_HANDLE;
    VK_CHECK(p_vkAllocateCommandBuffers(dev, &cbai, &cb));
    VkCommandBuffer sec_cb = VK_NULL_HANDLE;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
    VK_CHECK(p_vkAllocateCommandBuffers(dev, &cbai, &sec_cb));

    int has_ts = (qps[qf].timestampValidBits > 0 && props.limits.timestampPeriod > 0.0f &&
                  p_vkCreateQueryPool && p_vkCmdResetQueryPool && p_vkCmdWriteTimestamp && p_vkGetQueryPoolResults);
    VkQueryPool ts_pool = VK_NULL_HANDLE;
    if (has_ts) {
        VkQueryPoolCreateInfo qpci = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, NULL, 0, VK_QUERY_TYPE_TIMESTAMP, 2, 0 };
        if (p_vkCreateQueryPool(dev, &qpci, NULL, &ts_pool) != VK_SUCCESS) has_ts = 0;
    }
    double *gpu_ms_arr = (double *)calloc(frames ? frames : 1, sizeof(double));
    uint32_t gpu_ms_cnt = 0;

    /* Build 3D scene meshes (all in world space centered near (0, 1.2, 0)) */
    struct mesh m_wires = {0}, m_wall = {0}, m_cutout = {0}, m_lit = {0};
    /* Region 1 (Top-Left, x in [-3.9, -0.25], y in [1.35, 3.35], z=0):
     * 1 px at 540p & z=0 is ~0.00898 world units. Build sub-pixel rigging wires at 0.22..0.87 px! */
    float widths[4] = { 0.0020f, 0.0032f, 0.0050f, 0.0078f };
    /* Horizontal, shallow (8 deg), medium (19 deg), steep (37 deg), near-vert (68 deg), vertical wires */
    for (int i = 0; i < 4; i++) {
        float y = 3.25f - i * 0.20f;
        mesh_wire(&m_wires, (v3){ -3.85f, y, 0.0f }, (v3){ -2.15f, y + 0.02f, 0.0f }, widths[i], 0.06f, 0.07f, 0.09f);
        mesh_wire(&m_wires, (v3){ -2.05f, y, 0.0f }, (v3){ -0.35f, y - 0.25f, 0.0f }, widths[i], 0.05f, 0.06f, 0.08f);
    }
    /* Tight parallel rigging fan (like OpenMW Jetty/Gust ship shrouds + ratlines) */
    for (int i = 0; i < 6; i++) {
        float x0 = -3.70f + i * 0.22f;
        float x1 = -2.95f + i * 0.055f; /* converges toward masthead! */
        mesh_wire(&m_wires, (v3){ x0, 1.38f, 0.0f }, (v3){ x1, 2.48f, 0.0f }, widths[i % 4], 0.07f, 0.06f, 0.05f);
    }
    /* Diagonal cross-stays + bright wire on dark mast */
    mesh_box(&m_wires, (v3){ -1.95f, 1.38f, -0.05f }, (v3){ -1.78f, 2.48f, 0.05f }, 0.14f, 0.10f, 0.08f);
    mesh_wire(&m_wires, (v3){ -2.35f, 1.45f, 0.08f }, (v3){ -0.45f, 2.38f, 0.08f }, 0.0032f, 0.96f, 0.96f, 0.94f);
    mesh_wire(&m_wires, (v3){ -2.35f, 2.38f, 0.08f }, (v3){ -0.45f, 1.45f, 0.08f }, 0.0024f, 0.06f, 0.07f, 0.09f);
    /* Vertical sub-pixel cables */
    for (int i = 0; i < 4; i++) {
        float x = -1.35f + i * 0.24f;
        mesh_wire(&m_wires, (v3){ x, 1.40f, 0.0f }, (v3){ x + 0.015f, 2.45f, 0.0f }, widths[i], 0.05f, 0.06f, 0.08f);
    }

    /* Region 2 (Top-Right, x in [0.25, 3.85], y in [1.35, 3.35]):
     * Upper: painted-stripe textured wall (mat 1); Lower: alpha-cutout wire grate (mat 2) */
    mesh_quad(&m_wall, (v3){0.30f,2.38f,0.0f}, (v3){3.80f,2.38f,0.0f}, (v3){3.80f,3.30f,0.0f}, (v3){0.30f,3.30f,0.0f},
              (v3){0,0,1}, 1,1,1,1);
    mesh_quad(&m_cutout, (v3){0.30f,1.38f,0.0f}, (v3){3.80f,1.38f,0.0f}, (v3){3.80f,2.30f,0.0f}, (v3){0.30f,2.30f,0.0f},
              (v3){0,0,1}, 1,1,1,1);

    /* Region 3 (Bottom-Left, x in [-3.9, -0.20], y in [-1.1, 1.1]):
     * Deferred lit & shadowed floor + shadow-casting pillar + specular block (mat 3) */
    mesh_box(&m_lit, (v3){ -4.0f, -0.55f, -2.5f }, (v3){ -0.15f, -0.40f, 2.2f }, 0.72f, 0.68f, 0.62f);
    mesh_box(&m_lit, (v3){ -2.55f, -0.40f, -0.45f }, (v3){ -2.05f, 0.95f, 0.05f }, 0.78f, 0.42f, 0.28f);
    mesh_box(&m_lit, (v3){ -1.45f, -0.40f, -0.95f }, (v3){ -0.65f, 0.55f, -0.15f }, 0.34f, 0.54f, 0.72f);

    /* Region 4 background block (Bottom-Right, behind HUD) */
    mesh_box(&m_lit, (v3){ 0.20f, -0.85f, -0.80f }, (v3){ 3.90f, 1.15f, -0.20f }, 0.28f, 0.36f, 0.44f);

    /* HUD 2D meshes (in screen pixels [0..W, 0..H]) */
    struct hud_mesh h_same_nodepth = {0}, h_same_zsort = {0}, h_sep_ldr = {0}, h_menu = {0};
    float sx = (float)W / 960.0f, sy = (float)H / 540.0f;
    /* Same-pass HUD (depthTest=FALSE, w=1.0): crisp 1px box + crosshair + tick ruler in bottom-right upper half */
    {
        float x0 = 510.0f*sx, y0 = 290.0f*sy;
        hud_rect(&h_same_nodepth, x0, y0, x0 + 180*sx, y0 + 1*sy, 1, 1, 0.2f);
        hud_rect(&h_same_nodepth, x0, y0 + 70*sy, x0 + 180*sx, y0 + 71*sy, 1, 1, 0.2f);
        hud_rect(&h_same_nodepth, x0, y0, x0 + 1*sx, y0 + 71*sy, 1, 1, 0.2f);
        hud_rect(&h_same_nodepth, x0 + 180*sx, y0, x0 + 181*sx, y0 + 71*sy, 1, 1, 0.2f);
        for (int i = 0; i < 16; i++)
            hud_rect(&h_same_nodepth, x0 + (10 + i*10)*sx, y0 + 12*sy, x0 + (11 + i*10)*sx, y0 + 58*sy, 0.95f, 0.95f, 0.95f);
        hud_diag(&h_same_nodepth, x0 + 8*sx, y0 + 8*sy, x0 + 172*sx, y0 + 62*sy, 0.6f*sx, 1.0f, 0.85f, 0.2f);
    }
    /* Same-pass Z-sorted HUD (depthTest=TRUE, depthWrite=FALSE, w=1.0): tests viewport vs spirv w-guard! */
    {
        float x0 = 720.0f*sx, y0 = 290.0f*sy;
        hud_rect(&h_same_zsort, x0, y0, x0 + 180*sx, y0 + 1*sy, 0.2f, 0.95f, 1.0f);
        hud_rect(&h_same_zsort, x0, y0 + 70*sy, x0 + 180*sx, y0 + 71*sy, 0.2f, 0.95f, 1.0f);
        for (int i = 0; i < 16; i++)
            hud_rect(&h_same_zsort, x0 + (10 + i*10)*sx, y0 + 12*sy, x0 + (11 + i*10)*sx, y0 + 58*sy, 0.2f, 0.95f, 1.0f);
        hud_diag(&h_same_zsort, x0 + 8*sx, y0 + 8*sy, x0 + 172*sx, y0 + 62*sy, 0.6f*sx, 0.3f, 1.0f, 1.0f);
    }
    /* Separate-pass LDR HUD (Pass 5, RGBA8_UNORM, no depth, w=1.0): bottom-right lower half */
    {
        float x0 = 510.0f*sx, y0 = 390.0f*sy;
        hud_rect(&h_sep_ldr, x0, y0, x0 + 390*sx, y0 + 1*sy, 0.2f, 1.0f, 0.35f);
        hud_rect(&h_sep_ldr, x0, y0 + 90*sy, x0 + 390*sx, y0 + 91*sy, 0.2f, 1.0f, 0.35f);
        hud_rect(&h_sep_ldr, x0, y0, x0 + 1*sx, y0 + 91*sy, 0.2f, 1.0f, 0.35f);
        hud_rect(&h_sep_ldr, x0 + 390*sx, y0, x0 + 391*sx, y0 + 91*sy, 0.2f, 1.0f, 0.35f);
        /* Crisp 1px crosshair & dense vertical 1px bars + diagonal stroke */
        hud_rect(&h_sep_ldr, x0 + 25*sx, y0 + 45*sy, x0 + 95*sx, y0 + 46*sy, 1, 1, 1);
        hud_rect(&h_sep_ldr, x0 + 60*sx, y0 + 15*sy, x0 + 61*sx, y0 + 75*sy, 1, 1, 1);
        hud_diag(&h_sep_ldr, x0 + 25*sx, y0 + 18*sy, x0 + 95*sx, y0 + 72*sy, 0.6f*sx, 1, 0.9f, 0.3f);
        for (int i = 0; i < 36; i++)
            hud_rect(&h_sep_ldr, x0 + (120 + i*7)*sx, y0 + 18*sy, x0 + (121 + i*7)*sx, y0 + 72*sy, 0.95f, 0.3f, 0.25f);
    }
    /* Fullscreen 2D menu scene (for --scene menu2d) */
    {
        hud_rect(&h_menu, 0, 0, (float)W, (float)H, 0.10f, 0.12f, 0.18f);
        for (int i = 0; i < 40; i++)
            hud_rect(&h_menu, (float)(40 + i*22)*sx, 60*sy, (float)(41 + i*22)*sx, 480*sy, 0.9f, 0.9f, 0.95f);
        for (int i = 0; i < 20; i++)
            hud_rect(&h_menu, 40*sx, (float)(60 + i*21)*sy, 920*sx, (float)(61 + i*21)*sy, 0.85f, 0.7f, 0.2f);
    }

    /* Upload vertex buffers (host-visible for simplicity) */
    VkMemoryPropertyFlags hostMem = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    struct buf_res vb_wires  = make_buf(dev, &mp, m_wires.n  * sizeof(Vtx3D), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, hostMem, 1);
    struct buf_res vb_wall   = make_buf(dev, &mp, m_wall.n   * sizeof(Vtx3D), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, hostMem, 1);
    struct buf_res vb_cutout = make_buf(dev, &mp, m_cutout.n * sizeof(Vtx3D), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, hostMem, 1);
    struct buf_res vb_lit    = make_buf(dev, &mp, m_lit.n    * sizeof(Vtx3D), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, hostMem, 1);
    struct buf_res vb_h1     = make_buf(dev, &mp, h_same_nodepth.n * sizeof(Vtx2D), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, hostMem, 1);
    struct buf_res vb_h2     = make_buf(dev, &mp, h_same_zsort.n   * sizeof(Vtx2D), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, hostMem, 1);
    struct buf_res vb_h3     = make_buf(dev, &mp, h_sep_ldr.n      * sizeof(Vtx2D), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, hostMem, 1);
    struct buf_res vb_menu   = make_buf(dev, &mp, h_menu.n         * sizeof(Vtx2D), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, hostMem, 1);
    memcpy(vb_wires.mapped,  m_wires.v,  m_wires.n  * sizeof(Vtx3D));
    memcpy(vb_wall.mapped,   m_wall.v,   m_wall.n   * sizeof(Vtx3D));
    memcpy(vb_cutout.mapped, m_cutout.v, m_cutout.n * sizeof(Vtx3D));
    memcpy(vb_lit.mapped,    m_lit.v,    m_lit.n    * sizeof(Vtx3D));
    memcpy(vb_h1.mapped,     h_same_nodepth.v, h_same_nodepth.n * sizeof(Vtx2D));
    memcpy(vb_h2.mapped,     h_same_zsort.v,   h_same_zsort.n   * sizeof(Vtx2D));
    memcpy(vb_h3.mapped,     h_sep_ldr.v,      h_sep_ldr.n      * sizeof(Vtx2D));
    memcpy(vb_menu.mapped,   h_menu.v,         h_menu.n         * sizeof(Vtx2D));

    /* Create procedural 1024x1024 test texture */
    const uint32_t TEX_SZ = 1024;
    uint8_t *tex_px = make_test_texture(TEX_SZ);
    struct buf_res tex_stage = make_buf(dev, &mp, (VkDeviceSize)TEX_SZ * TEX_SZ * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, hostMem, 1);
    memcpy(tex_stage.mapped, tex_px, (size_t)TEX_SZ * TEX_SZ * 4);
    free(tex_px);
    struct img_res tex_img = make_img(dev, &mp, TEX_SZ, TEX_SZ, VK_FORMAT_R8G8B8A8_UNORM,
                                      VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);

    /* Render target images */
    struct img_res img_shadow = make_img(dev, &mp, SHADOW_SZ, SHADOW_SZ, VK_FORMAT_D32_SFLOAT,
                                         VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    struct img_res img_depth  = make_img(dev, &mp, W, H, VK_FORMAT_D32_SFLOAT,
                                         VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    struct img_res img_albedo = make_img(dev, &mp, W, H, gbuffer_formats[0],
                                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    struct img_res img_normal = make_img(dev, &mp, W, H, gbuffer_formats[0],
                                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    struct img_res img_final  = make_img(dev, &mp, W, H, VK_FORMAT_R8G8B8A8_UNORM,
                                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);

    struct buf_res readback = make_buf(dev, &mp, (VkDeviceSize)W * H * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, hostMem, 1);

    /* Upload inside frame 0 so one queue submit matches one output image. */

    /* Samplers */
    VkSamplerCreateInfo sci = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    sci.magFilter = VK_FILTER_NEAREST; sci.minFilter = VK_FILTER_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler samp_nearest = VK_NULL_HANDLE;
    VK_CHECK(p_vkCreateSampler(dev, &sci, NULL, &samp_nearest));
    sci.magFilter = VK_FILTER_LINEAR; sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT; sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    VkSampler samp_tex = VK_NULL_HANDLE;
    VK_CHECK(p_vkCreateSampler(dev, &sci, NULL, &samp_tex));

    /* Render passes:
     * rp_depth: 1 depth attachment (CLEAR -> DEPTH_STENCIL_READ_ONLY or DEPTH_STENCIL_ATTACHMENT)
     * rp_gbuf:  2 HDR color (CLEAR -> SHADER_READ_ONLY) + 1 depth (LOAD -> SHADER_READ_ONLY)
     * rp_def:   1 LDR color (CLEAR -> COLOR_ATTACHMENT_OPTIMAL)
     * rp_hud:   1 LDR color (LOAD -> TRANSFER_SRC_OPTIMAL)
     */
    VkRenderPass rp_shadow, rp_prepass, rp_gbuf, rp_def, rp_hud;
    {
        VkAttachmentDescription da = { 0, VK_FORMAT_D32_SFLOAT, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
                                       VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                       VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkAttachmentReference dref = { 0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
        VkSubpassDescription sp = { 0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, NULL, 0, NULL, NULL, &dref, 0, NULL };
        VkSubpassDependency dep = { 0, VK_SUBPASS_EXTERNAL,
            VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, 0 };
        VkRenderPassCreateInfo rpci = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, NULL, 0, 1, &da, 1, &sp, 1, &dep };
        VK_CHECK(p_vkCreateRenderPass(dev, &rpci, NULL, &rp_shadow));

        dep.dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        dep.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        da.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        VK_CHECK(p_vkCreateRenderPass(dev, &rpci, NULL, &rp_prepass));
    }
    {
        VkAttachmentDescription atts[3] = {
            { 0, gbuffer_formats[0], VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
              VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
            { 0, gbuffer_formats[0], VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
              VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
            { 0, VK_FORMAT_D32_SFLOAT, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
              VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
        };
        VkAttachmentReference crefs[2] = { {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}, {1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL} };
        VkAttachmentReference dref = { 2, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
        VkSubpassDescription sp = { 0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, NULL, 2, crefs, NULL, &dref, 0, NULL };
        VkSubpassDependency dep = { 0, VK_SUBPASS_EXTERNAL,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            VK_ACCESS_SHADER_READ_BIT, 0 };
        VkRenderPassCreateInfo rpci = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, NULL, 0, 3, atts, 1, &sp, 1, &dep };
        VK_CHECK(p_vkCreateRenderPass(dev, &rpci, NULL, &rp_gbuf));
    }
    {
        VkAttachmentDescription ca = { 0, VK_FORMAT_R8G8B8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
                                       VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                       VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkAttachmentReference cref = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkSubpassDescription sp = { 0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, NULL, 1, &cref, NULL, NULL, 0, NULL };
        /* Deferred → HUD uses LOAD. HUD → readback uses a transfer. Keep the
         * render passes compatible with their shared framebuffer. */
        VkSubpassDependency dep = { 0, VK_SUBPASS_EXTERNAL,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT, 0 };
        VkRenderPassCreateInfo rpci = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, NULL, 0, 1, &ca, 1, &sp, 1, &dep };
        VK_CHECK(p_vkCreateRenderPass(dev, &rpci, NULL, &rp_def));

        ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        ca.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        ca.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        VK_CHECK(p_vkCreateRenderPass(dev, &rpci, NULL, &rp_hud));
    }

    /* Framebuffers */
    VkFramebuffer fb_shadow, fb_prepass, fb_gbuf, fb_final;
    {
        VkFramebufferCreateInfo fbci = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, NULL, 0, rp_shadow, 1, &img_shadow.view, SHADOW_SZ, SHADOW_SZ, 1 };
        VK_CHECK(p_vkCreateFramebuffer(dev, &fbci, NULL, &fb_shadow));
        fbci.renderPass = rp_prepass; fbci.pAttachments = &img_depth.view; fbci.width = W; fbci.height = H;
        VK_CHECK(p_vkCreateFramebuffer(dev, &fbci, NULL, &fb_prepass));
        VkImageView gv[3] = { img_albedo.view, img_normal.view, img_depth.view };
        fbci.renderPass = rp_gbuf; fbci.attachmentCount = 3; fbci.pAttachments = gv;
        VK_CHECK(p_vkCreateFramebuffer(dev, &fbci, NULL, &fb_gbuf));
        fbci.renderPass = rp_def; fbci.attachmentCount = 1; fbci.pAttachments = &img_final.view;
        VK_CHECK(p_vkCreateFramebuffer(dev, &fbci, NULL, &fb_final));
    }

    /* Descriptors: set_geom (1 sampler), set_def (4 samplers) */
    VkDescriptorSetLayout dsl_geom, dsl_def;
    {
        VkDescriptorSetLayoutBinding b = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL };
        VkDescriptorSetLayoutCreateInfo ci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 1, &b };
        VK_CHECK(p_vkCreateDescriptorSetLayout(dev, &ci, NULL, &dsl_geom));
        VkDescriptorSetLayoutBinding bd[4];
        for (uint32_t i = 0; i < 4; i++) bd[i] = (VkDescriptorSetLayoutBinding){ i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL };
        ci.bindingCount = 4; ci.pBindings = bd;
        VK_CHECK(p_vkCreateDescriptorSetLayout(dev, &ci, NULL, &dsl_def));
    }
    VkDescriptorPool dpool;
    {
        VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8 };
        VkDescriptorPoolCreateInfo ci = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 4, 1, &ps };
        VK_CHECK(p_vkCreateDescriptorPool(dev, &ci, NULL, &dpool));
    }
    VkDescriptorSet ds_geom, ds_def;
    {
        VkDescriptorSetAllocateInfo ai2 = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dpool, 1, &dsl_geom };
        VK_CHECK(p_vkAllocateDescriptorSets(dev, &ai2, &ds_geom));
        ai2.pSetLayouts = &dsl_def;
        VK_CHECK(p_vkAllocateDescriptorSets(dev, &ai2, &ds_def));
        VkDescriptorImageInfo ig = { samp_tex, tex_img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkDescriptorImageInfo id[4] = {
            { samp_nearest, img_albedo.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
            { samp_nearest, img_normal.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
            { samp_nearest, img_depth.view,  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
            { samp_nearest, img_shadow.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
        };
        VkWriteDescriptorSet ws[2] = {
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds_geom, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ig, NULL, NULL },
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds_def,  0, 0, 4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, id, NULL, NULL },
        };
        p_vkUpdateDescriptorSets(dev, 2, ws, 0, NULL);
    }

    /* Pipeline layouts */
    VkPipelineLayout pl_geom, pl_def, pl_hud;
    {
        VkPushConstantRange pc = { VK_SHADER_STAGE_VERTEX_BIT, 0, 80 };
        VkPipelineLayoutCreateInfo ci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl_geom, 1, &pc };
        VK_CHECK(p_vkCreatePipelineLayout(dev, &ci, NULL, &pl_geom));
        pc.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT; pc.size = 144;
        ci.pSetLayouts = &dsl_def;
        VK_CHECK(p_vkCreatePipelineLayout(dev, &ci, NULL, &pl_def));
        pc.stageFlags = VK_SHADER_STAGE_VERTEX_BIT; pc.size = 16;
        ci.setLayoutCount = 0; ci.pSetLayouts = NULL;
        VK_CHECK(p_vkCreatePipelineLayout(dev, &ci, NULL, &pl_hud));
    }

    /* Shaders */
    VkShaderModule sm_gv = make_sm(dev, spv_geom_vert, sizeof(spv_geom_vert));
    VkShaderModule sm_gf = make_sm(dev, spv_geom_frag, sizeof(spv_geom_frag));
    VkShaderModule sm_dv = make_sm(dev, spv_deferred_vert, sizeof(spv_deferred_vert));
    VkShaderModule sm_df = make_sm(dev, spv_deferred_frag, sizeof(spv_deferred_frag));
    VkShaderModule sm_hv = make_sm(dev, spv_hud_vert, sizeof(spv_hud_vert));
    VkShaderModule sm_hf = make_sm(dev, spv_hud_frag, sizeof(spv_hud_frag));
    VkShaderModule sm_hl = make_sm(dev, spv_hud_ldr_frag, sizeof(spv_hud_ldr_frag));

    /* Pipelines */
    VkPipeline pipe_shadow, pipe_prepass, pipe_opaque, pipe_cutout, pipe_def, pipe_hud_same_nd, pipe_hud_same_zs, pipe_hud_ldr;
    {
        VkVertexInputBindingDescription b3 = { 0, sizeof(Vtx3D), VK_VERTEX_INPUT_RATE_VERTEX };
        VkVertexInputAttributeDescription a3[4] = {
            { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0 },
            { 1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12 },
            { 2, 0, VK_FORMAT_R32G32_SFLOAT, 24 },
            { 3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 32 },
        };
        VkPipelineVertexInputStateCreateInfo vi3 = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, NULL, 0, 1, &b3, 4, a3 };
        VkVertexInputBindingDescription b2 = { 0, sizeof(Vtx2D), VK_VERTEX_INPUT_RATE_VERTEX };
        VkVertexInputAttributeDescription a2[2] = {
            { 0, 0, VK_FORMAT_R32G32_SFLOAT, 0 },
            { 1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 8 },
        };
        VkPipelineVertexInputStateCreateInfo vi2 = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, NULL, 0, 1, &b2, 2, a2 };
        VkPipelineVertexInputStateCreateInfo vi0 = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
        VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE };

        VkViewport scene_vp = flip_y ? (VkViewport){ 0, (float)H, (float)W, -(float)H, 0, 1 }
                                     : (VkViewport){ 0, 0, (float)W, (float)H, 0, 1 };
        VkRect2D scene_sc = { {0, 0}, {W, H} };
        VkViewport sh_vp = { 0, 0, (float)SHADOW_SZ, (float)SHADOW_SZ, 0, 1 };
        VkRect2D sh_sc = { {0, 0}, {SHADOW_SZ, SHADOW_SZ} };

        VkPipelineViewportStateCreateInfo vps_dyn  = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, NULL, 1, NULL };
        VkPipelineViewportStateCreateInfo vps_stat = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, &scene_vp, 1, &scene_sc };
        VkPipelineViewportStateCreateInfo vps_sh   = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, &sh_vp, 1, &sh_sc };

        VkDynamicState ds_both[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        if (with_count) {
            vps_dyn.viewportCount = vps_dyn.scissorCount = 0;
            ds_both[0] = VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT;
            ds_both[1] = VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT;
        }
        VkPipelineDynamicStateCreateInfo dyn_both = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, NULL, 0, 2, ds_both };
        VkPipelineDynamicStateCreateInfo dyn_none = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, NULL, 0, 0, NULL };

        VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
        rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0, VK_SAMPLE_COUNT_1_BIT };
        VkPipelineColorBlendAttachmentState ba[2] = { {0}, {0} };
        ba[0].colorWriteMask = 0xF; ba[1].colorWriteMask = 0xF;
        VkPipelineColorBlendStateCreateInfo cb0 = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, VK_FALSE, VK_LOGIC_OP_COPY, 0, NULL };
        VkPipelineColorBlendStateCreateInfo cb1 = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, ba };
        VkPipelineColorBlendStateCreateInfo cb2 = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, VK_FALSE, VK_LOGIC_OP_COPY, 2, ba };

        VkPipelineDepthStencilStateCreateInfo d_write = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
        d_write.depthTestEnable = VK_TRUE; d_write.depthWriteEnable = VK_TRUE; d_write.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        VkPipelineDepthStencilStateCreateInfo d_equal = d_write;
        d_equal.depthWriteEnable = VK_FALSE; d_equal.depthCompareOp = VK_COMPARE_OP_EQUAL;
        VkPipelineDepthStencilStateCreateInfo d_zsort = d_write;
        d_zsort.depthWriteEnable = VK_FALSE; d_zsort.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        VkPipelineDepthStencilStateCreateInfo d_off = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };

        VkPipelineShaderStageCreateInfo st_gv[1] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, sm_gv, "main", NULL } };
        VkPipelineShaderStageCreateInfo st_g[2]  = { st_gv[0], { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, sm_gf, "main", NULL } };
        VkPipelineShaderStageCreateInfo st_d[2]  = {
            { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, sm_dv, "main", NULL },
            { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, sm_df, "main", NULL },
        };
        VkPipelineShaderStageCreateInfo st_hs[2] = {
            { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, sm_hv, "main", NULL },
            { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, sm_hf, "main", NULL },
        };
        VkPipelineShaderStageCreateInfo st_hl[2] = { st_hs[0], { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, sm_hl, "main", NULL } };

        VkGraphicsPipelineCreateInfo gp = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
        gp.pInputAssemblyState = &ia; gp.pRasterizationState = &rs; gp.pMultisampleState = &ms;

        /* Shadow */
        gp.stageCount = 1; gp.pStages = st_gv; gp.pVertexInputState = &vi3;
        gp.pViewportState = use_static_vp ? &vps_sh : &vps_dyn; gp.pDynamicState = use_static_vp ? &dyn_none : &dyn_both;
        gp.pDepthStencilState = &d_write; gp.pColorBlendState = &cb0; gp.layout = pl_geom; gp.renderPass = rp_shadow;
        VK_CHECK(p_vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, NULL, &pipe_shadow));

        /* Depth prepass */
        gp.pViewportState = use_static_vp ? &vps_stat : &vps_dyn; gp.pDynamicState = use_static_vp ? &dyn_none : &dyn_both;
        gp.renderPass = rp_prepass;
        VK_CHECK(p_vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, NULL, &pipe_prepass));

        /* Main opaque G-buffer (depthCompare=EQUAL!) */
        gp.stageCount = 2; gp.pStages = st_g; gp.pDepthStencilState = &d_equal; gp.pColorBlendState = &cb2; gp.renderPass = rp_gbuf;
        VkPipelineRenderingCreateInfo render = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
        if (dynamic) {
            render.colorAttachmentCount = 2;
            render.pColorAttachmentFormats = gbuffer_formats;
            render.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
            gp.pNext = &render;
            gp.renderPass = VK_NULL_HANDLE;
        }
        VK_CHECK(p_vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, NULL, &pipe_opaque));

        /* Main alpha-cutout G-buffer (depthWrite=TRUE, LEQUAL) */
        gp.pDepthStencilState = &d_write;
        VK_CHECK(p_vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, NULL, &pipe_cutout));

        /* Same-pass HUD (depth OFF) */
        gp.pStages = st_hs; gp.pVertexInputState = &vi2; gp.pDepthStencilState = &d_off; gp.layout = pl_hud;
        VK_CHECK(p_vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, NULL, &pipe_hud_same_nd));

        /* Same-pass Z-sorted HUD (depthTest=ON, depthWrite=OFF, w=1.0) */
        gp.pDepthStencilState = &d_zsort;
        VK_CHECK(p_vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, NULL, &pipe_hud_same_zs));

        /* Fullscreen deferred lighting (3-vertex triangle, no depth) */
        gp.pNext = NULL;
        gp.pStages = st_d; gp.pVertexInputState = &vi0; gp.pDepthStencilState = &d_off; gp.pColorBlendState = &cb1; gp.layout = pl_def; gp.renderPass = rp_def;
        VK_CHECK(p_vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, NULL, &pipe_def));

        /* Separate-pass LDR HUD */
        gp.pStages = st_hl; gp.pVertexInputState = &vi2; gp.layout = pl_hud; gp.renderPass = rp_hud;
        VK_CHECK(p_vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, NULL, &pipe_hud_ldr));
    }

    FILE *fout = out_path ? fopen(out_path, "wb") : NULL;
    if (out_path && !fout) { fprintf(stderr, "cannot open %s\n", out_path); return 1; }
    uint8_t *down_buf = (ssaa > 1) ? (uint8_t *)malloc((size_t)out_w * out_h * 4) : NULL;

    /* Shadow light VP (fixed orthographic sun from upper-left-front) */
    v3 light_dir = v3_norm((v3){ 0.45f, 0.72f, 0.52f });
    mat4 light_view = m4_lookat((v3){ light_dir.x*9.0f, light_dir.y*9.0f, light_dir.z*9.0f }, (v3){ -1.5f, 0.2f, -0.5f }, (v3){ 0, 1, 0 });
    mat4 light_proj = m4_ortho(-5.5f, 5.5f, -5.5f, 5.5f, 1.0f, 22.0f, 0);
    mat4 light_vp = m4_mul(light_proj, light_view);

    float aspect = (float)W / (float)H;
    int tex_uploaded = 0;
    uint32_t border_black_total = 0;

    for (uint32_t f = 0; f < frames; f++) {
        /* Camera trajectory */
        float yaw = 0.0f;
        if (!strcmp(scene, "pan_slow")) {
            /* ~0.35 px/frame at 540p (0.00058 rad/frame) */
            yaw = ((float)f - 12.0f) * 0.00058f;
        } else if (!strcmp(scene, "turn_fast")) {
            yaw = ((float)f - 12.0f) * 0.0065f;
        } else if (!strcmp(scene, "pan_stop")) {
            /* Move for frames 0..11, then freeze dead still for frames 12..23! */
            float t = (f < 12) ? (float)f : 11.0f;
            yaw = (t - 11.0f) * 0.00095f;
        }
        v3 eye = { 0.0f, 1.25f, 5.20f };
        v3 at  = { eye.x + sinf(yaw) * 5.2f, 1.25f, eye.z - cosf(yaw) * 5.2f };
        mat4 view = m4_lookat(eye, at, (v3){ 0, 1, 0 });
        mat4 proj = is_ortho ? m4_ortho(-4.35f, 4.35f, -2.45f, 2.45f, 0.2f, 30.0f, flip_y)
                             : m4_persp(50.0f, aspect, 0.2f, 50.0f, flip_y);
        mat4 vp = m4_mul(proj, view);
        mat4 inv_vp = m4_inv(vp);

        VK_CHECK(p_vkResetCommandBuffer(cb, 0));
        VkCommandBufferBeginInfo cbbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        VK_CHECK(p_vkBeginCommandBuffer(cb, &cbbi));

        if (!tex_uploaded) {
            img_barrier(cb, tex_img.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                        0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkBufferImageCopy bic = { 0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0,0,0}, {TEX_SZ, TEX_SZ, 1} };
            p_vkCmdCopyBufferToImage(cb, tex_stage.buf, tex_img.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);
            img_barrier(cb, tex_img.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            tex_uploaded = 1;
        }

        if (has_ts) {
            p_vkCmdResetQueryPool(cb, ts_pool, 0, 2);
            p_vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, ts_pool, 0);
        }
        VkViewport scene_vp = flip_y ? (VkViewport){ 0, (float)H, (float)W, -(float)H, 0, 1 }
                                     : (VkViewport){ 0, 0, (float)W, (float)H, 0, 1 };
        VkRect2D scene_sc = { {0, 0}, {W, H} };
        VkDeviceSize zoff = 0;

        if (!is_menu) {
            /* Pass 1: Shadow Map (1024x1024) */
            VkClearValue dclr = {0}; dclr.depthStencil.depth = 1.0f;
            VkRenderPassBeginInfo rpbi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rp_shadow, fb_shadow, {{0,0},{SHADOW_SZ,SHADOW_SZ}}, 1, &dclr };
            p_vkCmdBeginRenderPass(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
            p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_shadow);
            if (!use_static_vp) {
                VkViewport svp = { 0, 0, (float)SHADOW_SZ, (float)SHADOW_SZ, 0, 1 };
                VkRect2D ssc = { {0,0}, {SHADOW_SZ, SHADOW_SZ} };
                set_view(cb, with_count, &svp, &ssc);
            }
            struct { mat4 m; uint32_t id; } pc_s = { light_vp, 3 };
            p_vkCmdPushConstants(cb, pl_geom, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc_s), &pc_s);
            p_vkCmdBindVertexBuffers(cb, 0, 1, &vb_lit.buf, &zoff);
            p_vkCmdDraw(cb, m_lit.n, 1, 0, 0);
            p_vkCmdEndRenderPass(cb);

            /* Pass 2: Depth Prepass (opaque 3D geometry) */
            rpbi.renderPass = rp_prepass; rpbi.framebuffer = fb_prepass; rpbi.renderArea = scene_sc;
            p_vkCmdBeginRenderPass(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
            p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_prepass);
            if (!use_static_vp) set_view(cb, with_count, &scene_vp, &scene_sc);
            struct { mat4 m; uint32_t id; } pc_g = { vp, 0 };
            p_vkCmdPushConstants(cb, pl_geom, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc_g), &pc_g);
            p_vkCmdBindVertexBuffers(cb, 0, 1, &vb_wires.buf, &zoff); p_vkCmdDraw(cb, m_wires.n, 1, 0, 0);
            p_vkCmdBindVertexBuffers(cb, 0, 1, &vb_wall.buf,  &zoff); p_vkCmdDraw(cb, m_wall.n,  1, 0, 0);
            p_vkCmdBindVertexBuffers(cb, 0, 1, &vb_lit.buf,   &zoff); p_vkCmdDraw(cb, m_lit.n,   1, 0, 0);
            p_vkCmdEndRenderPass(cb);

            /* Pass 3: HDR G-Buffer Pass (+ same-pass 2D HUD) — inline OR secondary CB (DXVK tiler mode) */
            VkClearValue gclrs[3] = {0};
            gclrs[0].color.float32[0] = 0; gclrs[1].color.float32[3] = 1.0f; gclrs[2].depthStencil.depth = 1.0f;
            rpbi.renderPass = rp_gbuf; rpbi.framebuffer = fb_gbuf; rpbi.clearValueCount = 3; rpbi.pClearValues = gclrs;

            VkCommandBuffer rec = cb;
            const struct img_res *targets[2] = { &img_albedo, &img_normal };
            if (dynamic) begin_gbuffer(cb, targets, &img_depth, scene_sc, gclrs, use_secondary);
            else p_vkCmdBeginRenderPass(cb, &rpbi, use_secondary ?
                    VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS : VK_SUBPASS_CONTENTS_INLINE);
            if (use_secondary) {
                VK_CHECK(p_vkResetCommandBuffer(sec_cb, 0));
                VkCommandBufferInheritanceInfo ii = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO, NULL, rp_gbuf, 0, fb_gbuf };
                VkCommandBufferInheritanceRenderingInfo ir = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_RENDERING_INFO };
                if (dynamic) {
                    ir.colorAttachmentCount = 2;
                    ir.pColorAttachmentFormats = gbuffer_formats;
                    ir.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
                    ir.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
                    ii.renderPass = VK_NULL_HANDLE;
                    ii.framebuffer = VK_NULL_HANDLE;
                    ii.pNext = &ir;
                }
                VkCommandBufferBeginInfo sbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL,
                                                 VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT, &ii };
                VK_CHECK(p_vkBeginCommandBuffer(sec_cb, &sbi));
                rec = sec_cb;
            }

            if (!use_static_vp && !reuse_vp) set_view(rec, with_count, &scene_vp, &scene_sc);
            p_vkCmdBindDescriptorSets(rec, VK_PIPELINE_BIND_POINT_GRAPHICS, pl_geom, 0, 1, &ds_geom, 0, NULL);

            /* Opaque geometry with depthCompare = EQUAL (verifies prepass alignment!) */
            p_vkCmdBindPipeline(rec, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_opaque);
            pc_g.id = 0; p_vkCmdPushConstants(rec, pl_geom, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc_g), &pc_g);
            p_vkCmdBindVertexBuffers(rec, 0, 1, &vb_wires.buf, &zoff); p_vkCmdDraw(rec, m_wires.n, 1, 0, 0);
            pc_g.id = 1; p_vkCmdPushConstants(rec, pl_geom, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc_g), &pc_g);
            p_vkCmdBindVertexBuffers(rec, 0, 1, &vb_wall.buf,  &zoff); p_vkCmdDraw(rec, m_wall.n,  1, 0, 0);
            pc_g.id = 3; p_vkCmdPushConstants(rec, pl_geom, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc_g), &pc_g);
            p_vkCmdBindVertexBuffers(rec, 0, 1, &vb_lit.buf,   &zoff); p_vkCmdDraw(rec, m_lit.n,   1, 0, 0);

            /* Alpha-cutout chainlink (depthWrite=TRUE, LEQUAL) */
            p_vkCmdBindPipeline(rec, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_cutout);
            pc_g.id = 2; p_vkCmdPushConstants(rec, pl_geom, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc_g), &pc_g);
            p_vkCmdBindVertexBuffers(rec, 0, 1, &vb_cutout.buf, &zoff); p_vkCmdDraw(rec, m_cutout.n, 1, 0, 0);

            /* Same-pass 2D HUD (depth OFF) + Z-sorted 2D HUD (depthTest ON, w=1.0) */
            float hpc[4] = { 1.0f / (float)W, 1.0f / (float)H, flip_y ? 1.0f : 0.0f, 0.0f };
            p_vkCmdPushConstants(rec, pl_hud, VK_SHADER_STAGE_VERTEX_BIT, 0, 16, hpc);
            p_vkCmdBindPipeline(rec, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_hud_same_nd);
            p_vkCmdBindVertexBuffers(rec, 0, 1, &vb_h1.buf, &zoff); p_vkCmdDraw(rec, h_same_nodepth.n, 1, 0, 0);
            p_vkCmdBindPipeline(rec, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_hud_same_zs);
            p_vkCmdBindVertexBuffers(rec, 0, 1, &vb_h2.buf, &zoff); p_vkCmdDraw(rec, h_same_zsort.n, 1, 0, 0);

            if (use_secondary) {
                VK_CHECK(p_vkEndCommandBuffer(sec_cb));
                p_vkCmdExecuteCommands(cb, 1, &sec_cb);
            }
            if (dynamic) end_gbuffer(cb, targets, &img_depth);
            else p_vkCmdEndRenderPass(cb);

            /* Pass 4: Fullscreen Deferred Lighting + Shadow Lookup (3-vertex triangle w=1.0) */
            VkClearValue cclr = {0};
            rpbi.renderPass = rp_def; rpbi.framebuffer = fb_final; rpbi.clearValueCount = 1; rpbi.pClearValues = &cclr;
            p_vkCmdBeginRenderPass(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
            p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_def);
            if (!use_static_vp && !reuse_vp) set_view(cb, with_count, &scene_vp, &scene_sc);
            p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl_def, 0, 1, &ds_def, 0, NULL);
            struct { mat4 inv_vp, light_vp; float ldir[4]; } dpc = { inv_vp, light_vp, { light_dir.x, light_dir.y, light_dir.z, flip_y ? 1.0f : 0.0f } };
            p_vkCmdPushConstants(cb, pl_def, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(dpc), &dpc);
            p_vkCmdDraw(cb, 3, 1, 0, 0);
            p_vkCmdEndRenderPass(cb);

            /* Pass 5: Separate-pass LDR 2D HUD */
            rpbi.renderPass = rp_hud; rpbi.framebuffer = fb_final; rpbi.clearValueCount = 0; rpbi.pClearValues = NULL;
            p_vkCmdBeginRenderPass(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
            p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_hud_ldr);
            if (!use_static_vp && !reuse_vp) set_view(cb, with_count, &scene_vp, &scene_sc);
            p_vkCmdPushConstants(cb, pl_hud, VK_SHADER_STAGE_VERTEX_BIT, 0, 16, hpc);
            p_vkCmdBindVertexBuffers(cb, 0, 1, &vb_h3.buf, &zoff); p_vkCmdDraw(cb, h_sep_ldr.n, 1, 0, 0);
            p_vkCmdEndRenderPass(cb);
        } else {
            /* 2D Menu scene: only Pass 4 clear + Pass 5 2D menu */
            VkClearValue cclr = {0};
            VkRenderPassBeginInfo rpbi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, rp_def, fb_final, scene_sc, 1, &cclr };
            p_vkCmdBeginRenderPass(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
            p_vkCmdEndRenderPass(cb);
            rpbi.renderPass = rp_hud; rpbi.clearValueCount = 0; rpbi.pClearValues = NULL;
            p_vkCmdBeginRenderPass(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
            p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_hud_ldr);
            if (!use_static_vp) set_view(cb, with_count, &scene_vp, &scene_sc);
            float hpc[4] = { 1.0f / (float)W, 1.0f / (float)H, flip_y ? 1.0f : 0.0f, 0.0f };
            p_vkCmdPushConstants(cb, pl_hud, VK_SHADER_STAGE_VERTEX_BIT, 0, 16, hpc);
            p_vkCmdBindVertexBuffers(cb, 0, 1, &vb_menu.buf, &zoff); p_vkCmdDraw(cb, h_menu.n, 1, 0, 0);
            p_vkCmdEndRenderPass(cb);
        }

        if (has_ts) p_vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, ts_pool, 1);
        /* Copy final image to readback buffer */
        VkBufferImageCopy rbc = { 0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0,0,0}, {W, H, 1} };
        p_vkCmdCopyImageToBuffer(cb, img_final.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buf, 1, &rbc);
        VkMemoryBarrier host = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL,
                                 VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT };
        p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,
                               1, &host, 0, NULL, 0, NULL);
        VK_CHECK(p_vkEndCommandBuffer(cb));

        if (submit2) {
            VkCommandBufferSubmitInfo command = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, NULL, cb, 0 };
            VkSubmitInfo2 si = { VK_STRUCTURE_TYPE_SUBMIT_INFO_2, NULL, 0, 0, NULL, 1, &command, 0, NULL };
            VK_CHECK(p_vkQueueSubmit2(queue, 1, &si, VK_NULL_HANDLE));
        } else {
            VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 1, &cb, 0, NULL };
            VK_CHECK(p_vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE));
        }
        VK_CHECK(p_vkQueueWaitIdle(queue));
        if (has_ts && gpu_ms_arr) {
            uint64_t ts[2] = {0, 0};
            if (p_vkGetQueryPoolResults(dev, ts_pool, 0, 2, sizeof(ts), ts, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS && ts[1] >= ts[0]) {
                gpu_ms_arr[gpu_ms_cnt++] = (double)(ts[1] - ts[0]) * (double)props.limits.timestampPeriod * 1e-6;
            }
        }

        /* Border seam check: count pure-black (0,0,0) pixels on the 1-px outer border */
        const uint8_t *px = (const uint8_t *)readback.mapped;
        for (uint32_t x = 0; x < W; x++) {
            const uint8_t *t = px + x * 4, *b = px + ((size_t)(H - 1) * W + x) * 4;
            if (t[0] == 0 && t[1] == 0 && t[2] == 0) border_black_total++;
            if (b[0] == 0 && b[1] == 0 && b[2] == 0) border_black_total++;
        }
        for (uint32_t y = 0; y < H; y++) {
            const uint8_t *l = px + ((size_t)y * W) * 4, *r_ = px + ((size_t)y * W + (W - 1)) * 4;
            if (l[0] == 0 && l[1] == 0 && l[2] == 0) border_black_total++;
            if (r_[0] == 0 && r_[1] == 0 && r_[2] == 0) border_black_total++;
        }

        if (fout) {
            if (ssaa == 1) {
                fwrite(px, 1, (size_t)W * H * 4, fout);
            } else {
                /* Box-average ssaa x ssaa blocks in display RGB (matches ZeroSR's 4K->1080p truth.rgba convention) */
                uint32_t n2 = ssaa * ssaa;
                for (uint32_t oy = 0; oy < out_h; oy++) {
                    for (uint32_t ox = 0; ox < out_w; ox++) {
                        uint32_t sr = 0, sg = 0, sb = 0;
                        for (uint32_t dy = 0; dy < ssaa; dy++)
                            for (uint32_t dx = 0; dx < ssaa; dx++) {
                                const uint8_t *q = px + ((size_t)(oy * ssaa + dy) * W + (ox * ssaa + dx)) * 4;
                                sr += q[0]; sg += q[1]; sb += q[2];
                            }
                        uint8_t *o = down_buf + ((size_t)oy * out_w + ox) * 4;
                        o[0] = (uint8_t)((sr + n2/2) / n2);
                        o[1] = (uint8_t)((sg + n2/2) / n2);
                        o[2] = (uint8_t)((sb + n2/2) / n2);
                        o[3] = 255;
                    }
                }
                fwrite(down_buf, 1, (size_t)out_w * out_h * 4, fout);
            }
        }
    }

    int output_error = fout && ferror(fout);
    if (fout && fclose(fout)) output_error = 1;
    free(down_buf);
    if (gpu_ms_cnt > 1 && gpu_ms_arr) {
        /* Drop warmup frame 0; compute mean and median */
        uint32_t m = gpu_ms_cnt - 1;
        double *vals = gpu_ms_arr + 1, sum = 0.0;
        for (uint32_t i = 0; i < m; i++) sum += vals[i];
        for (uint32_t i = 0; i < m; i++)
            for (uint32_t j = i + 1; j < m; j++)
                if (vals[j] < vals[i]) { double t = vals[i]; vals[i] = vals[j]; vals[j] = t; }
        printf("harness GPU time (%u warm frames): mean=%.3f ms median=%.3f ms min=%.3f ms max=%.3f ms\n",
               m, sum / (double)m, vals[m / 2], vals[0], vals[m - 1]);
    }
    free(gpu_ms_arr);
    /* Each test exits with all work complete. Keep a live validation layer
     * useful even when this executable is run for just one frame. */
    p_vkDestroyCommandPool(dev, pool, NULL);
    if (ts_pool) p_vkDestroyQueryPool(dev, ts_pool, NULL);
    const VkPipeline pipes[] = {pipe_shadow, pipe_prepass, pipe_opaque, pipe_cutout, pipe_def,
                                pipe_hud_same_nd, pipe_hud_same_zs, pipe_hud_ldr};
    const VkShaderModule shaders[] = {sm_gv, sm_gf, sm_dv, sm_df, sm_hv, sm_hf, sm_hl};
    const VkFramebuffer fbs[] = {fb_shadow, fb_prepass, fb_gbuf, fb_final};
    const VkRenderPass passes[] = {rp_shadow, rp_prepass, rp_gbuf, rp_def, rp_hud};
    const VkPipelineLayout layouts[] = {pl_geom, pl_def, pl_hud};
    const struct img_res imgs[] = {tex_img, img_shadow, img_depth, img_albedo, img_normal, img_final};
    const struct buf_res bufs[] = {vb_wires, vb_wall, vb_cutout, vb_lit, vb_h1, vb_h2, vb_h3,
                                   vb_menu, tex_stage, readback};
#define DESTROY_ALL(type, a) for (size_t n = 0; n < sizeof(a) / sizeof((a)[0]); n++) p_vkDestroy##type(dev, (a)[n], NULL)
    DESTROY_ALL(Pipeline, pipes);
    DESTROY_ALL(ShaderModule, shaders);
    DESTROY_ALL(Framebuffer, fbs);
    DESTROY_ALL(RenderPass, passes);
    DESTROY_ALL(PipelineLayout, layouts);
#undef DESTROY_ALL
    p_vkDestroyDescriptorPool(dev, dpool, NULL);
    p_vkDestroyDescriptorSetLayout(dev, dsl_geom, NULL);
    p_vkDestroyDescriptorSetLayout(dev, dsl_def, NULL);
    p_vkDestroySampler(dev, samp_nearest, NULL);
    p_vkDestroySampler(dev, samp_tex, NULL);
    for (size_t i = 0; i < sizeof(imgs) / sizeof(imgs[0]); i++) {
        p_vkDestroyImageView(dev, imgs[i].view, NULL);
        p_vkDestroyImage(dev, imgs[i].img, NULL);
        p_vkFreeMemory(dev, imgs[i].mem, NULL);
    }
    for (size_t i = 0; i < sizeof(bufs) / sizeof(bufs[0]); i++) {
        if (bufs[i].mapped) p_vkUnmapMemory(dev, bufs[i].mem);
        p_vkDestroyBuffer(dev, bufs[i].buf, NULL);
        p_vkFreeMemory(dev, bufs[i].mem, NULL);
    }
    free(m_wires.v); free(m_wall.v); free(m_cutout.v); free(m_lit.v);
    free(h_same_nodepth.v); free(h_same_zsort.v); free(h_sep_ldr.v); free(h_menu.v);
    free(qps); free(pds);
    p_vkDestroyDevice(dev, NULL);
    p_vkDestroyInstance(inst, NULL);
    if (output_error) { fprintf(stderr, "cannot write output\n"); return 1; }
    printf("harness DONE: %u frames written, border_black_pixels=%u\n", frames, border_black_total);
    return 0;
}
