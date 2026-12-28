/*
 * zsr_npu_proto.h — Zero-copy shared-memory IPC protocol + non-blocking client
 * between DroidDeck's jitter_sr_hook.h (grid=npu) and Thor's Hexagon HTP ZeroSR15/20 daemon
 * (zsr_npud). Plain Unix sockets + rpcmem DMA-BUF SCM_RIGHTS: zero Qualcomm libs in compositor.
 *
 * Shared knots: linear [1,H,W,1] input and [1,H,W,4] half-pixel corrections.
 * Continuous Grid: compact linear input [1,H,W,1], output [1,H,W,8].
 * The compositor evaluates the continuous head before resolving the image.
 * Fixed-size residual contract (identical to GPU grid_head15/20.comp and jitter_sr.frag):
 *   out_r8[y * out_w + x] = clamp(round(128 + dy * 127 / 0.46), 0, 255)
 *   - ZeroSR15: 1280x720 -> 1920x1080 (in = [1, 360, 640, 4] luma, out = [1, 360, 640, 9] -> 1920x1080 R8)
 *   - ZeroSR20:  960x540 -> 1920x1080 (in = [1, 270, 480, 4] luma, out = [1, 270, 480, 16] -> 1920x1080 R8)
 */
#ifndef THOR_ZSR_NPU_PROTO_H
#define THOR_ZSR_NPU_PROTO_H

#include <stdint.h>
#include <stddef.h>

#define ZSR_NPU_SOCKET  "thor_jitter_zsr_npu"
#define ZSR_NPU_MAGIC   0x52535A54u /* "TZSR" */
#define ZSR_NPU_VERSION 1u
/* Optional v1 extension. HELLO / READY can agree to omit the linear plane.
 * A legacy daemon replies with zero and provides both planes. RUN / DONE
 * then select cells per request, with linear replies allowed only when
 * the READY mapping actually contains a linear plane. */
#define ZSR_CELLS 0x43454c4cu

/* Side 5 negotiates linear luma and eight feature bytes per source
 * pixel. It has no unfolded output. Old clients never request side 5. */
#define ZSR_FEATURES 5u
static inline unsigned zsr_side(uint32_t w, uint32_t h, uint32_t ow, uint32_t oh) {
    if (w < 64 || h < 64 || ow > 4096 || oh > 4096 || ow < w || oh < h ||
        (ow == w && oh == h)) return 0;
    if (ow == 1920 && oh == 1080) {
        if (w == 1280 && h == 720) return 3;
        if (w == 960 && h == 540) return 4;
    }
    return ZSR_FEATURES;
}

/* A separate HELLO on side 7 requests linear luma and four signed
 * half-pixel knots per input. HELLO and READY echo the chosen percent in
 * seq. RUN and DONE still carry their own sequence numbers. A legacy
 * peer cannot mistake this layout for a fixed or eight-channel reply. */
#define ZSR_KNOTS 7u
static inline int zsr_linear_input(unsigned side) {
    return side == ZSR_FEATURES || side == ZSR_KNOTS;
}

static inline unsigned zsr_model(uint32_t w, uint32_t h, uint32_t ow, uint32_t oh, int knots) {
    unsigned side = zsr_side(w, h, ow, oh);
    return knots && side ? ZSR_KNOTS : side;
}

/* Raw buffers and the transfer region have one shared byte count. Never
 * include padding from the last luma word in an odd-width feature plane. */
static inline size_t zsr_result_bytes(uint32_t w, uint32_t h, uint32_t ow, uint32_t oh, int knots) {
    unsigned side = zsr_model(w, h, ow, oh, knots);
    if (side == ZSR_KNOTS) return (size_t)w * h * 4;
    if (!side) return 0;
    return side == ZSR_FEATURES ? (size_t)w * h * 8 : (size_t)ow * oh;
}

static inline size_t zsr_raw_bytes(uint32_t w, uint32_t h, uint32_t ow, uint32_t oh) {
    return zsr_result_bytes(w, h, ow, oh, 0);
}

enum {
    ZSR_MSG_HELLO = 1,
    ZSR_MSG_READY = 2,
    ZSR_MSG_RUN   = 3,
    ZSR_MSG_DONE  = 4,
    ZSR_MSG_FAIL  = 5
};

enum {
    ZSR_ERR_SIZE    = 1,
    ZSR_ERR_PREPARE = 2,
    ZSR_ERR_EXEC    = 3,
    ZSR_ERR_BUSY    = 4,
    ZSR_ERR_PROTO   = 5
};

