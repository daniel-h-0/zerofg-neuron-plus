/*
 * QNN HTP worker for shared knots, continuous Grid Lite and fixed ZeroSR15 and
 * ZeroSR20 models. The app passes an already connected socket. The independent
 * benchmark and service use the same rpcmem DMA-BUF tensor layout. The
 * platform controls DSP availability throughout the session.
 */
#include "knot_cache.h"
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <string>
#include <vector>

#include "HTP/QnnHtpDevice.h"
#include "HTP/QnnHtpGraph.h"
#include "HTP/QnnHtpMem.h"
#include "HTP/QnnHtpPerfInfrastructure.h"
#include "QnnInterface.h"
#include "QnnOpDef.h"
#include "QnnMem.h"
#include "QnnModel.hpp"
#include "System/QnnSystemInterface.h"

#define ZSR_NPU_NO_CLIENT
#include "zsr_npu_proto.h"
#include "../compositor/zsr_unfold.h"

using namespace qnn_wrapper_api;

namespace {
const char* kGraph = "thor_npu_selftest";
volatile sig_atomic_t g_stop = 0;
void on_sig(int) { g_stop = 1; }
double now_s() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

void say(const char* fmt, ...) {
    timespec t; clock_gettime(CLOCK_REALTIME, &t); tm g; gmtime_r(&t.tv_sec, &g);
    fprintf(stderr, "[%02d:%02d:%02d.%03ld] zsr_npud: ", g.tm_hour, g.tm_min, g.tm_sec, t.tv_nsec / 1000000);
    va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fputc('\n', stderr); fflush(stderr);
}
void qnn_log(const char* fmt, QnnLog_Level_t level, uint64_t, va_list args) {
    if (level > QNN_LOG_LEVEL_WARN) return;
    fprintf(stderr, "  qnn[%d] ", (int)level); vfprintf(stderr, fmt, args); fputc('\n', stderr);
}

bool read_file(const std::string& path, std::vector<uint8_t>& out) {
    FILE* f = fopen(path.c_str(), "rb"); if (!f) return false;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return false; }
    out.resize((size_t)sz);
    bool ok = fread(out.data(), 1, out.size(), f) == out.size();
    fclose(f);
    return ok;
}

/* Fold RGBA8 (in_w x in_h) into 2x2 cell-packed BT.709 luma [in_h/2, in_w/2, 4] */
void fold_rgba_to_in8(const uint8_t* rgba, uint32_t w, uint32_t h, uint8_t* dst) {
    const uint32_t ch = h / 2, cw = w / 2;
    auto luma = [](const uint8_t* p) -> uint8_t {
        /* BT.709 exact rounded integer coefficients: 0.2126*R + 0.7152*G + 0.0722*B */
        uint32_t v = 13933u * p[0] + 46871u * p[1] + 4732u * p[2] + 32768u;
        return (uint8_t)(v >> 16);
    };
    for (uint32_t cy = 0; cy < ch; cy++) {
        const uint8_t* r0 = rgba + (size_t)(cy * 2) * w * 4;
        const uint8_t* r1 = rgba + (size_t)(cy * 2 + 1) * w * 4;
        uint8_t* out = dst + (size_t)cy * cw * 4;
        for (uint32_t cx = 0; cx < cw; cx++) {
            const uint8_t* p00 = r0 + (size_t)(cx * 2) * 4;
            const uint8_t* p01 = p00 + 4;
            const uint8_t* p10 = r1 + (size_t)(cx * 2) * 4;
            const uint8_t* p11 = p10 + 4;
            out[0] = luma(p00);
            out[1] = luma(p01);
            out[2] = luma(p10);
            out[3] = luma(p11);
            out += 4;
        }
    }
}

typedef ModelError_t (*ComposeFn)(Qnn_BackendHandle_t, QNN_INTERFACE_VER_TYPE, Qnn_ContextHandle_t,
                                  const GraphConfigInfo_t**, const uint32_t, GraphInfoPtr_t**, uint32_t*,
                                  bool, QnnLog_Callback_t, QnnLog_Level_t);
typedef ModelError_t (*FreeGraphsFn)(GraphInfoPtr_t**, uint32_t);

struct Qnn {
    QNN_INTERFACE_VER_TYPE api{};
    QNN_SYSTEM_INTERFACE_VER_TYPE sys{};
    bool has_sys = false;
    Qnn_LogHandle_t log = nullptr;
    Qnn_BackendHandle_t backend = nullptr;
    Qnn_DeviceHandle_t device = nullptr;
    QnnHtpDevice_PerfInfrastructure_t perf{};
    uint32_t power_id = 0;
    bool power_id_created = false;
    bool power = false;
    void* (*rpc_alloc)(int, uint32_t, int) = nullptr;
    void (*rpc_free)(void*) = nullptr;
    int (*rpc_to_fd)(void*) = nullptr;
};

// The app check inherits stderr. Only fixed tags may reach its shareable
// report. Record the last operation even if a vendor call terminates the worker.
bool report_startup = false;
void startup(const char* stage) {
    if (report_startup) fprintf(stderr, "zero_sr_stage=%s\n", stage);
}

