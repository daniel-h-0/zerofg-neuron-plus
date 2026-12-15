// Compile the guard, its queue update and its teardown from the patched sources.
#include <cassert>
#include <cstdint>
#include <iostream>
#ifdef NDEBUG
#error Assertions must remain enabled
#endif
#define XE_PLATFORM_ANDROID 1

struct Queue {
#include "member.inc"
    enum Result { VK_SUCCESS, VK_SUBOPTIMAL_KHR, failure };
    struct Request { uint64_t sequence_id, output_quantum_ns; bool synthetic; };
    bool timing_available_ = true, apocalypse_guard_ = false;
    uint64_t present(uint64_t seq, uint64_t target, bool synthetic = true,
                     uint64_t quantum = 8333333, Result present_result = VK_SUCCESS,
                     uint64_t assigned = 0) {
        Request request{seq, quantum, synthetic};
        struct { uint64_t desiredPresentTime; } present_time{target};
        struct { uint64_t assigned_vsync_ns; } context{assigned};
#include "request.inc"
#include "result.inc"
        return present_time.desiredPresentTime;
    }
    void destroy() {
#include "destroy.inc"
    }
};

static void checks() {
    Queue q;
    constexpr uint64_t target = 100000000, tick = 8333333;
    assert(q.present(12, target) == target);
    assert(q.present(13, target - 2200395) == target + 1);
    assert(q.present(14, target + 1) == target + 2);
    assert(q.present(15, target + 3) == target + 3);
    assert(q.present(16, target, false) == target);
    assert(q.present(17, target) == target);
    assert(q.present(19, target) == target);
    assert(q.present(20, target, true, tick + 1) == target);
    assert(q.present(21, target, true, tick) == target);
    assert(q.present(22, target, true, 0) == target);
    assert(q.present(23, target) == target);
    assert(q.present(24, target - tick / 2) == target - tick / 2);
    assert(q.present(25, target) == target);
    assert(q.present(26, 0) == 0);
    assert(q.present(27, target) == target);
    assert(q.present(28, target, true, tick, Queue::VK_SUCCESS, target) == target);
    assert(q.present(29, target) == target);
    assert(q.present(30, target, true, tick, Queue::failure) == target + 1);
    assert(q.present(31, target) == target);
    assert(q.present(32, target, true, tick, Queue::VK_SUBOPTIMAL_KHR) == target + 1);
    assert(q.present(33, target) == target + 2);
    q.destroy();
    assert(q.present(34, target) == target);
    q.timing_available_ = false;
    assert(q.present(35, target) == target);
    q.timing_available_ = true;
    assert(q.present(36, target) == target);
    q.apocalypse_guard_ = true;
    assert(q.present(37, target) == target);
    q.apocalypse_guard_ = false;
    assert(q.present(38, target) == target);
    assert(q.present(39, UINT64_MAX) == UINT64_MAX);
    assert(q.present(40, UINT64_MAX) == UINT64_MAX);
    assert(q.present(UINT64_MAX, target) == target);
    assert(q.present(0, target) == target);
    assert(q.present(1, target) == target);
    Queue other;
    // An ineligible presentation between two requests breaks the chain.
    assert(other.present(1, target) == target);
    assert(other.present(2, target, true, tick, Queue::VK_SUCCESS, 1) == target);
    assert(other.present(3, target) == target);
    assert(q.present(2, target) == target + 1);
    // Long strictly increasing runs, including periods shorter than a refresh.
    uint64_t ns = target;
    for (unsigned k = 0; k < 10000; ++k) {
        ns += k % 33 + 1;
        assert(other.present(k + 4, ns, k % 4 != 3) == ns);
    }
}

int main(int argc, char**) {
    checks();
    if (argc == 1) {
        std::cout << "Sibling request checks passed\n";
        return 0;
    }
    // Optional trace mode. Each process replays one swapchain and assumes
    // successful requests on Android without assigned slots or shaping.
    Queue q;
    uint64_t seq, target, phase, quantum;
    while (std::cin >> seq >> target >> phase >> quantum) {
        std::cout << q.present(seq, target, phase != 0, quantum) << '\n';
    }
    return std::cin.eof() ? 0 : 2;
}