struct zsr_npu_msg {
    uint32_t magic;
    uint32_t version;
    uint32_t type;
    uint32_t seq;
    uint32_t in_w, in_h;
    uint32_t out_w, out_h;
    uint32_t side;        /* 3 = ZeroSR15 (1.5x), 4 = ZeroSR20 (2.0x), 5 = features, 7 = knots */
    uint32_t status;      /* ZSR_ERR_* on FAIL */
    uint32_t exec_us;     /* Hexagon HTP graphExecute time */
    uint32_t unfold_us;   /* NEON unfold time */
    uint32_t in_off;      /* BT.709 luma, folded 2x2 except linear on sides 5 and 7 */
    uint32_t raw_out_off; /* folded residuals or 8/4 bytes per input pixel on sides 5/7 */
    uint32_t lin_out_off; /* unfolded R8 offset, zero for a cells-only READY */
    uint32_t pad;
    uint64_t mem_size;
};

#if defined(__ANDROID__) || defined(__linux__)
#ifndef ZSR_NPU_NO_CLIENT
#include <errno.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

struct zsr_npu_client {
    int fd;
    int ready;       /* 0=connecting, 1=ready, -1=failed */
    uint32_t seq;
    uint32_t last_err;
    int busy;
    int requested_cells, returned_cells;
    struct zsr_npu_msg lay;
    uint8_t *mem;
};

static inline void zsr_npu_close(struct zsr_npu_client *c) {
    if (!c) return;
    if (c->mem && c->mem != MAP_FAILED && c->lay.mem_size) munmap(c->mem, (size_t)c->lay.mem_size);
    if (c->fd >= 0) close(c->fd);
    free(c);
}

/* Takes ownership of a preconnected descriptor, including on failure. */
static inline struct zsr_npu_client *zsr_npu_handshake(int fd, uint32_t in_w, uint32_t in_h,
                                                         uint32_t out_w, uint32_t out_h, int cells_only, int knot_pct) {
    if (fd < 0) return NULL;
    unsigned side = zsr_model(in_w, in_h, out_w, out_h, knot_pct >= 0);
    if (!side || knot_pct < -1 || knot_pct > 100 || (!cells_only && zsr_linear_input(side))) {
        close(fd);
        return NULL;
    }
    struct zsr_npu_msg m;
    memset(&m, 0, sizeof(m));
    m.magic = ZSR_NPU_MAGIC;
    m.version = ZSR_NPU_VERSION;
    m.type = ZSR_MSG_HELLO;
    if (cells_only) m.pad = ZSR_CELLS;
    if (zsr_linear_input(side)) m.side = side;
    if (side == ZSR_KNOTS) m.seq = (uint32_t)knot_pct;
    m.in_w = in_w; m.in_h = in_h;
    m.out_w = out_w; m.out_h = out_h;
    if (send(fd, &m, sizeof(m), MSG_NOSIGNAL | MSG_DONTWAIT) != (ssize_t)sizeof(m)) {
        close(fd);
        return NULL;
    }
    struct zsr_npu_client *c = (struct zsr_npu_client *)calloc(1, sizeof(*c));
    if (!c) { close(fd); return NULL; }
    c->fd = fd;
    c->lay = m;
    return c;
}

static inline struct zsr_npu_client *zsr_npu_adopt(int fd, uint32_t iw, uint32_t ih, uint32_t ow, uint32_t oh) {
    return zsr_npu_handshake(fd, iw, ih, ow, oh, 0, -1);
}
static inline struct zsr_npu_client *zsr_npu_adopt_cells(int fd, uint32_t iw, uint32_t ih, uint32_t ow, uint32_t oh) {
    return zsr_npu_handshake(fd, iw, ih, ow, oh, 1, -1);
}

static inline int zsr_npu_connect_socket(void) {
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return -1;
    struct sockaddr_un a;
    memset(&a, 0, sizeof(a));
    a.sun_family = AF_UNIX;
    memcpy(a.sun_path + 1, ZSR_NPU_SOCKET, sizeof(ZSR_NPU_SOCKET) - 1);
    socklen_t alen = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + sizeof(ZSR_NPU_SOCKET));
    if (connect(fd, (struct sockaddr *)&a, alen) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}