bool qnn_open(Qnn& q) {
    startup("loader");
    void* lib = dlopen("libQnnHtp.so", RTLD_NOW | RTLD_GLOBAL);
    if (!lib) { say("libQnnHtp.so: %s", dlerror()); return false; }
    startup("provider");
    typedef Qnn_ErrorHandle_t (*GetProv)(const QnnInterface_t***, uint32_t*);
    GetProv get = (GetProv)dlsym(lib, "QnnInterface_getProviders");
    const QnnInterface_t** prov = nullptr; uint32_t n = 0;
    if (!get || get(&prov, &n) != QNN_SUCCESS || !n) { say("no QNN interface provider"); return false; }
    q.api = prov[0]->QNN_INTERFACE_VER_NAME;

    if (void* slib = dlopen("libQnnSystem.so", RTLD_NOW)) {
        typedef Qnn_ErrorHandle_t (*SysProv)(const QnnSystemInterface_t***, uint32_t*);
        SysProv sget = (SysProv)dlsym(slib, "QnnSystemInterface_getProviders");
        const QnnSystemInterface_t** sp = nullptr; uint32_t ns = 0;
        if (sget && sget(&sp, &ns) == QNN_SUCCESS && ns) {
            q.sys = sp[0]->QNN_SYSTEM_INTERFACE_VER_NAME;
            q.has_sys = true;
        }
    }
    startup("backend");
    if (q.api.logCreate(qnn_log, QNN_LOG_LEVEL_WARN, &q.log) != QNN_SUCCESS) q.log = nullptr;
    if (q.api.backendCreate(q.log, nullptr, &q.backend) != QNN_SUCCESS) { say("backendCreate failed"); return false; }
    startup("device");
    Qnn_ErrorHandle_t e = q.api.deviceCreate(q.log, nullptr, &q.device);
    if (e != QNN_SUCCESS) { say("deviceCreate failed %lu (is Kit cDSP running?)", (unsigned long)e); return false; }

    QnnDevice_Infrastructure_t infra = nullptr;
    if (q.api.deviceGetInfrastructure(&infra) == QNN_SUCCESS && infra) {
        q.perf = ((QnnHtpDevice_Infrastructure_t*)infra)->perfInfra;
        if (q.perf.createPowerConfigId && q.perf.setPowerConfig && q.perf.destroyPowerConfigId &&
            q.perf.createPowerConfigId(0, 0, &q.power_id) == QNN_SUCCESS) {
            q.power_id_created = true;
            QnnHtpPerfInfrastructure_PowerConfig_t dcvs{};
            dcvs.option = QNN_HTP_PERF_INFRASTRUCTURE_POWER_CONFIGOPTION_DCVS_V3;
            dcvs.dcvsV3Config.contextId = q.power_id;
            dcvs.dcvsV3Config.setDcvsEnable = 1; dcvs.dcvsV3Config.dcvsEnable = 0;
            dcvs.dcvsV3Config.powerMode = QNN_HTP_PERF_INFRASTRUCTURE_POWERMODE_PERFORMANCE_MODE;
            dcvs.dcvsV3Config.setSleepLatency = 1; dcvs.dcvsV3Config.sleepLatency = 40;
            dcvs.dcvsV3Config.setSleepDisable = 1; dcvs.dcvsV3Config.sleepDisable = 1;
            dcvs.dcvsV3Config.setBusParams = 1;
            dcvs.dcvsV3Config.busVoltageCornerMin = dcvs.dcvsV3Config.busVoltageCornerTarget =
                dcvs.dcvsV3Config.busVoltageCornerMax = DCVS_VOLTAGE_VCORNER_MAX_VOLTAGE_CORNER;
            dcvs.dcvsV3Config.setCoreParams = 1;
            dcvs.dcvsV3Config.coreVoltageCornerMin = dcvs.dcvsV3Config.coreVoltageCornerTarget =
                dcvs.dcvsV3Config.coreVoltageCornerMax = DCVS_VOLTAGE_VCORNER_MAX_VOLTAGE_CORNER;
            QnnHtpPerfInfrastructure_PowerConfig_t lat{};
            lat.option = QNN_HTP_PERF_INFRASTRUCTURE_POWER_CONFIGOPTION_RPC_CONTROL_LATENCY;
            lat.rpcControlLatencyConfig = 100;
            // Keep the clock and control-latency votes. Leave polling to the
            // driver so a short graph does not keep its caller spinning.
            const QnnHtpPerfInfrastructure_PowerConfig_t* cfg[] = {&dcvs, &lat, nullptr};
            q.power = (q.perf.setPowerConfig(q.power_id, cfg) == QNN_SUCCESS);
        }
    }
    if (!q.power) say("warn: HTP performance power vote refused; running at default clocks");

    startup("rpc");
    void* rpc = dlopen("libcdsprpc.so", RTLD_NOW);
    if (rpc) {
        q.rpc_alloc = (void* (*)(int, uint32_t, int))dlsym(rpc, "rpcmem_alloc");
        q.rpc_free  = (void (*)(void*))dlsym(rpc, "rpcmem_free");
        q.rpc_to_fd = (int (*)(void*))dlsym(rpc, "rpcmem_to_fd");
    }
    if (!q.rpc_alloc || !q.rpc_free || !q.rpc_to_fd) { say("no rpcmem in libcdsprpc.so"); return false; }
    return true;
}

