// Linux QAIRT host compiler only. Exercise the exact graph code used on Android.
#define main zsr_npud_entrypoint
#include "../../npu_sr/zsr_npud.cpp"
#undef main
#include "HTP/QnnHtpSystemContext.h"
#include <cassert>

static void encoding(const Qnn_Tensor_t& t, Qnn_ScaleOffset_t expected) {
    const auto& params = t.version == QNN_TENSOR_VERSION_1 ? t.v1.quantizeParams : t.v2.quantizeParams;
    assert(params.encodingDefinition == QNN_DEFINITION_DEFINED);
    assert(params.quantizationEncoding == QNN_QUANTIZATION_ENCODING_SCALE_OFFSET);
    const auto& actual = params.scaleOffsetEncoding;
    assert(actual.offset == expected.offset && fabsf(actual.scale - expected.scale) <= 1e-6f * expected.scale);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    const unsigned target = atoi(argv[1]);
    assert(target == 73 || target == 81);
    const QnnInterface_t **providers = nullptr;
    uint32_t count = 0;
    assert(QnnInterface_getProviders(&providers, &count) == QNN_SUCCESS && count);
    const QnnSystemInterface_t **system = nullptr;
    assert(QnnSystemInterface_getProviders(&system, &count) == QNN_SUCCESS && count);
    Qnn q;
    q.sys = system[0]->QNN_SYSTEM_INTERFACE_VER_NAME;
    q.api = providers[0]->QNN_INTERFACE_VER_NAME;
    assert(q.api.logCreate(qnn_log, QNN_LOG_LEVEL_ERROR, &q.log) == QNN_SUCCESS);
    assert(q.api.backendCreate(q.log, nullptr, &q.backend) == QNN_SUCCESS);
    QnnHtpDevice_CustomConfig_t soc{};
    soc.option = QNN_HTP_DEVICE_CONFIG_OPTION_SOC;
    soc.socModel = target == 73 ? 66 : 87;
    QnnDevice_Config_t config = QNN_DEVICE_CONFIG_INIT;
    config.option = QNN_DEVICE_CONFIG_OPTION_CUSTOM;
    config.customConfig = &soc;
    const QnnDevice_Config_t *configs[] = {&config, nullptr};
    assert(q.api.deviceCreate(q.log, configs, &q.device) == QNN_SUCCESS);

    const uint32_t cases[][2] = {
        {1440, 810}, {1536, 864}, {1079, 607}, {1080, 1784}, {129, 81}, {97, 67}, {64, 64}
    };
    for (int knots = 0; knots < 2; ++knots) for (const auto& [w, h] : cases) {
        const int channels = knots ? 4 : 8;
        const auto ow = std::max(1920u,w), oh = std::max(1080u,h+1);
        ZsrNet n;
        assert(q.api.contextCreate(q.backend, q.device, nullptr, &n.ctx) == QNN_SUCCESS);
        assert(n.continuous.build(q, n.ctx, w, h, n.in, n.out, knots ? 20 : -1, ow, oh));
        // Each source uses its own symmetric halo. Lite must keep exactly one pixel.
        if (knots) {
            assert(n.continuous.kernels == 4);
            assert(KnotModel::first_channels == 32 && KnotModel::channels == 16 && KnotModel::side == 5);
        }
        const uint32_t r = knots ? KnotModel::side/2 : 1;
        const uint32_t border[] = {0, 0, r, r, r, r, 0, 0};
        assert(!memcmp(n.continuous.border, border, sizeof border));
        assert(n.in.size() == 1 && cell_tensor(n.in[0], h, w, 1));
        assert(n.out.size() == 1 && cell_tensor(n.out[0], h, w, channels));
        Qnn_ContextBinarySize_t size = 0;
        assert(q.api.contextGetBinarySize(n.ctx, &size) == QNN_SUCCESS && size);
        n.ctxbin.resize(size);
        Qnn_ContextBinarySize_t written = 0;
        assert(q.api.contextGetBinary(n.ctx, n.ctxbin.data(), size, &written) == QNN_SUCCESS && written);
        assert(q.sys.systemContextCreate(&n.sysctx) == QNN_SUCCESS);
        const QnnSystemContext_BinaryInfo_t *info = nullptr;
        assert(q.sys.systemContextGetMetaData(n.sysctx, n.ctxbin.data(), written, &info) == QNN_SUCCESS);
        assert(info && info->version == QNN_SYSTEM_CONTEXT_BINARY_INFO_VERSION_3);
        const auto& meta = info->contextBinaryInfoV3;
        assert(meta.socModel == soc.socModel && meta.numGraphs == 1 && meta.graphs);
        auto *blob = static_cast<QnnHtpSystemContext_ContextBlobInfo_t *>(meta.contextMetadata);
        assert(blob && blob->version == QNN_SYSTEM_CONTEXT_HTP_CONTEXT_INFO_BLOB_VERSION_V1);
        assert(blob->contextBinaryContextBlobInfoV1.dspArch == target);
        assert(meta.graphs[0].version == QNN_SYSTEM_CONTEXT_GRAPH_INFO_VERSION_3);
        const auto& graph = meta.graphs[0].graphInfoV3;
        assert(graph.numGraphInputs == 1 && cell_tensor(graph.graphInputs[0], h, w, 1));
        assert(graph.numGraphOutputs == 1 && cell_tensor(graph.graphOutputs[0], h, w, channels));
        encoding(graph.graphInputs[0], {1.f / 255.f, 0});
        if (knots) encoding(graph.graphOutputs[0], {KnotModel::range/127, -128});
        else encoding(graph.graphOutputs[0], {GRID_ACT1});
        printf("v%u %ux%u %d channels %llu bytes\n", target, w, h, channels, (unsigned long long)written);
        net_free(q, n);
    }
    qnn_close(q);
}
