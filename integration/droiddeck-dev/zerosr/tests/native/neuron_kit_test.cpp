// ZeroFG's portable kit over Android planes, on a Linux Vulkan driver.
//
// The real Kit, Adapter and import run here. mock_ahb.h stands in for the stock
// driver. The worker below sees only the mapped plane files, as the NPU does, and
// its output depends on every byte of both inputs. So a wrong byte on the way in
// or out of an imported plane, at any pixel, is a wrong pixel here.
#undef NDEBUG
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <vulkan/vulkan.h>
static int local_ioctl(int, unsigned long request, const void *) {
    assert(request == DMA_BUF_IOCTL_SYNC);
    return 0;
}
#define ioctl local_ioctl
#include "../kit.hpp"
#undef ioctl
#include "consumer.hpp"
#define OK(call) assert((call) == VK_SUCCESS)
#include "mock_plane.h"
#include "mock_ahb.h"
#include <thread>

int AHardwareBuffer_sendHandleToUnixSocket(AHardwareBuffer *, int) { return -1; }  // the kit is handed its fds

namespace {
using namespace zr;
using namespace zr::present;
using Pixels = std::vector<uint32_t>;
constexpr VkFormat rgba = VK_FORMAT_R8G8B8A8_UNORM;
VkInstance instance;
VkPhysicalDevice gpu;
VkDevice device;
VkQueue queue;
unsigned messages, batches;
Geometry shape{1280, 720};

VKAPI_ATTR VkBool32 VKAPI_CALL on_message(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT,
                                          const VkDebugUtilsMessengerCallbackDataEXT *data, void *) {
    ++messages;
    printf("validation: %.600s\n", data->pMessage);
    return VK_FALSE;
}

uint32_t source(int id, uint32_t x, uint32_t y) {
    uint32_t v = (x * 0x9e3779b1u) ^ (y * 0x85ebca77u) ^ (uint32_t(id) * 0xc2b2ae3du);
    return (v ^ (v >> 13)) | 0xff000000u;
}
uint32_t blend(uint32_t a, uint32_t b, int k) { return (((a >> k) ^ (b << k)) + 0x010203u * k) | 0xff000000u; }

int worker(remote_handle64 handle, int, int mode, const int *ids, int n, int *, int) {
    assert(handle == 77 && mode == 38 && n >= 3 && n <= 5);
    ++batches;
    const size_t count = size_t(shape.width) * shape.height;
    auto map = [&](int id) { return static_cast<uint32_t *>(mock_ahb::map_plane(mock_ahb::plane[id])); };
    auto *a = map(ids[0]), *b = map(ids[1]);
    for (int k = 1; k < n - 1; ++k) {
        auto *out = map(ids[1 + k]);
        for (size_t i = 0; i < count; ++i) out[i] = blend(a[i], b[i], k);
        munmap(out, size_t(mock_ahb::plane_bytes));
    }
    munmap(a, size_t(mock_ahb::plane_bytes));
    munmap(b, size_t(mock_ahb::plane_bytes));
    return 0;
}

struct Peer {
    Planes planes;
    unsigned published = 0;  // outputs the presenter still holds when its kit goes
    explicit Peer(Geometry g) : planes(g) {
        shape = g;
        mock_ahb::open_planes(uint32_t(g.width), uint32_t(g.height));
        for (int i = 0; i < Planes::total; ++i) {
            planes.buffers[i].buffer = &mock_ahb::plane[i];
            planes.buffers[i].fd = dup(mock_ahb::plane[i].fd);
            planes.buffers[i].size = int(mock_ahb::plane_bytes);
        }
    }
    ~Peer() {
        planes.close();
        mock_ahb::close_planes();
        mock_ahb::forget(published);
        assert(mock_ahb::mapped.empty());
    }
};

// The host's own images, outside the kit. The plain loader keeps them out of the mock.
struct Input {
    Gpu g;
    VkFormat format;
    uint32_t w, h;
    zerofg::Image images[3];
    Buffer io;
    VkSemaphore signal{};
    Input(Geometry s, VkFormat f) : format(f), w(uint32_t(s.width)), h(uint32_t(s.height)) {
        g.borrow(vkGetInstanceProcAddr, instance, gpu, device, 0, queue);
        io = g.buffer(size_t(w) * h * 4);
        for (int i = 0; i < 3; ++i) {
            auto *p = reinterpret_cast<uint32_t *>(io.data);
            for (uint32_t y = 0; y < h; ++y)
                for (uint32_t x = 0; x < w; ++x) p[y * w + x] = encode(source(i, x, y));
            g.begin();
            images[i] = g.image(w, h, format, false);
            g.copy(images[i].image, w, h, io, 0, true);
            transition(g, g.cmd, images[i].image, VK_IMAGE_LAYOUT_GENERAL, readable);
            g.submit();
        }
        VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        type.initialValue = 1;
        VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &type};
        OK(vkCreateSemaphore(device, &info, nullptr, &signal));
    }
    ~Input() {
        OK(vkDeviceWaitIdle(device));
        vkDestroySemaphore(device, signal, nullptr);
    }
    // Ten-bit codes that a correct conversion turns back into the same eight bits.
    uint32_t encode(uint32_t v) const {
        if (format == rgba) return v;
        uint32_t out = 3u << 30;
        for (int c = 0; c < 3; ++c) out |= ((((v >> (8 * c)) & 255) * 1023 + 127) / 255) << (10 * c);
        return out;
    }
    Request request(int i, int k) const {
        Request q{};
        q.previous_source_id = uint64_t(i + 1);
        q.current_source_id = uint64_t(i + 2);
        q.previous_image = images[i].image;
        q.previous_view = images[i].view;
        q.current_image = images[i + 1].image;
        q.current_view = images[i + 1].view;
        q.extent = q.source_physical_extent = {w, h};
        q.frame_count = 4;
        q.frame_index = uint32_t(k);
        q.phase = float(k) * .25f;
        q.input_wait_count = 1;
        q.input_wait_semaphores[0] = signal;
        q.input_wait_values[0] = 1;
        return q;
    }
    uint64_t wrong(const Result &r, int i, int k) {
        assert(r.image && r.view && r.extent.width == w && r.extent.height == h);
        g.begin();
        transition(g, g.cmd, r.image, readable, VK_IMAGE_LAYOUT_GENERAL);
        g.copy(r.image, w, h, io, 0, false);
        transition(g, g.cmd, r.image, VK_IMAGE_LAYOUT_GENERAL, readable);
        g.hostRead();
        g.submit();
        auto *p = reinterpret_cast<const uint32_t *>(io.data);
        uint64_t bad = 0;
        for (uint32_t y = 0; y < h; ++y)
            for (uint32_t x = 0; x < w; ++x) bad += p[y * w + x] != blend(source(i, x, y), source(i + 1, x, y), k);
        return bad;
    }
};