void qnn_close(Qnn& q) {
    if (q.power_id_created) q.perf.destroyPowerConfigId(q.power_id);
    if (q.device)  q.api.deviceFree(q.device);
    if (q.backend) q.api.backendFree(q.backend);
    if (q.log)     q.api.logFree(q.log);
    q = Qnn{};
}

// A transposed cell grid has the same byte count but produces the wrong
// spatial correction. Validate the actual NHWC shape before registration.
bool cell_tensor(const Qnn_Tensor_t& t, uint32_t rows, uint32_t cols, uint32_t channels) {
    auto matches = [&](const auto& v) {
        return v.rank == 4 && v.dimensions && v.dataFormat == QNN_TENSOR_DATA_FORMAT_FLAT_BUFFER &&
            (v.dataType == QNN_DATATYPE_UFIXED_POINT_8 || v.dataType == QNN_DATATYPE_UINT_8) &&
            v.dimensions[0] == 1 && v.dimensions[1] == rows &&
            v.dimensions[2] == cols && v.dimensions[3] == channels;
    };
    if (t.version == QNN_TENSOR_VERSION_1) return matches(t.v1);
    if (t.version != QNN_TENSOR_VERSION_2 || !matches(t.v2)) return false;
    if (t.v2.isDynamicDimensions) {
        for (int i = 0; i < 4; ++i) if (t.v2.isDynamicDimensions[i]) return false;
    }
    return true;
}

#include "grid_graph.h"

struct ZsrNet {
    GridGraph continuous;
    uint32_t in_w = 0, in_h = 0, out_w = 0, out_h = 0, side = 0;
    Qnn_ContextHandle_t ctx = nullptr;
    std::vector<uint8_t> ctxbin;
    QnnSystemContext_Handle_t sysctx = nullptr;
    void* lib = nullptr;
    FreeGraphsFn free_graphs = nullptr;
    GraphInfoPtr_t* graphs = nullptr;
    uint32_t ngraphs = 0;
    Qnn_GraphHandle_t graph = nullptr;
    std::vector<Qnn_Tensor_t> in, out;
    uint8_t* mem = nullptr;
    int fd = -1;
    size_t in_off = 0, raw_out_off = 0, lin_out_off = 0, mem_size = 0;
    Qnn_MemHandle_t hin = nullptr, hout = nullptr;
    bool from_cache = false;
};

void net_free(Qnn& q, ZsrNet& n) {
    std::vector<Qnn_MemHandle_t> hs;
    if (n.hin) hs.push_back(n.hin);
    if (n.hout) hs.push_back(n.hout);
    if (!hs.empty() && n.ctx) q.api.memDeRegister(hs.data(), (uint32_t)hs.size());
    if (n.graphs && n.free_graphs) n.free_graphs(&n.graphs, n.ngraphs);
    if (n.ctx) q.api.contextFree(n.ctx, nullptr);
    if (n.sysctx) q.sys.systemContextFree(n.sysctx);
    if (n.mem) q.rpc_free(n.mem);
    if (n.lib) dlclose(n.lib);
    n = ZsrNet{};
}

bool restore_context(Qnn& q, ZsrNet& n, const char *expected) {
    const QnnSystemContext_BinaryInfo_t* bi = nullptr; Qnn_ContextBinarySize_t isz = 0;
    startup("metadata");
    bool ok = q.sys.systemContextCreate(&n.sysctx) == QNN_SUCCESS &&
              q.sys.systemContextGetBinaryInfo(n.sysctx, n.ctxbin.data(), n.ctxbin.size(), &bi, &isz) == QNN_SUCCESS && bi;
    if (ok) startup("restore");
    if (ok && q.api.contextCreateFromBinary(q.backend, q.device, nullptr, n.ctxbin.data(), n.ctxbin.size(), &n.ctx, nullptr) != QNN_SUCCESS) {
        ok = false;
    }
    bool found = false;
    if (ok) {
        startup("graph");
        uint32_t ng = 0; const QnnSystemContext_GraphInfo_t* gs = nullptr;
        if (bi->version == QNN_SYSTEM_CONTEXT_BINARY_INFO_VERSION_1) { ng = bi->contextBinaryInfoV1.numGraphs; gs = bi->contextBinaryInfoV1.graphs; }
        else if (bi->version == QNN_SYSTEM_CONTEXT_BINARY_INFO_VERSION_2) { ng = bi->contextBinaryInfoV2.numGraphs; gs = bi->contextBinaryInfoV2.graphs; }
        else if (bi->version == QNN_SYSTEM_CONTEXT_BINARY_INFO_VERSION_3) { ng = bi->contextBinaryInfoV3.numGraphs; gs = bi->contextBinaryInfoV3.graphs; }
        for (uint32_t k = 0; gs && k < ng && !found; k++) {
            const auto& gi = gs[k];
            const char* name = nullptr; const Qnn_Tensor_t *in = nullptr, *out = nullptr; uint32_t nin = 0, nout = 0;
            if (gi.version == QNN_SYSTEM_CONTEXT_GRAPH_INFO_VERSION_1) {
                name = gi.graphInfoV1.graphName; in = gi.graphInfoV1.graphInputs; nin = gi.graphInfoV1.numGraphInputs;
                out = gi.graphInfoV1.graphOutputs; nout = gi.graphInfoV1.numGraphOutputs;
            } else if (gi.version == QNN_SYSTEM_CONTEXT_GRAPH_INFO_VERSION_2) {
                name = gi.graphInfoV2.graphName; in = gi.graphInfoV2.graphInputs; nin = gi.graphInfoV2.numGraphInputs;
                out = gi.graphInfoV2.graphOutputs; nout = gi.graphInfoV2.numGraphOutputs;
            } else if (gi.version == QNN_SYSTEM_CONTEXT_GRAPH_INFO_VERSION_3) {
                name = gi.graphInfoV3.graphName; in = gi.graphInfoV3.graphInputs; nin = gi.graphInfoV3.numGraphInputs;
                out = gi.graphInfoV3.graphOutputs; nout = gi.graphInfoV3.numGraphOutputs;
            }
            if (name && !strcmp(name, expected) && nin == 1 && nout == 1 && in && out &&
                (n.side != ZSR_KNOTS || (cell_tensor(*in, n.in_h, n.in_w, 1) &&
                                         cell_tensor(*out, n.in_h, n.in_w, 4))) &&
                q.api.graphRetrieve(n.ctx, name, &n.graph) == QNN_SUCCESS) {
                n.in.assign(in, in + nin); n.out.assign(out, out + nout);
                found = true;
            }
        }
    }
    if (!found) {
        if (n.ctx) { q.api.contextFree(n.ctx, nullptr); n.ctx = nullptr; }
        if (n.sysctx) { q.sys.systemContextFree(n.sysctx); n.sysctx = nullptr; }
        n.ctxbin.clear(); n.graph = nullptr; n.in.clear(); n.out.clear();
    }
    return found;
}

