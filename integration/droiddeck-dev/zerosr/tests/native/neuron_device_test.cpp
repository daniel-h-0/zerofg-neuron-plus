// Neuron+ on a real Android device: the compositor's own backend, the real
// worker and the installed Vulkan driver (or Turnip, with ZEROFG_TURNIP).
//
// The planes are read from a CPU mapping of the allocation the NPU maps, right
// before and after each pair. So these are separate, exact comparisons:
//   in      what the GPU put into an input plane, against the same commands
//           on an ordinary image;
//   out     what the GPU showed from a generated plane, against the same
//           commands on an ordinary image that holds the plane's mapped bytes;
//   npu     the worker's answers, against a new worker fed the same inputs by
//           the CPU alone.
// A wrong stride, tiling, cache or ownership step fails at least one of them.
// The ordinary images make no claim about the fit's geometry or its filter:
// suite/neuron_fit_vk_test.cpp checks those against a CPU model.
#define VK_NO_PROTOTYPES
#include "device.hpp"
#include "launch.hpp"
#include "inline.h"
#include <atomic>
#include <cstdarg>
#include <map>

static int start_owner(uint32_t height);
static int tapped_generate(zfn_session *s, const zfn_pair *p);
#define ZERO_START_HVX start_owner
#define zfn_generate tapped_generate
#define JSR_CONF_PATH "neuron_device_test.conf"
extern "C" {
#include "framegen_bridge.h"
#define VKP_NEURON_BLIT 1
int vkp_pass_neuron_blit(VkCommandBuffer, const VkImage *, const VkImage *, uint32_t, uint32_t, uint32_t);
}
#include "../../compositor/framegen_neuron.cpp"
#undef zfn_generate

using Pixels = std::vector<uint32_t>;
using zr::link::differing;
static zr::link::TestDevice *dev;
static VkCommandPool pool;
static VkCommandBuffer input;
static std::vector<VkFence> fences;
static std::string owners[2];
static std::unique_ptr<zr::link::Child> child;
static std::string last_log;
static unsigned failures;

static int start_owner(uint32_t height) {
    const auto &owner = owners[height == 1080];
    const auto path = owner.substr(0, owner.rfind('/')) + ";/vendor/dsp/cdsp;/vendor/lib/rfsa/adsp;/dsp";
    setenv("ADSP_LIBRARY_PATH", path.c_str(), 1);
    child = std::make_unique<zr::link::Child>();  // reaps the one before
    return child->start(owner.c_str());
}

// ── What the NPU saw ────────────────────────────────────────────────────────
struct Pair {
    zfn_pair call{};
    Pixels out[ZFN_OUTPUTS];
    double ms = 0;
};
static std::map<uint64_t, Pixels> inputs;  // by content id
static std::vector<Pair> answers;
static int plane_fd[ZFN_SLOTS];
static std::atomic<unsigned> changed{0};  // inputs that differ between two pairs

static void map_planes(zfn_session *s, size_t pixels, size_t row) {
    for (int i = 0; i < ZFN_SLOTS; ++i) {
        plane_fd[i] = extract_ahb_dmabuf_fd(zfn_image(s, i), off_t(pixels * 4), off_t(pixels * 4 + row * 128), nullptr);
        check(plane_fd[i] >= 0, "plane descriptor");
    }
}
static void unmap_planes() {
    for (int fd : plane_fd) close(fd);
}
static int tapped_generate(zfn_session *s, const zfn_pair *p) {
    const size_t pixels = size_t(g_sess_w) * g_sess_h;
    for (auto [slot, id] : {std::pair{p->a, p->a_id}, std::pair{p->b, p->b_id}}) {
        auto now = zr::link::plane_read(plane_fd[slot], pixels);
        auto [it, fresh] = inputs.try_emplace(id, now);
        if (!fresh && differing(it->second, now)) ++changed;
    }
    Pair pair;
    pair.call = *p;
    const double t = now_ms();
    const int rc = zfn_generate(s, p);
    pair.ms = now_ms() - t;
    if (rc == ZFN_OK)
        for (uint32_t k = 0; k < p->count; ++k) pair.out[k] = zr::link::plane_read(plane_fd[p->output[k]], pixels);
    answers.push_back(std::move(pair));
    return rc;
}