static inline struct zsr_npu_client *zsr_npu_open_cells(uint32_t iw, uint32_t ih, uint32_t ow, uint32_t oh) {
    return zsr_npu_adopt_cells(zsr_npu_connect_socket(), iw, ih, ow, oh);
}

static inline struct zsr_npu_client *zsr_npu_open_knots(uint32_t iw, uint32_t ih, uint32_t ow, uint32_t oh, int pct) {
    return zsr_npu_handshake(zsr_npu_connect_socket(), iw, ih, ow, oh, 1, pct);
}

static inline int zsr_npu_recv_one(struct zsr_npu_client *c, struct zsr_npu_msg *m, int *rfd, int timeout_ms) {
    struct pollfd p = {c->fd, POLLIN, 0};
    union { struct cmsghdr align; char buf[CMSG_SPACE(sizeof(int))]; } control;
    struct iovec io = {m, sizeof(*m)};
    struct msghdr h;
    *rfd = -1;
    if (timeout_ms < 0) return -2;
    // A profiler or runtime signal may interrupt a live execution. Retry within
    // the original budget only. READY probes do a single nonblocking receive.
    struct timespec start;
    if (timeout_ms && clock_gettime(CLOCK_MONOTONIC, &start)) return -2;
    int remaining = timeout_ms;
    ssize_t r;
    for (;;) {
        int pr = remaining ? poll(&p, 1, remaining) : 1;
        if (!pr) return -1;
        if (pr > 0) {
            memset(&h, 0, sizeof(h));
            h.msg_iov = &io; h.msg_iovlen = 1;
            h.msg_control = control.buf; h.msg_controllen = sizeof(control.buf);
            r = recvmsg(c->fd, &h, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
            if (r >= 0) break;
        }
        if (errno != EINTR && errno != EAGAIN) return -2;
        if (!timeout_ms) return -1;
        struct timespec now;
        if (clock_gettime(CLOCK_MONOTONIC, &now)) return -2;
        int64_t ms = ((int64_t)(now.tv_sec - start.tv_sec) * 1000000000 +
                      now.tv_nsec - start.tv_nsec) / 1000000;
        if (ms < 0 || ms >= timeout_ms) return -1;
        remaining = timeout_ms - (int)ms;
    }
    int extra_fd = 0;
    for (struct cmsghdr *cm = CMSG_FIRSTHDR(&h); cm; cm = CMSG_NXTHDR(&h, cm)) {
        if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS && cm->cmsg_len >= CMSG_LEN(sizeof(int))) {
            size_t count = (cm->cmsg_len - CMSG_LEN(0)) / sizeof(int);
            for (size_t i = 0; i < count; ++i) {
                int received;
                memcpy(&received, (const char *)CMSG_DATA(cm) + i * sizeof(int), sizeof(int));
                if (*rfd < 0) *rfd = received;
                else { close(received); extra_fd = 1; }
            }
        }
    }
    if (extra_fd || (h.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) ||
        r != (ssize_t)sizeof(*m) || m->magic != ZSR_NPU_MAGIC || m->version != ZSR_NPU_VERSION) {
        if (*rfd >= 0) close(*rfd);
        *rfd = -1;
        return -2;
    }
    return 0;
}

/* A private spatial consumer may take the validated descriptor once,
 * on the transition to READY. Its ownership is independent of the map. */