bool load_cached(Qnn& q, ZsrNet& n, const std::string& path) {
    startup("context_file");
    return q.has_sys && read_file(path, n.ctxbin) && restore_context(q, n, kGraph);
}

void save_knots(Qnn& q, ZsrNet& n, const KnotCache& cache) {
    Qnn_ContextBinarySize_t size = 0, used = 0;
    if (!cache.enabled() || !q.api.contextGetBinarySize || !q.api.contextGetBinary ||
        q.api.contextGetBinarySize(n.ctx, &size) != QNN_SUCCESS || !size ||
        size > KnotCache::limit) return;
    std::vector<uint8_t> data(size);
    if (q.api.contextGetBinary(n.ctx, data.data(), size, &used) != QNN_SUCCESS ||
        !used || used > size) return;
    data.resize(used);
    if (cache.write_binary(data)) say("cached shared_knots (%zu bytes)", data.size());
}

void net_layout(ZsrNet& n, bool cells_only) {
    auto align4k = [](size_t v) { return (v + 4095u) & ~(size_t)4095u; };
    const size_t output = align4k(zsr_result_bytes(n.in_w, n.in_h, n.out_w, n.out_h, n.side == ZSR_KNOTS));
    n.in_off = 0;
    n.raw_out_off = align4k((size_t)n.in_w * n.in_h);
    n.lin_out_off = cells_only ? 0 : n.raw_out_off + output;
    n.mem_size = n.raw_out_off + (cells_only ? output : 2 * output);
}

bool write_file(const std::string& path, const uint8_t* data, size_t size) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = fwrite(data, 1, size, f) == size;
    return fclose(f) == 0 && ok;
}