// ── DroidDeck's side of the boundary ────────────────────────────────────────
static VkCommandBuffer begin() {
    VkCommandBuffer cmd{};
    VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    a.commandPool = pool;
    a.commandBufferCount = 1;
    VK(dev->g.vkAllocateCommandBuffers(g_dev, &a, &cmd));
    VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK(dev->g.vkBeginCommandBuffer(cmd, &b));
    return cmd;
}
static void full_barrier(VkCommandBuffer cmd) {
    VkMemoryBarrier m{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    m.srcAccessMask = m.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    dev->g.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &m,
                                0, nullptr, 0, nullptr);
}
static VkFence submit(VkCommandBuffer cmd) {
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence{};
    VK(dev->g.vkCreateFence(g_dev, &fi, nullptr, &fence));
    fences.push_back(fence);
    VK(dev->g.vkEndCommandBuffer(cmd));
    VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    s.commandBufferCount = 1;
    s.pCommandBuffers = &cmd;
    VK(dev->g.vkQueueSubmit(g_queue, 1, &s, fence));
    return fence;
}
static void submit_wait(VkCommandBuffer cmd) {
    const VkFence fence = submit(cmd);
    VK(dev->g.vkWaitForFences(g_dev, 1, &fence, VK_TRUE, 3000000000ull));
}

static unsigned direct_blits;
extern "C" {
// As the queued layer pass does it: borrow the planes for one recording.
int vkp_pass_neuron_blit(VkCommandBuffer cmd, const VkImage *ring, const VkImage *planes, uint32_t count, uint32_t w,
                         uint32_t h) {
    VkImageMemoryBarrier b[ZFN_OUTPUTS];
    for (uint32_t i = 0; i < count; ++i) b[i] = linear_owner_barrier(planes[i], true, VK_ACCESS_TRANSFER_READ_BIT);
    dev->g.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr,
                                0, nullptr, count, b);
    VkImageBlit r{};
    r.srcSubresource = r.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    r.srcOffsets[1] = r.dstOffsets[1] = {int32_t(w), int32_t(h), 1};
    for (uint32_t i = 0; i < count; ++i)
        g_nvk.CmdBlitImage(cmd, planes[i], VK_IMAGE_LAYOUT_GENERAL, ring[i], VK_IMAGE_LAYOUT_GENERAL, 1, &r,
                           VK_FILTER_LINEAR);
    for (uint32_t i = 0; i < count; ++i) b[i] = linear_owner_barrier(planes[i], false, VK_ACCESS_TRANSFER_READ_BIT);
    dev->g.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr,
                                0, nullptr, count, b);
    ++direct_blits;
    return 1;
}
VkFence vkp_pass_queue_neuron(VkFence *fold) {
    *fold = VK_NULL_HANDLE;
    return submit(input);
}
int vkp_completion_unknown() { return 0; }
int vkp_framegen_wait_idle() { return dev->g.vkDeviceWaitIdle(g_dev) == VK_SUCCESS; }
int vkp_queue_supported() { return 1; }
int vkp_pass_can_queue() { return 1; }
void vkp_effects_forget_image(VkImage) {}
int jsr_feedback_arm(VkCommandBuffer) { return 0; }
void jsr_feedback_ready(uint64_t, uint64_t) {}
uint64_t jsr_pair_claim(VkCommandBuffer, uint64_t *display) {
    static uint64_t n;
    *display = ++n;
    return 0;
}
void jsr_pair_complete(uint64_t, int, uint64_t) {}
void jsr_before_generation(uint64_t) {}
void droiddeck_log(const char *, const char *fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    last_log = line;
    printf("  log: %s\n", line);
}
}

