// Host test for the shared client. No Android runtime or QNN required.
#include <cassert>
#include <cstdio>
#include "../npu_sr/zsr_npu_proto.h"

#if defined(__linux__)
#include <dirent.h>
#include <pthread.h>
#include <signal.h>
#include <thread>

static int open_fds() {
    DIR* d = opendir("/proc/self/fd");
    assert(d);
    int count = 0;
    while (readdir(d)) ++count;
    closedir(d);
    return count;
}

static volatile sig_atomic_t interrupted = 0;
static void interrupt(int) { interrupted = 1; }

enum CompactCase {
    CompactOK = 17, LegacyLinear, UnrequestedCompact, ConflictingOffset,
    ShortRawPlane, UnexpectedLinearReply, UnknownLayout, LegacyCells, MissingPlane,
    FeaturesOK, ShortFeatures, WrongFeatures, FeaturesAsLinear,
    KnotsOK, ShortKnots, WrongKnots, WrongSlider, LegacyKnots, KnotsAsLinear,
};

static void exercise(int fault) {
    int sv[2];
    assert(socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sv) == 0);
    const bool compact = fault >= CompactOK && fault != UnrequestedCompact;
    const bool knots = fault >= KnotsOK;
    const bool features = fault >= FeaturesOK && !knots;
    auto* c = knots ? zsr_npu_handshake(sv[0],1280,720,1920,1080,1,20)
                      : features ? zsr_npu_adopt_cells(sv[0], 1535, 863, 2048, 1152)
                      : compact ? zsr_npu_adopt_cells(sv[0], 1280, 720, 1920, 1080)
                      : zsr_npu_adopt(sv[0], 1280, 720, 1920, 1080);
    assert(c && !zsr_npu_submit(c) && !zsr_npu_poll_ready(c));
    zsr_npu_msg m{};
    assert(read(sv[1], &m, sizeof(m)) == sizeof(m) && m.type == ZSR_MSG_HELLO);
    assert(m.pad == (compact ? ZSR_CELLS : 0));
    assert(m.side == (knots ? ZSR_KNOTS : features ? ZSR_FEATURES : 0));
    m.type = ZSR_MSG_READY;
    m.side = fault == 1 ? 4 : 3;
    m.raw_out_off = 1280*720 - (fault == 2);
    m.lin_out_off = 1280*720 + 1920*1080;
    m.mem_size = m.lin_out_off + 1920*1080 - (fault == 3);
    if (fault == LegacyLinear || fault == LegacyCells) m.pad = 0;
    else if (fault >= CompactOK) {
        m.pad = fault == UnknownLayout ? 42 : fault == MissingPlane ? 0 : ZSR_CELLS;
        m.mem_size = m.lin_out_off - (fault == ShortRawPlane);
        m.lin_out_off = fault == ConflictingOffset ? 1280*720 : 0;
    }
    if (knots) {
        assert(m.seq == 20 && m.in_w == 1280 && m.in_h == 720);
        m.side = fault == WrongKnots ? ZSR_FEATURES : fault == LegacyKnots ? 3 : ZSR_KNOTS;
        if (fault == WrongSlider) m.seq++;
        m.mem_size = 5 * m.raw_out_off - (fault == ShortKnots);
        if (fault == KnotsAsLinear) {
            m.pad = 0;
            m.lin_out_off = m.mem_size;
            m.mem_size += 4 * m.raw_out_off;
        }
    }
    if (features) {
        assert(m.in_w == 1535 && m.in_h == 863 && m.out_w == 2048 && m.out_h == 1152);
        m.side = fault == WrongFeatures ? 3 : ZSR_FEATURES;
        m.raw_out_off = m.in_w * m.in_h;
        m.mem_size = 9 * m.raw_out_off - (fault == ShortFeatures);
        if (fault == FeaturesAsLinear) {
            m.pad = 0;
            m.lin_out_off = 9 * m.raw_out_off;
            m.mem_size += 8 * m.raw_out_off;
        }
    }
    FILE* mem = tmpfile();
    // Mapping succeeds even for a short file. Touching its last page would SIGBUS.
    assert(mem && ftruncate(fileno(mem), m.mem_size - (fault == 13 ? 8192 : 0)) == 0);
    int fd = fileno(mem);
    int fds[] = {fd, fd, fd, fd};
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(fds))]{};
    iovec iov{&m, sizeof(m)};
    msghdr h{};
    h.msg_iov = &iov; h.msg_iovlen = 1;
    const size_t bytes_passed = fault == 14 ? sizeof(fds) : sizeof(fd);
    h.msg_control = control; h.msg_controllen = CMSG_SPACE(bytes_passed);
    auto* cm = CMSG_FIRSTHDR(&h);
    cm->cmsg_level = SOL_SOCKET; cm->cmsg_type = SCM_RIGHTS;
    cm->cmsg_len = CMSG_LEN(bytes_passed);
    memcpy(CMSG_DATA(cm), fds, bytes_passed);
    assert(sendmsg(sv[1], &h, 0) == sizeof(m));
    int packet;
    int ready = zsr_npu_poll_ready_fd(c, &packet);
    assert((packet >= 0) == (fault == KnotsOK));
    if (packet >= 0) {
        struct stat first, second;
        assert(!fstat(packet, &first) && !fstat(fd, &second));
        assert(first.st_dev == second.st_dev && first.st_ino == second.st_ino);
        assert(!close(packet));
        assert(zsr_npu_poll_ready_fd(c, &packet) == 1 && packet < 0);
    }
    if ((fault > 0 && fault <= 3) || fault == 13 || fault == 14 ||
        fault == UnrequestedCompact || fault == ConflictingOffset || fault == ShortRawPlane ||
        fault == UnknownLayout || fault == MissingPlane || (fault > FeaturesOK && fault != KnotsOK)) {
        assert(ready == -1 && !zsr_npu_submit(c));
    } else {
        assert(ready == 1 && zsr_npu_in_ptr(c));
        assert(!zsr_npu_finish(c, 0, nullptr, nullptr));
        if (m.pad == ZSR_CELLS) assert(!zsr_npu_out_ptr(c) && !zsr_npu_submit(c));
        const bool cells = fault == 9 || fault == 10 || compact;
        assert(zsr_npu_submit_layout(c,cells) && !zsr_npu_submit(c));
        assert(!zsr_npu_in_ptr(c) && !zsr_npu_out_ptr(c));
        assert(read(sv[1], &m, sizeof(m)) == sizeof(m) && m.type == ZSR_MSG_RUN);
        assert(m.pad==(cells?ZSR_CELLS:0));
        if (fault == 10 || fault == LegacyLinear || fault == UnexpectedLinearReply) m.pad=0;
        if (fault == 11) m.pad=ZSR_CELLS; // unsolicited
        if (fault == 12) m.pad=42;
        m.type = ZSR_MSG_DONE;
        m.exec_us = 4321;
        if (fault == 4) ++m.seq;
        if (fault == 5) m.status = ZSR_ERR_EXEC;
        if (fault == 6) m.type = ZSR_MSG_FAIL;
        char bytes[sizeof(m)+1]{};
        memcpy(bytes, &m, sizeof(m));
        std::thread reply;
        if (fault == 15) {
            // A completion must never deliver more descriptors, even a single valid fd.
            assert(sendmsg(sv[1], &h, 0) == sizeof(m));
        } else if (fault == 16) {
            struct sigaction sa{};
            sa.sa_handler = interrupt;
            sigemptyset(&sa.sa_mask);
            assert(!sigaction(SIGUSR1, &sa, nullptr));
            reply = std::thread([&, receiver=pthread_self()] {
                usleep(10000);
                assert(!pthread_kill(receiver, SIGUSR1));
                usleep(10000);
                assert(write(sv[1], bytes, sizeof(m)) == sizeof(m));
            });
        } else if (fault != 7) assert(write(sv[1], bytes, sizeof(m)+(fault==8)) > 0);
        uint32_t us = 0;
        int ok = zsr_npu_finish(c, reply.joinable() ? 500 : 0, &us, nullptr);
        if (reply.joinable()) {
            reply.join();
            assert(interrupted && ok && us == 4321 && zsr_npu_in_ptr(c) && zsr_npu_out_ptr(c));
        } else if (fault == UnexpectedLinearReply) {
            assert(!ok && !zsr_npu_out_ptr(c) && !zsr_npu_submit_layout(c, 1));
        } else if (cells) {
            const bool linear = fault == 10 || fault == LegacyLinear;
            assert(ok && c->returned_cells == !linear && !!zsr_npu_out_ptr(c) == linear);
            if (fault == CompactOK || fault == FeaturesOK || fault == KnotsOK) {
                assert(!zsr_npu_submit(c) && zsr_npu_submit_layout(c, 1));
            } else assert(zsr_npu_submit(c) && !c->returned_cells);
        } else if (fault) assert(!ok && !us && !zsr_npu_submit(c) && !zsr_npu_out_ptr(c));
        else assert(ok && us == 4321 && zsr_npu_out_ptr(c) && zsr_npu_submit(c));
    }
    fclose(mem);
    close(sv[1]);
    zsr_npu_close(c);
}
int main() {
    assert(zsr_side(960,540,1920,1080) == 4 && zsr_side(1280,720,1920,1080) == 3);
    assert(zsr_side(1536,864,2048,1152) == ZSR_FEATURES);
    assert(zsr_side(1080,1784,1080,2376) == ZSR_FEATURES);
    assert(!zsr_side(1440,810,1440,810) && !zsr_side(1440,810,1280,1080));
    assert(!zsr_side(64,63,128,126) && !zsr_side(512,512,4097,4096));
    assert(zsr_raw_bytes(1280,720,1920,1080) == 1920*1080);
    assert(zsr_raw_bytes(1280,720,2048,1152) == 8*1280*720);
    assert(zsr_raw_bytes(1079,607,1440,900) == 8*1079*607);
    assert(zsr_raw_bytes(4095,4096,4096,4096) == 8*4095*4096);
    assert(!zsr_raw_bytes(UINT32_MAX,UINT32_MAX,4096,4096));
    assert(zsr_model(1280,720,1920,1080,1) == ZSR_KNOTS);
    assert(zsr_model(960,540,1920,1080,1) == ZSR_KNOTS);
    assert(zsr_result_bytes(1079,607,1440,900,1) == 4*1079*607);
    assert(zsr_result_bytes(4095,4096,4096,4096,1) == 4*4095*4096);
    assert(!zsr_result_bytes(1440,810,1440,810,1));
    assert(!zsr_result_bytes(UINT32_MAX,UINT32_MAX,4096,4096,1));
    const int initial = open_fds();
    int sv[2];
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sv));
    assert(!zsr_npu_adopt(sv[0], 1440,810,1920,1080)); // Cannot request linear features.
    assert(!zsr_npu_adopt_cells(sv[1], 1280,720,1280,720));
    assert(open_fds() == initial);
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sv));
    assert(!zsr_npu_handshake(sv[0], 1280,720,1920,1080,0,20));
    assert(!zsr_npu_handshake(sv[1], 1280,720,1920,1080,1,101));
    assert(open_fds() == initial);
    for (int i=0; i<=KnotsAsLinear; ++i) {
        exercise(i);
        assert(open_fds() == initial);
    }
}
#else
int main() {return 77;}
#endif