bool net_build(Qnn& q, ZsrNet& n, const std::string& dir, uint32_t in_w, uint32_t in_h, uint32_t out_w,
               uint32_t out_h, int opt, bool no_cache, bool cells_only = false, int knot_pct = -1,
               bool private_session = false) {
    double t0 = now_s();
    const uint32_t side = zsr_model(in_w, in_h, out_w, out_h, knot_pct >= 0);
    if (!side || knot_pct < -1 || knot_pct > 100 || (zsr_linear_input(side) && !cells_only)) {
        say("unsupported geometry %ux%u -> %ux%u", in_w, in_h, out_w, out_h);
        return false;
    }
    const std::string sub = side == 3 ? "zerosr15" : side == 4 ? "zerosr20" :
                            side == ZSR_KNOTS ? "shared_knots" : "continuous_grid_lite";

    n.in_w = in_w; n.in_h = in_h; n.out_w = out_w; n.out_h = out_h; n.side = side;
    std::string ctx_path = dir + "/ctx/" + sub + "_opt" + std::to_string(opt) + ".ctx";

    // Only private sessions may persist compiled knots. Probes and
    // shared services still compile them from scratch. Keep side 5 and
    // the packaged fixed-ratio contexts independent of this cache.
    KnotCache cache;
    if (private_session && !no_cache && side == ZSR_KNOTS && q.has_sys && q.api.backendGetBuildId) {
        const char *backend = nullptr;
        if (q.api.backendGetBuildId(&backend) == QNN_SUCCESS)
            cache.select(dir, backend, in_w, in_h, out_w, out_h, knot_pct);
    }
    if (cache.read_binary(n.ctxbin) && restore_context(q, n, "zerosr_knots")) {
        n.from_cache = true;
    } else if (zsr_linear_input(side)) {
        if (q.api.contextCreate(q.backend, q.device, nullptr, &n.ctx) != QNN_SUCCESS ||
            !n.continuous.build(q, n.ctx, in_w, in_h, n.in, n.out, knot_pct, out_w, out_h)) return false;
        n.graph = n.continuous.graph;
    } else if (!no_cache && load_cached(q, n, ctx_path)) {
        n.from_cache = true;
    } else {
        if (q.api.contextCreate(q.backend, q.device, nullptr, &n.ctx) != QNN_SUCCESS) { say("contextCreate failed"); return false; }
        std::string lib_path = dir + "/libthor_npu_selftest.so";
        std::string plan_path = dir + "/" + sub + "/plan.txt";
        std::string quant_path = dir + "/" + sub + "/quant.txt";
        n.lib = dlopen(lib_path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!n.lib) { say("dlopen %s: %s", lib_path.c_str(), dlerror()); return false; }
        ComposeFn fn = (ComposeFn)dlsym(n.lib, "QnnModel_composeGraphs");
        n.free_graphs = (FreeGraphsFn)dlsym(n.lib, "QnnModel_freeGraphsInfo");
        if (!fn) { say("missing QnnModel_composeGraphs"); return false; }

        setenv("THOR_NPU_ST", "plan", 1);
        setenv("THOR_NPU_ST_C", "4", 1);
        setenv("THOR_NPU_ST_H", std::to_string(in_h / 2).c_str(), 1);
        setenv("THOR_NPU_ST_W", std::to_string(in_w / 2).c_str(), 1);
        setenv("THOR_NPU_ST_PLAN", plan_path.c_str(), 1);
        setenv("THOR_NPU_ST_QUANT", quant_path.c_str(), 1);
        setenv("THOR_NPU_ST_BORDER", "edge", 1);
        unsetenv("THOR_NPU_ST_BIAS"); unsetenv("THOR_NPU_ST_DENSE"); unsetenv("THOR_NPU_ST_A16");

        QnnHtpGraph_CustomConfig_t hc = QNN_HTP_GRAPH_CUSTOM_CONFIG_INIT;
        hc.option = QNN_HTP_GRAPH_CONFIG_OPTION_OPTIMIZATION;
        hc.optimizationOption.type = QNN_HTP_GRAPH_OPTIMIZATION_TYPE_FINALIZE_OPTIMIZATION_FLAG;
        hc.optimizationOption.floatValue = (float)opt;
        QnnGraph_Config_t gc = QNN_GRAPH_CONFIG_INIT;
        gc.option = QNN_GRAPH_CONFIG_OPTION_CUSTOM; gc.customConfig = &hc;
        const QnnGraph_Config_t* gcfg[] = {&gc, nullptr};
        GraphConfigInfo_t ginfo; ginfo.graphName = (char*)kGraph; ginfo.graphConfigs = gcfg;
        const GraphConfigInfo_t* ginfos[] = {&ginfo};

        if (fn(q.backend, q.api, n.ctx, opt >= 0 ? ginfos : nullptr, opt >= 0 ? 1 : 0,
               &n.graphs, &n.ngraphs, false, qnn_log, QNN_LOG_LEVEL_WARN) != MODEL_NO_ERROR || !n.ngraphs) {
            say("composeGraphs failed for %s", sub.c_str()); return false;
        }
        GraphInfo_t* gi = n.graphs ? n.graphs[0] : nullptr;
        if (!gi || !gi->graph || !gi->inputTensors || gi->numInputTensors != 1 ||
            !gi->outputTensors || gi->numOutputTensors != 1) return false;
        Qnn_ErrorHandle_t e = q.api.graphFinalize(gi->graph, nullptr, nullptr);
        if (e != QNN_SUCCESS) { say("graphFinalize failed: %lu", (unsigned long)e); return false; }
        n.graph = gi->graph;
        n.in.assign(gi->inputTensors, gi->inputTensors + gi->numInputTensors);
        n.out.assign(gi->outputTensors, gi->outputTensors + gi->numOutputTensors);

        if (!no_cache) {
            Qnn_ContextBinarySize_t bs = 0, wr = 0;
            if (q.api.contextGetBinarySize(n.ctx, &bs) == QNN_SUCCESS && bs > 0) {
                std::vector<uint8_t> buf(bs);
                if (q.api.contextGetBinary(n.ctx, buf.data(), bs, &wr) == QNN_SUCCESS) {
                    mkdir((dir + "/ctx").c_str(), 0755);
                    const std::string tmp = ctx_path + ".tmp";
                    if (write_file(tmp, buf.data(), wr) && rename(tmp.c_str(), ctx_path.c_str()) == 0) {
                        say("cached context %s (%llu bytes)", ctx_path.c_str(), (unsigned long long)wr);
                    } else {
                        say("could not cache context %s: %s", ctx_path.c_str(), strerror(errno));
                        unlink(tmp.c_str());
                    }
                }
            }
        }
    }

    startup("tensor");
    if (n.in.size() != 1 || n.out.size() != 1 ||
        (zsr_linear_input(side) ?
          (!cell_tensor(n.in[0], in_h, in_w, 1) || !cell_tensor(n.out[0], in_h, in_w, side == ZSR_KNOTS ? 4 : 8)) :
          (!cell_tensor(n.in[0], in_h/2, in_w/2, 4) || !cell_tensor(n.out[0], in_h/2, in_w/2, side*side)))) {
        say("unexpected tensor layout for %s", sub.c_str());
        return false;
    }

    if (!n.from_cache) save_knots(q, n, cache);
    net_layout(n, cells_only);
    startup("allocate");
    n.mem = (uint8_t*)q.rpc_alloc(25, 1, (int)n.mem_size);
    n.fd = n.mem ? q.rpc_to_fd(n.mem) : -1;
    if (!n.mem || n.fd < 0) { say("rpcmem_alloc failed (%zu B)", n.mem_size); return false; }
    memset(n.mem, 128, n.mem_size);

    startup("register");
    for (int k = 0; k < 2; k++) {
        Qnn_Tensor_t& t = k ? n.out[0] : n.in[0];
        QnnMemHtp_Descriptor_t hd{};
        hd.type = QNN_HTP_MEM_SHARED_BUFFER;
        hd.size = n.mem_size;
        hd.sharedBufferConfig.fd = n.fd;
        hd.sharedBufferConfig.offset = (uint64_t)(k ? n.raw_out_off : n.in_off);
        Qnn_MemDescriptor_t d = QNN_MEM_DESCRIPTOR_INIT;
        const bool v2 = t.version == QNN_TENSOR_VERSION_2;
        d.memShape.numDim = 4;
        d.memShape.dimSize = v2 ? t.v2.dimensions : t.v1.dimensions;
        d.dataType = v2 ? t.v2.dataType : t.v1.dataType;
        d.memType = QNN_MEM_TYPE_CUSTOM;
        d.customInfo = &hd;
        Qnn_MemHandle_t& handle = k ? n.hout : n.hin;
        if (q.api.memRegister(n.ctx, &d, 1, &handle) != QNN_SUCCESS) { say("memRegister failed k=%d", k); return false; }
        auto bind = [handle](auto& v) {
            v.memType = QNN_TENSORMEMTYPE_MEMHANDLE;
            v.memHandle = handle;
        };
        if (v2) bind(t.v2); else bind(t.v1);
    }

    say("%s %s (%ux%u -> %ux%u, side=%u) in %.1f ms, rpcmem=%zu B",
        n.from_cache ? "loaded cached" : "finalized", sub.c_str(),
        in_w, in_h, out_w, out_h, side, (now_s() - t0) * 1e3, n.mem_size);
    return true;
}