void exact_frames(Device &host, Geometry size, VkFormat format, int transport) {
    Peer peer(size);
    Input in(size, format);
    const unsigned before = batches, taken = mock_ahb::acquires;
    {
        Kit kit(host, 77, peer.planes, 38, format, worker, transport);
        auto &calls = kit.callbacks();
        for (const auto &slot : kit.diagnostic_images().slots)
            assert(slot.tiling == VK_IMAGE_TILING_OPTIMAL && slot.usage == plane_usage && slot.view);
        for (int i : {0, 1})
            for (int k : {2, 1, 3}) {
                Result r{};
                const bool taken_on = calls.generate(in.request(i, k), r);
                assert(taken_on && r.submission_accepted);
                const uint32_t slot = r.synthetic_index;
                bool ready = false;
                for (int n = 0; n < 5000 && !ready; ++n) {
                    const bool alive = calls.poll(slot, r, ready);
                    assert(alive);
                    if (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                assert(ready && !in.wrong(r, i, k) && calls.release(slot));
            }
        calls.shutdown();
        assert(!calls.failed() && !calls.occupied());
    }
    assert(batches == before + 2 && mock_ahb::acquires > taken);
    peer.published = 3;  // the last pair; it took back the three before it
    printf("%dx%d %s: six generated frames exact through Android planes\n", size.width, size.height,
           format == rgba ? "RGBA8 copy" : "A2B10G10R10 blit");
}

std::string refusal(Device &host, int transport) {
    std::string why;
    {
        Peer peer({1280, 720});
        try {
            Kit kit(host, 77, peer.planes, 38, rgba, worker, transport);
        } catch (const std::exception &e) { why = e.what(); }
    }
    printf("refused: %s\n", why.c_str());
    return why;
}
bool has(const std::string &all, const char *part) { return all.find(part) != std::string::npos; }

void refusals(Device &host) {
    using namespace neuron_ahb;
    assert(has(refusal(host, kDmabuf), "no plane import (dmabuf). DMA-BUF: driver lacks VK_KHR_external_memory_fd. "
                                       "Android hardware buffers: available"));
    mock_ahb::enabled = false;
    for (int choice : {kAuto, kAhb})
        assert(has(refusal(host, choice), "host did not enable the Android hardware buffer extension"));
    mock_ahb::enabled = true;
    mock_ahb::listed = false;
    assert(has(refusal(host, kAuto), "driver lacks VK_ANDROID_external_memory_android_hardware_buffer"));
    mock_ahb::listed = true;
    for (auto kind : {mock_ahb::padded, mock_ahb::hidden}) {
        mock_ahb::storage = kind;
        assert(has(refusal(host, kAuto), "driver does not store Android planes as the tight rows"));
    }
    mock_ahb::storage = mock_ahb::rows;

    // Selection alone. Linear::init itself needs a real DMA-BUF.
    Gpu g;
    g.borrow(mock_ahb::instance_proc, instance, gpu, device, 0, queue);
    assert(dmabuf_refusal(g, 1280, 720) && ahb_support(g, 1920, 1080).ok());
    mock_ahb::dmabuf = true;
    assert(!dmabuf_refusal(g, 1920, 1080) && dmabuf_refusal(g, 8192, 1080) && !ahb_support(g, 8192, 1080).ok());
    mock_ahb::dmabuf = false;

    zerofg_hexagon::Options opts{{1280, 720}, rgba, 38};
    assert(opts.transport == zerofg_hexagon::Transport::automatic);
}
} // namespace

int main() {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    const bool validation = getenv("FIT_VALIDATION") && atoi(getenv("FIT_VALIDATION"));
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_3;
    VkDebugUtilsMessengerCreateInfoEXT mi{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT;
    mi.pfnUserCallback = on_message;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    // ZeroFG's host wrapper insists on the presentation entry points.
    const char *layer = "VK_LAYER_KHRONOS_validation";
    const char *instance_ext[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_EXT_DEBUG_UTILS_EXTENSION_NAME};
    ci.enabledExtensionCount = 1;
    ci.ppEnabledExtensionNames = instance_ext;
    if (validation) {
        ci.pNext = &mi;
        ci.enabledLayerCount = 1;
        ci.ppEnabledLayerNames = &layer;
        ci.enabledExtensionCount = 2;
    }
    OK(vkCreateInstance(&ci, nullptr, &instance));
    VkDebugUtilsMessengerEXT messenger{};
    if (validation)
        OK(reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"))(instance, &mi, nullptr, &messenger));
    uint32_t n = 1;
    OK(vkEnumeratePhysicalDevices(instance, &n, &gpu));
    float priority = 1.f;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueCount = 1;
    qi.pQueuePriorities = &priority;
    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    f12.timelineSemaphore = VK_TRUE;
    const char *device_ext[] = {VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME, VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f12};
    di.queueCreateInfoCount = 1;
    di.pQueueCreateInfos = &qi;
    di.enabledExtensionCount = 2;
    di.ppEnabledExtensionNames = device_ext;
    OK(vkCreateDevice(gpu, &di, nullptr, &device));
    vkGetDeviceQueue(device, 0, 0, &queue);
    mock_ahb::device = device;
    mock_ahb::usage = plane_usage;
    mock_ahb::whole_device = true;
    {
        auto wrapped = Instance::Wrap(instance, mock_ahb::instance_proc, VK_API_VERSION_1_3, false);
        Device::Description d{};
        d.instance = wrapped.get();
        d.physical_device = gpu;
        d.device = device;
        d.queue_family = 0;
        d.queues.push_back(queue);
        d.properties = {true, true, 16384, 16384, 16384};
        auto host = Device::Wrap(d);
        assert(wrapped && host);
        refusals(*host);
        for (Geometry size : {Geometry{1280, 720}, Geometry{1920, 1080}})
            for (VkFormat format : {rgba, packed})
                exact_frames(*host, size, format, size.height == 720 ? neuron_ahb::kAuto : neuron_ahb::kAhb);
    }
    vkDestroyDevice(device, nullptr);
    if (messenger)
        reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"))(instance, messenger, nullptr);
    vkDestroyInstance(instance, nullptr);
    printf("validation messages: %u\n", messages);
    assert(!messages);
    puts("PASS portable kit over Android planes");
}