// ── Ordinary images ─────────────────────────────────────────────────────────
static void upload(VkImage image, uint32_t w, uint32_t h, const Buffer &io, const Pixels &px) {
    memcpy(io.data, px.data(), px.size() * 4);
    auto cmd = begin();
    full_barrier(cmd);
    VkBufferImageCopy c{};
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.imageExtent = {w, h, 1};
    dev->g.vkCmdCopyBufferToImage(cmd, io.buffer, image, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
    full_barrier(cmd);
    submit_wait(cmd);
}
static Pixels readback(VkImage image, uint32_t w, uint32_t h, const Buffer &io) {
    auto cmd = begin();
    full_barrier(cmd);
    VkBufferImageCopy c{};
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.imageExtent = {w, h, 1};
    dev->g.vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_GENERAL, io.buffer, 1, &c);
    full_barrier(cmd);
    submit_wait(cmd);
    auto *p = reinterpret_cast<const uint32_t *>(io.data);
    return {p, p + size_t(w) * h};
}
// A textured pan. Nothing in it repeats within the worker's search range.
static Pixels picture(uint32_t w, uint32_t h, unsigned shift) {
    Pixels px(size_t(w) * h);
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            uint32_t a = ((x + shift) / 6) * 337u + (y / 6) * 919u;
            a ^= a >> 13;
            a *= 0x9e3779b1u;
            px[size_t(y) * w + x] = 0xff000000u | (a & 0xe0e0e0u) | (((x + shift) * 11u + y * 17u) & 31u) * 0x10101u;
        }
    return px;
}

// ── One session ─────────────────────────────────────────────────────────────
struct Case { uint32_t w, h; int fit, canvas, route, blit; const char *note; };
constexpr unsigned kFrames = 6;

static size_t replay(uint32_t w, uint32_t h) {
    zfn_options opts{int32_t(w), int32_t(h), g_conf_neuron_mode, g_conf_neuron_workers, g_conf_neuron_corner};
    zfn_session *s{};
    check(zfn_open_cached(&s, start_owner(h), &opts, ZFN_CACHE_DEFAULT) == ZFN_OK && s, "second worker");
    map_planes(s, size_t(w) * h, size_t(w) * 4);
    size_t bad = 0;
    uint64_t last = 0;
    for (const auto &p : answers) {
        if (p.call.a_id != last) zr::link::plane_write(plane_fd[p.call.a], inputs.at(p.call.a_id));
        zr::link::plane_write(plane_fd[p.call.b], inputs.at(p.call.b_id));
        last = p.call.b_id;
        check(zfn_generate(s, &p.call) == ZFN_OK, "CPU-fed pair");
        for (uint32_t k = 0; k < p.call.count; ++k)
            bad += differing(p.out[k], zr::link::plane_read(plane_fd[p.call.output[k]], size_t(w) * h));
    }
    unmap_planes();
    check(zfn_close(s) == ZFN_OK, "second worker's close");
    return bad;
}