bool net_exec(Qnn& q, ZsrNet& n, uint32_t* exec_us, uint32_t* unfold_us, bool cells=false) {
    if (!cells && !n.lin_out_off) return false;
    double t0 = now_s();
    Qnn_ErrorHandle_t e = q.api.graphExecute(n.graph, n.in.data(), 1, n.out.data(), 1, nullptr, nullptr);
    double t1 = now_s();
    if (e != QNN_SUCCESS) { say("graphExecute failed: %lu", (unsigned long)e); return false; }
    if (!cells) {
        if (n.side == 3) unfold_zsr15(n.mem + n.raw_out_off, n.in_h / 2, n.in_w / 2, n.mem + n.lin_out_off);
        else             unfold_zsr20(n.mem + n.raw_out_off, n.in_h / 2, n.in_w / 2, n.mem + n.lin_out_off);
    }
    double t2 = now_s();
    if (exec_us)   *exec_us   = (uint32_t)((t1 - t0) * 1e6);
    if (unfold_us) *unfold_us = (uint32_t)((t2 - t1) * 1e6);
    return true;
}

bool send_msg(int fd, const zsr_npu_msg& m, int pass_fd) {
    alignas(cmsghdr) char cbuf[CMSG_SPACE(sizeof(int))]{};
    iovec io = {(void*)&m, sizeof(m)};
    msghdr h{}; h.msg_iov = &io; h.msg_iovlen = 1;
    if (pass_fd >= 0) {
        h.msg_control = cbuf; h.msg_controllen = sizeof(cbuf);
        cmsghdr* cm = CMSG_FIRSTHDR(&h);
        cm->cmsg_level = SOL_SOCKET; cm->cmsg_type = SCM_RIGHTS; cm->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(cm), &pass_fd, sizeof(int));
    }
    // Only one request may be outstanding. A full send buffer means the
    // other end is no longer consuming completions.
    return sendmsg(fd, &h, MSG_NOSIGNAL | MSG_DONTWAIT) == (ssize_t)sizeof(m);
}

bool receive_msg(int fd, zsr_npu_msg& m, uint32_t type, int timeout_ms) {
    const double until = now_s() + timeout_ms * 1e-3;
    pollfd p = {fd, POLLIN, 0};
    while (!g_stop && timeout_ms > 0) {
        int rc = poll(&p, 1, timeout_ms);
        if (rc > 0) {
            iovec io{&m, sizeof(m)};
            msghdr h{};
            h.msg_iov = &io; h.msg_iovlen = 1;
            const ssize_t got = recvmsg(fd, &h, MSG_DONTWAIT);
            if (got >= 0) {
                return got == (ssize_t)sizeof(m) && !(h.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) &&
                    m.magic == ZSR_NPU_MAGIC && m.version == ZSR_NPU_VERSION && m.type == type;
            }
        }
        if (!rc || (errno != EINTR && errno != EAGAIN)) return false;
        timeout_ms = (int)ceil(1000 * (until - now_s()));
    }
    return false;
}

