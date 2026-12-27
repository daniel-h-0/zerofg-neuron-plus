// Host-only checks, using the same QAIRT headers as the worker.
// No accelerator runtime is loaded.
#define main zsr_npud_entrypoint
#include "../../npu_sr/zsr_npud.cpp"
#undef main
#include <cassert>

static void tensors(uint32_t rows, uint32_t cols, uint32_t channels) {
    uint32_t dims[] = {1, rows, cols, channels};
    Qnn_Tensor_t t = QNN_TENSOR_INIT;
    t.v1.dataType = QNN_DATATYPE_UFIXED_POINT_8;
    t.v1.rank = 4;
    t.v1.dimensions = dims;
    t.v1.dataFormat = QNN_TENSOR_DATA_FORMAT_FLAT_BUFFER;
    assert(cell_tensor(t, rows, cols, channels));
    std::swap(dims[1], dims[2]);
    assert(!cell_tensor(t, rows, cols, channels)); // same byte count
    std::swap(dims[1], dims[2]);
    t.v1.rank = 3;
    assert(!cell_tensor(t, rows, cols, channels));
    t.v1.rank = 4;
    t.v1.dimensions = nullptr;
    assert(!cell_tensor(t, rows, cols, channels));
    t.version = QNN_TENSOR_VERSION_2;
    t.v2 = Qnn_TensorV2_t{};
    t.v2.dataType = QNN_DATATYPE_UFIXED_POINT_8;
    t.v2.dataFormat = QNN_TENSOR_DATA_FORMAT_FLAT_BUFFER;
    t.v2.rank = 4;
    t.v2.dimensions = dims;
    uint8_t dynamic[] = {0, 0, 0, 0};
    t.v2.isDynamicDimensions = dynamic;
    assert(cell_tensor(t, rows, cols, channels));
    dynamic[1] = 1;
    assert(!cell_tensor(t, rows, cols, channels));
    t.v2.isDynamicDimensions = nullptr;
    t.v2.dataType = QNN_DATATYPE_FLOAT_32;
    assert(!cell_tensor(t, rows, cols, channels));
}

static void layouts(uint32_t side) {
    ZsrNet n;
    n.in_w = 3840 / side;
    n.in_h = 2160 / side;
    n.out_w = 1920;
    n.out_h = 1080;
    net_layout(n, false);
    const auto full = n.mem_size;
    assert(n.raw_out_off >= n.in_w * n.in_h);
    assert(n.lin_out_off == n.raw_out_off + 2076672);
    net_layout(n, true);
    assert(!n.lin_out_off && full - n.mem_size == 2076672);
    assert(n.mem_size == n.raw_out_off + 2076672);
    Qnn q{};
    assert(!net_exec(q, n, nullptr, nullptr, false)); // No linear output was negotiated.
}

static void negotiation() {
    zsr_npu_msg m{};
    m.in_w = 1280; m.in_h = 720; m.out_w = 1920; m.out_h = 1080;
    assert(!hello_error(m)); // v1 linear
    m.pad = ZSR_CELLS;
    assert(!hello_error(m)); // compact
    m.side = ZSR_KNOTS;
    m.seq = 20;
    assert(!hello_error(m));
    m.pad = 0;
    assert(hello_error(m) == ZSR_ERR_PROTO);
    m.pad = ZSR_CELLS;
    m.seq = 101;
    assert(hello_error(m) == ZSR_ERR_PROTO);
    m.seq = 0;
    m.side = ZSR_FEATURES;
    assert(hello_error(m) == ZSR_ERR_PROTO); // stale extension at a fixed geometry
    m.out_w = 2048; m.out_h = 1152;
    assert(!hello_error(m)); // same source now needs the continuous head
    m.pad = 0;
    assert(hello_error(m) == ZSR_ERR_PROTO);
    m.pad = ZSR_CELLS; m.side = 0;
    assert(hello_error(m) == ZSR_ERR_PROTO);
    m.out_w = 1920; m.out_h = 1080; m.pad = 0x1234;
    assert(hello_error(m) == ZSR_ERR_PROTO);
    m.in_w = 1920; m.in_h = 1080;
    assert(hello_error(m) == ZSR_ERR_SIZE);
}

static void packets() {
    int sv[2];
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sv));
    zsr_npu_msg m{}, got{};
    m.magic = ZSR_NPU_MAGIC;
    m.version = ZSR_NPU_VERSION;
    m.type = ZSR_MSG_RUN;
    m.seq = 7;
    assert(!receive_msg(sv[1], got, ZSR_MSG_RUN, 1));
    char bytes[sizeof(m)+1]{};
    memcpy(bytes, &m, sizeof(m));
    for (size_t len : {sizeof(m)-1, sizeof(m)+1}) {
        assert(write(sv[0], bytes, len) == (ssize_t)len);
        assert(!receive_msg(sv[1], got, ZSR_MSG_RUN, 50));
    }
    // A request never carries a descriptor.
    assert(send_msg(sv[0], m, sv[0]));
    assert(!receive_msg(sv[1], got, ZSR_MSG_RUN, 50));
    assert(send_msg(sv[0], m, -1));
    assert(!receive_msg(sv[1], got, ZSR_MSG_HELLO, 50));
    assert(send_msg(sv[0], m, -1));
    assert(receive_msg(sv[1], got, ZSR_MSG_RUN, 50));
    assert(got.seq == m.seq);
    // No reader. The bounded reply must fail instead of blocking the service.
    int queued = 0;
    while (send_msg(sv[0], m, -1)) ++queued;
    assert(queued && (errno == EAGAIN || errno == EWOULDBLOCK));
    close(sv[0]);
    close(sv[1]);
}

int main() {
    for (uint32_t side : {3, 4}) {
        assert(run_idle_ms(true, side) == 20000);
        layouts(side);
        tensors(1080 / side, 1920 / side, 4);
        tensors(1080 / side, 1920 / side, side * side);
    }
    assert(run_idle_ms(true, ZSR_FEATURES) == 90000);
    assert(run_idle_ms(false, ZSR_FEATURES) == 20000);
    ZsrNet n;
    n.side = ZSR_FEATURES;
    n.in_w = 1535;
    n.in_h = 863;
    n.out_w = 2048;
    n.out_h = 1152;
    auto align4k = [](size_t bytes) { return ((bytes + 4095) / 4096) * 4096; };
    net_layout(n, true);
    assert(!n.lin_out_off && n.raw_out_off == align4k(1535 * 863));
    assert(n.mem_size == n.raw_out_off + align4k(1535 * 863 * 8));
    n.side = ZSR_KNOTS;
    net_layout(n, true);
    assert(n.mem_size == n.raw_out_off + align4k(1535 * 863 * 4));
    assert(run_idle_ms(true, ZSR_KNOTS) == 90000);
    negotiation();
    packets();
}
