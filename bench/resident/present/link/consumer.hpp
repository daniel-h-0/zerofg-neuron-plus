// Android host boundary for ZeroFG's independent presenter.
// Build the archive against exactly the same portable kit and C++ runtime.
#pragma once
#include "xenia/ui/vulkan/zerofg_independent_presenter.h"
#include <cstdint>
#include <memory>

namespace zerofg_hexagon {
using Presenter=xe::ui::vulkan::ZeroFGIndependentPresenter;
using Device=xe::ui::vulkan::VulkanDevice;

// How the worker's images reach Device B. Automatic takes DMA-BUF where the
// device imports it, else Android hardware buffers. The other two are for
// tests: they use that one path or fail.
enum class Transport:int { automatic,dmabuf,ahb };

struct Options {
    VkExtent2D extent{};
    VkFormat input=VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    // The lighter 29 and retained-layer 37 are the principal reference modes.
    int mode=37;
    int workers=4;
    int corner=1;
    Transport transport=Transport::automatic;
};

// Count batches separately from images. Times are totals in nanoseconds.
struct Statistics {
    uint64_t batches{},cold{},completed{},images{};
    uint64_t waits{},rpc{},notice{},publication{},publish_calls{},acquires{};
};

class Generator final {
    struct Impl;
    std::unique_ptr<Impl> impl;
    explicit Generator(std::unique_ptr<Impl> state) noexcept;
public:
    // This only checks input shape and options. open() also verifies the
    // peer, actual image handles, imports and required Vulkan capabilities.
    static bool supports(const Options&) noexcept;
    // Consumes a trusted, preconnected AF_UNIX SOCK_SEQPACKET descriptor,
    // including on failure. Throws on setup errors before accepting images.
    // The worker must match the requested geometry. Device B stays borrowed.
    static std::unique_ptr<Generator> open(Device&,int owned_fd,const Options&);
    Generator(const Generator&)=delete;
    Generator& operator=(const Generator&)=delete;
    ~Generator();

    // Serialize calls on the presenter owner. These callbacks capture this
    // and must be retired before finish(). Use a poll-before-Post presenter.
    bool generate(const Presenter::GenerationRequest&,Presenter::GenerationResult&) noexcept;
    bool poll(uint32_t slot,Presenter::GenerationResult&,bool& ready) noexcept;
    bool release(uint32_t slot) noexcept;
    void shutdown() noexcept;
    Presenter::GenerationCallback generation();
    Presenter::GenerationPollCallback polling();
    Presenter::SyntheticReleaseCallback releasing();
    Presenter::GenerationShutdownCallback stopping();

    // Optional. Call integrate_post once before submitting any work. Then
    // record the first acquire before sampling each synthetic on queue B:0.
    // Keep the token local and pass it back only after successful submission.
    // If recording is abandoned, repeat acquire_for_post when recording again.
    void integrate_post();
    uint32_t acquire_for_post(VkCommandBuffer,VkImage);
    void acquired_by_post(uint32_t token) noexcept;

    Statistics statistics() const noexcept;
    // Drain downstream readers and retire callbacks before this operation.
    // Destroy the generator before Device B. A false result ends the session.
    bool finish() noexcept;
};
} // namespace zerofg_hexagon