static void run(const Case &k) {
    g_conf_fit = k.fit;
    g_conf_fit_canvas = k.canvas;
    g_conf_fit_route = k.route;
    g_conf_blit = k.blit;
    g_conf_fit_time = !k.blit;  // the timed copies and the direct blit exclude each other
    g_last_try_ms = 0;
    inputs.clear();
    answers.clear();
    changed = direct_blits = 0;
    check(fge_neuron_start(), "backend start");
    fge_neuron_configure(4, 120);
    double t = now_ms();
    while (fge_neuron_prepare(k.w, k.h, VK_FORMAT_R8G8B8A8_UNORM) && fge_neuron_session_state() != FGE_NEURON_READY &&
           now_ms() - t < 8000) usleep(200);
    const double open_ms = now_ms() - t;
    check(g_sess && fge_neuron_session_state() == FGE_NEURON_READY, "session");
    const uint32_t cw = g_sess_w, ch = g_sess_h;
    const char *import = g_import == neuron_ahb::Import::ahb ? "ahb" : "dmabuf";
    double proof_ms = 0;
    if (g_import == neuron_ahb::Import::ahb) {
        t = now_ms();
        check(prove_ahb_rows(cw, ch), "layout check, repeated");
        proof_ms = now_ms() - t;
    }
    map_planes(g_sess, size_t(cw) * ch, size_t(cw) * 4);

    Gpu &g = dev->g;
    const Buffer io = g.buffer(size_t(std::max(k.w, cw)) * std::max(k.h, ch) * 4);
    auto make = [&](uint32_t w, uint32_t h) {
        g.begin();
        auto image = g.image(w, h, Gpu::format, false);
        g.submit();
        return image.image;
    };
    const VkImage source = make(k.w, k.h), canvas = make(cw, ch), frame = make(k.w, k.h);
    VkImage shown[ZFN_OUTPUTS];
    for (auto &s : shown) s = make(k.w, k.h);

    size_t in_bad = 0, out_bad = 0, real_bad = 0, trivial = 0;
    unsigned generated = 0;
    uint64_t serial = 0;
    for (unsigned f = 0; f < kFrames; ++f) {
        const Pixels px = picture(k.w, k.h, 4 * f);
        upload(source, k.w, k.h, io, px);
        input = begin();
        full_barrier(input);
        fge_neuron_frame(input, source, 3, nullptr, nullptr, 3, uint32_t(++serial));
        t = now_ms();
        while (!fge_neuron_queue_ready(0) && now_ms() - t < 3000) usleep(100);
        VkImage real{};
        uint32_t rw = 0, rh = 0;
        auto cmd = begin();
        const uint32_t n = fge_neuron_queue_out(cmd, shown, nullptr, 3, &real, &rw, &rh);
        submit_wait(cmd);
        check(real && rw == k.w && rh == k.h, "real frame");
        real_bad += differing(readback(real, k.w, k.h, io), px);
        if (!n) continue;
        generated += n;
        const Pair &pair = answers.back();
        // The input this frame put into its plane.
        cmd = begin();
        full_barrier(cmd);
        record_fit_picture(cmd, source, canvas);
        full_barrier(cmd);
        submit_wait(cmd);
        in_bad += differing(readback(canvas, cw, ch, io), inputs.at(pair.call.b_id));
        for (uint32_t i = 0; i < n; ++i) {
            const Pixels got = readback(shown[i], k.w, k.h, io);
            upload(canvas, cw, ch, io, pair.out[i]);
            cmd = begin();
            full_barrier(cmd);
            record_fit_back(cmd, canvas, frame);
            full_barrier(cmd);
            submit_wait(cmd);
            out_bad += differing(got, readback(frame, k.w, k.h, io));
            // Guards the check: a generated frame is neither of its inputs.
            trivial += !differing(pair.out[i], inputs.at(pair.call.a_id)) ||
                       !differing(pair.out[i], inputs.at(pair.call.b_id));
        }
    }
    // The queue reads a slot's output stamps only when it comes round again.
    double gpu_in = 0, gpu_out = 0;
    unsigned in_n = 0, out_n = 0;
    for (uint32_t q = 0; q < kFlights; ++q) {
        if (const double v = fit_query_ms(4 * q); v >= 0) gpu_in += v, ++in_n;
        if (const double v = fit_query_ms(4 * q + 2); v >= 0) gpu_out += v, ++out_n;
    }
    std::vector<double> npu;
    for (const auto &p : answers) npu.push_back(p.ms);
    std::sort(npu.begin(), npu.end());
    unmap_planes();
    VK(g.vkDeviceWaitIdle(g_dev));
    fge_neuron_stop();
    check(!g_sess && child->reap(), "session close");
    const size_t npu_bad = replay(cw, ch);
    check(child->reap(), "second worker's exit");

    const unsigned want = (kFrames - 1) * 3;
    const bool ok = generated == want && !in_bad && !out_bad && !real_bad && !npu_bad && !trivial && !changed &&
                    direct_blits == (k.blit ? kFrames - 1 : 0);
    failures += !ok;
    printf("%s %ux%u on %ux%u import=%s %s: generated=%u differing pixels in=%zu out=%zu real=%zu npu=%zu", ok ? "PASS" : "FAIL",
           k.w, k.h, cw, ch, import, k.note, generated, in_bad, out_bad, real_bad, npu_bad);
    if (trivial || changed) printf(" trivial=%zu changed=%u", trivial, changed.load());
    printf("\n  ms: open=%.0f layout_check=%.1f npu_median=%.2f", open_ms, proof_ms, npu.empty() ? 0 : npu[npu.size() / 2]);
    if (in_n) printf(" gpu_input=%.3f (%u)", gpu_in / in_n, in_n);
    if (out_n) printf(" gpu_output_x3=%.3f (%u)", gpu_out / out_n, out_n);
    printf("\n");
}