// A private continuous graph can sit idle through a long game load. A
// closed socket still releases it immediately. Keep shared service slots
// and the original fixed-size workers on their previous timeout.
int run_idle_ms(bool dedicated, uint32_t side) {
    return dedicated && zsr_linear_input(side) ? 90000 : 20000;
}

// A side-5 request must be explicit and compact. A stale side-5 HELLO at
// either fixed geometry would otherwise negotiate a completely different
// buffer layout. Legacy fixed clients leave both extension words zero.
uint32_t hello_error(const zsr_npu_msg& m) {
    const unsigned side = zsr_side(m.in_w, m.in_h, m.out_w, m.out_h);
    if (!side) return ZSR_ERR_SIZE;
    if (m.side == ZSR_KNOTS)
        return (m.pad == ZSR_CELLS && m.seq <= 100) ? 0 : ZSR_ERR_PROTO;
    if ((m.pad && m.pad != ZSR_CELLS) || (m.side && m.side != side) ||
        (side == ZSR_FEATURES && (m.side != side || m.pad != ZSR_CELLS))) return ZSR_ERR_PROTO;
    return 0;
}

int serve_client(Qnn& q, const std::string& dir, int cfd, int opt, bool no_cache) {
    zsr_npu_msg m{};
    startup("hello");
    const uint32_t error = receive_msg(cfd, m, ZSR_MSG_HELLO, 5000) ? hello_error(m) : (uint32_t)ZSR_ERR_PROTO;
    if (error) {
        zsr_npu_msg f{}; f.magic = ZSR_NPU_MAGIC; f.version = ZSR_NPU_VERSION; f.type = ZSR_MSG_FAIL; f.status = error;
        send_msg(cfd, f, -1);
        return 1;
    }
    ZsrNet net;
    const bool cells_only = m.pad == ZSR_CELLS;
    if (!net_build(q, net, dir, m.in_w, m.in_h, m.out_w, m.out_h, opt, no_cache, cells_only,
                   m.side == ZSR_KNOTS ? int(m.seq) : -1, !report_startup)) {
        zsr_npu_msg f{}; f.magic = ZSR_NPU_MAGIC; f.version = ZSR_NPU_VERSION; f.type = ZSR_MSG_FAIL; f.status = ZSR_ERR_PREPARE;
        send_msg(cfd, f, -1);
        net_free(q, net);
        return 1;
    }
    zsr_npu_msg r{};
    r.magic = ZSR_NPU_MAGIC; r.version = ZSR_NPU_VERSION; r.type = ZSR_MSG_READY;
    r.in_w = net.in_w; r.in_h = net.in_h; r.out_w = net.out_w; r.out_h = net.out_h;
    r.side = net.side;
    if (net.side == ZSR_KNOTS) r.seq = m.seq;
    r.in_off = (uint32_t)net.in_off;
    r.raw_out_off = (uint32_t)net.raw_out_off;
    r.lin_out_off = (uint32_t)net.lin_out_off;
    if (cells_only) r.pad = ZSR_CELLS;
    r.mem_size = net.mem_size;
    startup("ready");
    if (!send_msg(cfd, r, net.fd)) { net_free(q, net); return 1; }

    uint64_t frames = 0; double sum_exec = 0, sum_unf = 0;
    while (receive_msg(cfd, m, ZSR_MSG_RUN, run_idle_ms(true, net.side))) {
        zsr_npu_msg d{}; d.magic = ZSR_NPU_MAGIC; d.version = ZSR_NPU_VERSION; d.type = ZSR_MSG_DONE; d.seq = m.seq;
        if ((cells_only || m.pad) && m.pad != ZSR_CELLS) {
            d.type = ZSR_MSG_FAIL; d.status = ZSR_ERR_PROTO;
            send_msg(cfd, d, -1);
            break;
        }
        if (m.pad == ZSR_CELLS) d.pad = ZSR_CELLS;
        if (!net_exec(q, net, &d.exec_us, &d.unfold_us, d.pad == ZSR_CELLS)) {
            d.type = ZSR_MSG_FAIL; d.status = ZSR_ERR_EXEC;
            send_msg(cfd, d, -1);
            break;
        }
        if (!send_msg(cfd, d, -1)) break;
        frames++; sum_exec += d.exec_us * 1e-3; sum_unf += d.unfold_us * 1e-3;
    }
    if (frames) say("client done: %llu frames, HTP mean=%.2f ms, unfold mean=%.2f ms",
                    (unsigned long long)frames, sum_exec / frames, sum_unf / frames);
    net_free(q, net);
    return 0;
}