static inline int zsr_npu_poll_ready_fd(struct zsr_npu_client *c, int *packet_fd) {
    if (packet_fd) *packet_fd = -1;
    if (!c) return -1;
    if (c->ready != 0) return c->ready;
    struct zsr_npu_msg m;
    int fd = -1;
    int r = zsr_npu_recv_one(c, &m, &fd, 0);
    if (r == -1) return 0;
    // At most 4096² pixels, one luma byte and eight feature bytes, plus alignment.
    const int knots = c->lay.side == ZSR_KNOTS;
    const uint64_t limit = knots ? (81u << 20) : c->lay.side == ZSR_FEATURES ? (145u << 20) : (32u << 20);
    if (r == 0 && m.type == ZSR_MSG_READY && m.status == 0 && fd >= 0 &&
        m.mem_size > 0 && m.mem_size <= limit) {
        uint64_t in_b = (uint64_t)m.in_w * m.in_h;
        uint64_t out_b = zsr_result_bytes(m.in_w, m.in_h, m.out_w, m.out_h, knots);
        int cells_only = m.pad == ZSR_CELLS && c->lay.pad == ZSR_CELLS && !m.lin_out_off;
        int features = c->lay.side == m.side && cells_only && (!knots || m.seq == c->lay.seq);
        int linear = !m.pad && (uint64_t)m.raw_out_off + out_b <= m.lin_out_off &&
                     (uint64_t)m.lin_out_off + out_b <= m.mem_size;
        struct stat st;
        if (m.in_w == c->lay.in_w && m.in_h == c->lay.in_h &&
            m.out_w == c->lay.out_w && m.out_h == c->lay.out_h &&
            m.side && m.side == zsr_model(m.in_w, m.in_h, m.out_w, m.out_h, knots) &&
            (!zsr_linear_input(m.side) || features) &&
            (uint64_t)m.in_off + in_b <= m.raw_out_off &&
            (uint64_t)m.raw_out_off + out_b <= m.mem_size && (cells_only || linear) &&
            !fstat(fd, &st) && st.st_size >= (off_t)m.mem_size) {
            void *p = mmap(NULL, (size_t)m.mem_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (packet_fd && knots && p != MAP_FAILED) *packet_fd = fd;
            else close(fd);
            if (p != MAP_FAILED) {
                c->mem = (uint8_t *)p;
                c->lay = m;
                return c->ready = 1;
            }
        } else {
            close(fd);
        }
    } else if (fd >= 0) {
        close(fd);
    }
    if (r == 0 && m.type == ZSR_MSG_FAIL) c->last_err = m.status;
    return c->ready = -1;
}

static inline int zsr_npu_poll_ready(struct zsr_npu_client *c) {
    return zsr_npu_poll_ready_fd(c, NULL);
}

static inline uint8_t *zsr_npu_in_ptr(struct zsr_npu_client *c) {
    return (c && c->ready == 1 && !c->busy && c->mem) ? (c->mem + c->lay.in_off) : NULL;
}

static inline const uint8_t *zsr_npu_out_ptr(struct zsr_npu_client *c) {
    return (c && c->ready == 1 && !c->busy && !c->returned_cells && c->lay.lin_out_off && c->mem)
        ? (c->mem + c->lay.lin_out_off) : NULL;
}

/* One outstanding execution owns the shared inputs and outputs until finish.
 * A missing or malformed completion poisons the session rather than reusing a live buffer. */
static inline int zsr_npu_submit_layout(struct zsr_npu_client *c, int cells) {
    if (!c || c->ready != 1 || c->busy || (!cells && c->lay.pad == ZSR_CELLS)) return 0;
    struct zsr_npu_msg m;
    memset(&m, 0, sizeof(m));
    m.magic = ZSR_NPU_MAGIC;
    m.version = ZSR_NPU_VERSION;
    m.type = ZSR_MSG_RUN;
    c->requested_cells = !!cells;
    c->returned_cells = 0;
    if (cells) m.pad = ZSR_CELLS;
    m.seq = ++c->seq;
    if (send(c->fd, &m, sizeof(m), MSG_NOSIGNAL | MSG_DONTWAIT) != (ssize_t)sizeof(m)) {
        c->ready = -1;
        return 0;
    }
    c->busy = 1;
    return 1;
}
static inline int zsr_npu_submit(struct zsr_npu_client *c) {
    return zsr_npu_submit_layout(c, 0);
}

static inline int zsr_npu_finish(struct zsr_npu_client *c, int timeout_ms, uint32_t *exec_us, uint32_t *unfold_us) {
    if (!c || c->ready != 1 || !c->busy) return 0;
    struct zsr_npu_msg m;
    int fd = -1;
    c->busy = 0;
    c->ready = -1;
    if (zsr_npu_recv_one(c, &m, &fd, timeout_ms) != 0) return 0;
    if (fd >= 0) close(fd);
    if (fd >= 0 || m.type != ZSR_MSG_DONE || m.seq != c->seq || m.status ||
        (c->lay.pad == ZSR_CELLS && m.pad != ZSR_CELLS) ||
        (m.pad && (m.pad != ZSR_CELLS || !c->requested_cells))) {
        if (m.type == ZSR_MSG_FAIL) c->last_err = m.status;
        return 0;
    }
    c->ready = 1;
    c->returned_cells = (m.pad == ZSR_CELLS);
    if (exec_us) *exec_us = m.exec_us;
    if (unfold_us) *unfold_us = m.unfold_us;
    return 1;
}
#endif
#endif

#endif