int main(int argc, char **argv) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    try {
        if (argc < 3) throw std::invalid_argument("owner720 owner1080 [auto|dmabuf|ahb]");
        owners[0] = argv[1];
        owners[1] = argv[2];
        g_conf_import = neuron_ahb::parse_choice(argc > 3 ? argv[3] : "auto");
        zr::link::TestDevice device;
        dev = &device;
        Gpu &g = device.g;
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex = g.family;
        VK(g.vkCreateCommandPool(g.device, &pi, nullptr, &pool));
        fge_neuron_device_ready(g.vkGetInstanceProcAddr, g.instance, g.physical, g.device, g.queue, g.family);
        printf("backend: %s\n", fge_neuron_caps_reason());
        check(fge_neuron_caps_ok(), "no plane import");
        if (!device.dmabuf) {
            const int chosen = g_conf_import.exchange(neuron_ahb::kDmabuf);
            check(fge_neuron_start(), "backend start");
            fge_neuron_prepare(1280, 720, VK_FORMAT_R8G8B8A8_UNORM);
            check(fge_neuron_session_state() == FGE_NEURON_UNAVAILABLE && !g_sess && !child &&
                  last_log.find("no plane import for neuron_import=dmabuf") != std::string::npos, "refused override");
            fge_neuron_stop();
            g_conf_import = chosen;
            g_connect_fail_logged = 0;
            puts("PASS neuron_import=dmabuf refused before any worker starts");
        }
        for (const Case &k : std::initializer_list<Case>{
                 {1280, 720, nfit::kOff, 0, 1, 0, "native copy"},
                 {1280, 720, nfit::kOff, 0, 1, 1, "native blit"},
                 {1920, 1080, nfit::kOff, 0, 1, 0, "native copy"},
                 {1920, 1080, nfit::kOff, 0, 1, 1, "native blit"},
                 {1440, 810, nfit::kScale, 1080, 0, 0, "scale direct"},
                 {1440, 810, nfit::kScale, 1080, 1, 0, "scale staged"},
                 {1440, 810, nfit::kPad, 1080, 0, 0, "pad direct"},
                 {1280, 640, nfit::kAuto, 0, 1, 0, "auto staged"},
                 {854, 480, nfit::kAuto, 0, 0, 0, "auto direct"},
             }) run(k);
    } catch (const std::exception &e) {
        printf("FAIL: %s\n", e.what());
        ++failures;
    }
    puts(failures ? "FAILED" : "PASS Neuron+ on this device");
    fflush(nullptr);
    _exit(failures ? 1 : 0);  // keep the driver mapped, skip its exit handlers
}