int run_bench(Qnn& q, const std::string& dir, int which, const std::string& in_rgba, const std::string& out_r8, int runs, int opt, bool no_cache) {
    uint32_t iw = (which == 15) ? 1280 : 960;
    uint32_t ih = (which == 15) ? 720  : 540;
    ZsrNet net;
    if (!net_build(q, net, dir, iw, ih, 1920, 1080, opt, no_cache)) { net_free(q, net); return 1; }

    std::vector<uint8_t> rgba((size_t)iw * ih * 4);
    if (!in_rgba.empty()) {
        FILE* f = fopen(in_rgba.c_str(), "rb");
        bool ok = f && fread(rgba.data(), 1, rgba.size(), f) == rgba.size();
        if (f) fclose(f);
        if (!ok) { say("failed reading %s (%zu B)", in_rgba.c_str(), rgba.size()); net_free(q, net); return 2; }
    } else {
        for (uint32_t y = 0; y < ih; y++) for (uint32_t x = 0; x < iw; x++) {
            size_t i = ((size_t)y * iw + x) * 4;
            rgba[i] = (uint8_t)((x * 255) / (iw - 1));
            rgba[i + 1] = (uint8_t)((y * 255) / (ih - 1));
            rgba[i + 2] = (uint8_t)(((x ^ y) * 3) & 255);
            rgba[i + 3] = 255;
        }
    }

    double tf0 = now_s();
    fold_rgba_to_in8(rgba.data(), iw, ih, net.mem + net.in_off);
    double fold_ms = (now_s() - tf0) * 1e3;

    /* Warmup 5 runs */
    uint32_t eu = 0, uu = 0;
    for (int i = 0; i < 5 && !g_stop; i++) if (!net_exec(q, net, &eu, &uu)) { net_free(q, net); return 1; }

    std::vector<double> exec_ms, unf_ms;
    exec_ms.reserve(runs); unf_ms.reserve(runs);
    for (int i = 0; i < runs && !g_stop; i++) {
        if (!net_exec(q, net, &eu, &uu)) { net_free(q, net); return 1; }
        exec_ms.push_back(eu * 1e-3);
        unf_ms.push_back(uu * 1e-3);
    }
    std::sort(exec_ms.begin(), exec_ms.end());
    std::sort(unf_ms.begin(), unf_ms.end());
    if (exec_ms.empty()) { net_free(q, net); return 1; }
    double mean_e = 0;
    for (double v : exec_ms) mean_e += v;
    mean_e /= exec_ms.size();
    double med_e = exec_ms[exec_ms.size() / 2];
    double p95_e = exec_ms[(size_t)(exec_ms.size() * 95 / 100)];
    double med_u = unf_ms[unf_ms.size() / 2];

    const uint8_t* res = net.mem + net.lin_out_off;
    int rmin = 255, rmax = 0; double rmean = 0;
    for (size_t i = 0; i < 1920ull * 1080; i++) {
        if (res[i] < rmin) rmin = res[i];
        if (res[i] > rmax) rmax = res[i];
        rmean += res[i];
    }
    rmean /= (1920.0 * 1080.0);

    printf("ZEROSR%d_HTP (%ux%u->1920x1080, opt=%d, runs=%d): HTP_med=%.3f ms (mean=%.3f p95=%.3f) | unfold_med=%.3f ms | fold=%.3f ms | res_u8=[%d..%d] mean=%.2f\n",
           which, iw, ih, opt, runs, med_e, mean_e, p95_e, med_u, fold_ms, rmin, rmax, rmean);

    if (!out_r8.empty() && !write_file(out_r8, res, 1920ull * 1080)) {
        say("failed writing %s: %s", out_r8.c_str(), strerror(errno));
        net_free(q, net);
        return 2;
    }
    net_free(q, net);
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);
    signal(SIGPIPE, SIG_IGN);

    std::string dir, in_rgba, out_r8;
    int bench_which = 0, runs = 40, opt = 3, client_fd = -1;
    bool no_cache = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        const char* v = (i + 1 < argc) ? argv[i + 1] : nullptr;
        if (a == "--client-fd" && v) {
            char* end = nullptr;
            long fd = strtol(argv[++i], &end, 10);
            if (!end || *end || fd < 3 || fd > 65535) return 2;
            client_fd = (int)fd;
        }
        else if (a == "--bench" && v) bench_which = atoi(argv[++i]);
        else if (a == "--dir" && v) dir = argv[++i];
        else if (a == "--in-rgba" && v) in_rgba = argv[++i];
        else if (a == "--out-r8" && v) out_r8 = argv[++i];
        else if (a == "--runs" && v) runs = atoi(argv[++i]);
        else if (a == "--opt" && v) opt = atoi(argv[++i]);
        else if (a == "--no-cache") no_cache = true;
    }
    if (dir.empty()) {
        char self[PATH_MAX] = {0};
        ssize_t k = readlink("/proc/self/exe", self, sizeof(self) - 1);
        if (k > 0) { dir = std::string(self, (size_t)k); dir.resize(dir.rfind('/')); }
    }
    if (client_fd >= 0 && bench_which) return 2;
    if (client_fd < 0 && bench_which != 15 && bench_which != 20) {
        fprintf(stderr, "usage: zsr_npud --bench 15|20 [--dir <path>] [--in-rgba <file>] [--out-r8 <file>] [--runs N] [--opt 0..3] [--no-cache]\n");
        return 2;
    }
    Qnn q;
    report_startup = client_fd >= 0 && getenv("ZERO_SR_REPORT") != nullptr;
    if (!qnn_open(q)) { qnn_close(q); return 1; }
    int rc = client_fd >= 0 ? serve_client(q, dir, client_fd, opt, no_cache) :
             run_bench(q, dir, bench_which, in_rgba, out_r8, runs, opt, no_cache);
    if (client_fd >= 0) close(client_fd);
    alarm(8);
    qnn_close(q);
    return rc;
}
