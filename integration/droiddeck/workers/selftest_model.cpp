// Bit-exact self-test graph for the Thor's Hexagon tensor processor (QNN HTP), built as a QNN model library with the
// wrapper sources of Qualcomm's SDK (share/QNN/converter/jni) and run with the SDK's qnn-net-run on the HTP and CPU
// backends. Every tensor has scale 1 and offset 0, so the arithmetic is integer and the right answer is known exactly
// (tools/thor-npu/selftest/reference.py computes it): any byte that differs is the processor's, not a rounding choice.
// The one exception is plan mode with THOR_NPU_ST_QUANT (a trained network's own weights and encodings, below).
//
//  route8  u8  [1,H8,W8,32]: three 3x3 convolutions whose weights are one-hot. Each output byte is a copy of exactly one
//          input byte (another channel, one of nine neighbours), so a faulty memory cell or lane shows as a wrong copy.
//  sum16   u16 [1,H16,W16,8] -> 3x3 convolution with dense weights 0..3 -> u16 [..,16] (at most 216 * 255 = 55,080, so
//          nothing saturates) -> 1x1 one-hot convolution: dense accumulation, then a 16-bit copy.
//
// The weight rules below are mirrored in reference.py; change both together.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "QnnModel.hpp"
#include "QnnOpDef.h"

#ifndef ST_H8
#define ST_H8 256
#endif
#ifndef ST_W8
#define ST_W8 256
#endif
#ifndef ST_H16
#define ST_H16 128
#endif
#ifndef ST_W16
#define ST_W16 128
#endif

using namespace qnn_wrapper_api;

namespace {
// Everything a tensor points at (names, dimensions, weights) lives until the library is unloaded.
std::deque<std::string> g_names;
std::deque<std::vector<uint32_t>> g_u32;
std::deque<std::vector<uint8_t>> g_bytes;
std::deque<std::vector<Qnn_ScaleOffset_t>> g_scales;

const char* keep(const std::string& s) { g_names.push_back(s); return g_names.back().c_str(); }
uint32_t* keep(std::vector<uint32_t> v) { g_u32.push_back(std::move(v)); return g_u32.back().data(); }

// A quantized tensor's encoding is per tensor, float = (q + offset) * scale, unless per_axis() replaces it.
Qnn_Tensor_t tensor(const char* name, Qnn_TensorType_t type, Qnn_DataType_t dataType, bool quantized,
                    std::vector<uint32_t> dims, void* data = nullptr, uint32_t size = 0, float scale = 1.0f, int32_t offset = 0) {
  Qnn_Tensor_t t = QNN_TENSOR_INIT;
  t.version = QNN_TENSOR_VERSION_1;
  t.v1.id = 0;
  t.v1.name = name;
  t.v1.type = type;
  t.v1.dataFormat = QNN_TENSOR_DATA_FORMAT_FLAT_BUFFER;
  t.v1.dataType = dataType;
  if (quantized) {
    t.v1.quantizeParams.encodingDefinition = QNN_DEFINITION_DEFINED;
    t.v1.quantizeParams.quantizationEncoding = QNN_QUANTIZATION_ENCODING_SCALE_OFFSET;
    t.v1.quantizeParams.scaleOffsetEncoding.scale = scale;
    t.v1.quantizeParams.scaleOffsetEncoding.offset = offset;
  } else {
    t.v1.quantizeParams.encodingDefinition = QNN_DEFINITION_UNDEFINED;
    t.v1.quantizeParams.quantizationEncoding = QNN_QUANTIZATION_ENCODING_UNDEFINED;
  }
  t.v1.rank = (uint32_t)dims.size();
  t.v1.dimensions = keep(std::move(dims));
  t.v1.memType = QNN_TENSORMEMTYPE_RAW;
  t.v1.clientBuf.data = data;
  t.v1.clientBuf.dataSize = size;
  return t;
}

// One scale for each index along axis, offset zero (symmetric), as the HTP takes signed 8-bit weights and their 32-bit bias.
void per_axis(Qnn_Tensor_t& t, int32_t axis, const std::vector<float>& scales) {
  g_scales.emplace_back();
  for (float s : scales) g_scales.back().push_back({s, 0});
  t.v1.quantizeParams.encodingDefinition = QNN_DEFINITION_DEFINED;
  t.v1.quantizeParams.quantizationEncoding = QNN_QUANTIZATION_ENCODING_AXIS_SCALE_OFFSET;
  t.v1.quantizeParams.axisScaleOffsetEncoding.axis = axis;
  t.v1.quantizeParams.axisScaleOffsetEncoding.numScaleOffsets = (uint32_t)scales.size();
  t.v1.quantizeParams.axisScaleOffsetEncoding.scaleOffset = g_scales.back().data();
}

// A trained network's numbers for plan mode (THOR_NPU_ST_QUANT): weights and bias of each convolution, the encoding of each
// activation. Without them every tensor has scale 1 and offset 0 and the weights are test weights.
struct Real {
  float in_scale;                      // the convolution's input encoding
  const std::vector<float>* wscale;    // one weight scale an output channel
  const std::vector<int32_t>* bias;    // at in_scale * wscale[o]
  float out_scale;
  int32_t out_offset;
  bool bias_per_tensor;                // THOR_NPU_ST_BIAS=tensor: one fine scale for the whole bias instead of one a channel
};

Qnn_Param_t u32_param(const char* name, const std::string& owner, std::vector<uint32_t> dims, std::vector<uint32_t> values) {
  Qnn_Param_t p = QNN_PARAM_INIT;
  p.paramType = QNN_PARAMTYPE_TENSOR;
  p.name = name;
  uint32_t n = (uint32_t)values.size();
  uint32_t* data = keep(std::move(values));
  p.tensorParam = tensor(keep(owner + "_" + name), QNN_TENSOR_TYPE_STATIC, QNN_DATATYPE_UINT_32, false, std::move(dims), data, n * 4);
  return p;
}

// One convolution, kernel k (1, 2 or 3), zero padding (k-1)/2, weights u8 [k,k,cin,cout], bias zero. h and w are the OUTPUT size:
// the input's with stride 1, half of it rounded up with stride 2. With up it is the transposed one (twice the input's size at
// kernel 2, stride 2).
// With real, the weights are signed 8-bit (two's complement bytes) with one scale an output channel, the bias is real's, and
// the output takes real's encoding (without real, scale 1 and offset test_offset).
ModelError_t conv(QnnModel& m, const std::string& name, const char* in, uint32_t h, uint32_t w, uint32_t cin, uint32_t cout,
                  uint32_t k, std::vector<uint8_t> weights, const char* out, Qnn_TensorType_t outType, Qnn_DataType_t outDataType,
                  uint32_t stride = 1, bool up = false, const Real* real = nullptr, int32_t test_offset = 0, bool padded = false) {
  ModelError_t err = MODEL_NO_ERROR;
  g_bytes.push_back(std::move(weights));
  std::vector<uint8_t>& wt = g_bytes.back();
  g_bytes.emplace_back(cout * 4, 0);
  std::vector<uint8_t>& bias = g_bytes.back();
  const char* wname = keep(name + "_weight");
  const char* bname = keep(name + "_bias");
  Qnn_Tensor_t wtensor = tensor(wname, QNN_TENSOR_TYPE_STATIC, real ? QNN_DATATYPE_SFIXED_POINT_8 : QNN_DATATYPE_UFIXED_POINT_8, true,
                                {k, k, cin, cout}, wt.data(), (uint32_t)wt.size());
  Qnn_Tensor_t btensor = tensor(bname, QNN_TENSOR_TYPE_STATIC, QNN_DATATYPE_SFIXED_POINT_32, true, {cout}, bias.data(), (uint32_t)bias.size());
  if (real) {
    per_axis(wtensor, 3, *real->wscale);
    std::vector<float> bscale(cout);
    for (uint32_t o = 0; o < cout; o++) bscale[o] = real->in_scale * (*real->wscale)[o];
    if (!real->bias_per_tensor) {
      std::memcpy(bias.data(), real->bias->data(), cout * 4);
      per_axis(btensor, 0, bscale);
    } else {
      double top = 0;
      for (uint32_t o = 0; o < cout; o++) top = std::max(top, std::fabs((*real->bias)[o] * (double)bscale[o]));
      const float s = top > 0 ? (float)(top / 1073741824.0) : 1e-9f;    // the largest bias at 2^30
      std::vector<int32_t> v(cout);
      for (uint32_t o = 0; o < cout; o++) v[o] = (int32_t)std::llround((*real->bias)[o] * (double)bscale[o] / s);
      std::memcpy(bias.data(), v.data(), cout * 4);
      btensor.v1.quantizeParams.scaleOffsetEncoding.scale = s;
    }
  }
  VALIDATE(m.addTensor(wname, wtensor), err);
  VALIDATE(m.addTensor(bname, btensor), err);
  uint32_t pad = padded ? 0 : (k - 1) / 2;
  Qnn_Param_t group = QNN_PARAM_INIT;
  group.paramType = QNN_PARAMTYPE_SCALAR;
  group.name = QNN_OP_CONV_2D_PARAM_GROUP;
  group.scalarParam.dataType = QNN_DATATYPE_UINT_32;
  group.scalarParam.uint32Value = 1;
  // (the two kinds name these parameters alike; the transposed one has no dilation, so it leaves out the first)
  Qnn_Param_t params[] = {u32_param(QNN_OP_CONV_2D_PARAM_DILATION, name, {2}, {1, 1}),
                          u32_param(QNN_OP_CONV_2D_PARAM_PAD_AMOUNT, name, {2, 2}, {pad, pad, pad, pad}),
                          u32_param(QNN_OP_CONV_2D_PARAM_STRIDE, name, {2}, {stride, stride}), group};
  const char* inputs[] = {in, wname, bname};
  Qnn_Tensor_t outputs[] = {tensor(out, outType, outDataType, true, {1, h, w, cout}, nullptr, 0, real ? real->out_scale : 1.0f,
                                   real ? real->out_offset : test_offset)};
  VALIDATE(m.addNode(QNN_OPCONFIG_VERSION_1, keep(name), QNN_OP_PACKAGE_NAME_QTI_AISW,
                     up ? QNN_OP_TRANSPOSE_CONV_2D : QNN_OP_CONV_2D, params + up, 4 - up, inputs, 3, outputs, 1), err);
  return err;
}

// --- weight rules (mirrored in reference.py) ---
// Layer L of route8: output channel o copies input channel (a*o + b) mod 32 at tap ((5*o + L) mod 3, (7*o + 2*L) mod 3).
std::vector<uint8_t> route_weights(uint32_t layer, uint32_t c) {
  static const uint32_t A[3] = {5, 11, 23}, B[3] = {3, 17, 9};
  std::vector<uint8_t> w(3 * 3 * c * c, 0);
  for (uint32_t o = 0; o < c; o++) {
    uint32_t p = (A[layer] * o + B[layer]) % c, ky = (5 * o + layer) % 3, kx = (7 * o + 2 * layer) % 3;
    w[((ky * 3 + kx) * c + p) * c + o] = 1;
  }
  return w;
}
// sum16's dense weights: a 32-bit linear congruential sequence, top bits, 0..3.
std::vector<uint8_t> dense_weights(uint32_t cin, uint32_t cout, uint32_t k = 3) {
  std::vector<uint8_t> w(k * k * cin * cout);
  uint32_t s = 0x1234abcdu;
  for (auto& v : w) { s = s * 1664525u + 1013904223u; v = (uint8_t)(s >> 30); }
  return w;
}
// sum16's last layer: output channel o copies input channel (7*o + 5) mod 16.
std::vector<uint8_t> pick_weights(uint32_t c) {
  std::vector<uint8_t> w(c * c, 0);
  for (uint32_t o = 0; o < c; o++) w[((7 * o + 5) % c) * c + o] = 1;
  return w;
}
}  // namespace

extern "C" {
QNN_API
ModelError_t QnnModel_composeGraphs(Qnn_BackendHandle_t backendHandle, QNN_INTERFACE_VER_TYPE interface, Qnn_ContextHandle_t contextHandle,
                                    const GraphConfigInfo_t** graphsConfigInfo, const uint32_t numGraphsConfigInfo,
                                    GraphInfoPtr_t** graphsInfo, uint32_t* numGraphsInfo, bool debug, QnnLog_Callback_t logCallback,
                                    QnnLog_Level_t maxLogLevel) {
  (void)logCallback; (void)maxLogLevel;
  ModelError_t err = MODEL_NO_ERROR;
  QnnModel model;
  const QnnGraph_Config_t** graphConfigs = nullptr;
  VALIDATE(getQnnGraphConfigFromInfo("thor_npu_selftest", graphsConfigInfo, numGraphsConfigInfo, graphConfigs), err);
  VALIDATE(model.initialize(backendHandle, interface, contextHandle, "thor_npu_selftest", debug, 1, graphConfigs), err);

  // THOR_NPU_ST=shape: the timing graph's topology (below) with one-hot weights, so its two outputs have an exact
  // answer too: stage s copies input channel (3*o + s) mod cin at tap ((5*o + s) mod 3, (7*o + 2*s) mod 3).
  // Stages: 1->4 stride 2, 4->4, 4->8 stride 2, 8->8 ("features"), then four more 8->8 ("flowmask").
  const char* shape_mode = getenv("THOR_NPU_ST");
  if (shape_mode && std::string(shape_mode) == "shape") {
    auto dim = [](const char* name, uint32_t fallback) { const char* v = getenv(name); return v && atoi(v) > 0 ? (uint32_t)atoi(v) : fallback; };
    const uint32_t H = dim("THOR_NPU_ST_H", 540), W = dim("THOR_NPU_ST_W", 960);
    const Qnn_DataType_t U8 = QNN_DATATYPE_UFIXED_POINT_8;
    auto one_hot = [](uint32_t s, uint32_t cin, uint32_t cout) {
      std::vector<uint8_t> w(3 * 3 * cin * cout, 0);
      for (uint32_t o = 0; o < cout; o++) w[((((5 * o + s) % 3) * 3 + (7 * o + 2 * s) % 3) * cin + (3 * o + s) % cin) * cout + o] = 1;
      return w;
    };
    static const uint32_t COUT[8] = {4, 4, 8, 8, 8, 8, 8, 8}, STRIDE[8] = {2, 1, 2, 1, 1, 1, 1, 1};
    static const char* NAME[8] = {"s0", "s1", "s2", "features", "s4", "s5", "s6", "flowmask"};
    VALIDATE(model.addTensor("flow", tensor("flow", QNN_TENSOR_TYPE_APP_WRITE, U8, true, {1, H, W, 1})), err);
    uint32_t h = H, w = W, cin = 1;
    const char* prev = "flow";
    for (uint32_t s = 0; s < 8; s++) {
      if (STRIDE[s] == 2) { h = (h + 1) / 2; w = (w + 1) / 2; }
      bool read = s == 3 || s == 7;
      VALIDATE(conv(model, "stage" + std::to_string(s), prev, h, w, cin, COUT[s], 3, one_hot(s, cin, COUT[s]), NAME[s],
                    read ? QNN_TENSOR_TYPE_APP_READ : QNN_TENSOR_TYPE_NATIVE, U8, STRIDE[s]), err);
      prev = NAME[s];
      cin = COUT[s];
    }
    QnnModel* m[] = {&model};
    VALIDATE(getGraphInfoFromModels(*m, 1, graphsInfo), err);
    *numGraphsInfo = 1;
    return err;
  }

  // THOR_NPU_ST=bench: a timing graph with the layer shapes of the per-game-frame half of Lossless Scaling's frame
  // generation as Peanuts Native runs it (dm/gfx/vk_android/lsfg/lsfg_chain.c): from the one-channel flow input, "alpha"
  // (1->4 at half size, 4->4, 4->8 at quarter size, 8->8) and four 8->8 convolutions for "beta". The weights are this
  // file's dense test weights, not the real network's: it measures time, nothing else.
  const char* mode = getenv("THOR_NPU_ST");
  if (mode && std::string(mode) == "bench") {
    auto dim = [](const char* name, uint32_t fallback) { const char* v = getenv(name); return v && atoi(v) > 0 ? (uint32_t)atoi(v) : fallback; };
    const uint32_t H = dim("THOR_NPU_ST_H", 540), W = dim("THOR_NPU_ST_W", 960), h2 = (H + 1) / 2, w2 = (W + 1) / 2, h4 = (h2 + 1) / 2, w4 = (w2 + 1) / 2;
    const Qnn_DataType_t U8 = QNN_DATATYPE_UFIXED_POINT_8;
    VALIDATE(model.addTensor("flow", tensor("flow", QNN_TENSOR_TYPE_APP_WRITE, U8, true, {1, H, W, 1})), err);
    VALIDATE(conv(model, "alpha0", "flow", h2, w2, 1, 4, 3, dense_weights(1, 4), "a0", QNN_TENSOR_TYPE_NATIVE, U8, 2), err);
    VALIDATE(conv(model, "alpha1", "a0", h2, w2, 4, 4, 3, dense_weights(4, 4), "a1", QNN_TENSOR_TYPE_NATIVE, U8), err);
    VALIDATE(conv(model, "alpha2", "a1", h4, w4, 4, 8, 3, dense_weights(4, 8), "a2", QNN_TENSOR_TYPE_NATIVE, U8, 2), err);
    VALIDATE(conv(model, "alpha3", "a2", h4, w4, 8, 8, 3, dense_weights(8, 8), "features", QNN_TENSOR_TYPE_APP_READ, U8), err);
    VALIDATE(conv(model, "beta0", "features", h4, w4, 8, 8, 3, dense_weights(8, 8), "b0", QNN_TENSOR_TYPE_NATIVE, U8), err);
    VALIDATE(conv(model, "beta1", "b0", h4, w4, 8, 8, 3, dense_weights(8, 8), "b1", QNN_TENSOR_TYPE_NATIVE, U8), err);
    VALIDATE(conv(model, "beta2", "b1", h4, w4, 8, 8, 3, dense_weights(8, 8), "b2", QNN_TENSOR_TYPE_NATIVE, U8), err);
    VALIDATE(conv(model, "beta3", "b2", h4, w4, 8, 8, 3, dense_weights(8, 8), "flowmask", QNN_TENSOR_TYPE_APP_READ, U8), err);
    QnnModel* bench[] = {&model};
    VALIDATE(getGraphInfoFromModels(*bench, 1, graphsInfo), err);
    *numGraphsInfo = 1;
    return err;
  }

  // THOR_NPU_ST=net: how fast a neural upscaler's plain layers run. THOR_NPU_ST_L (8) convolutions, 3x3, _C channels in and
  // out (16: what this unit computes exactly), at _H x _W. Eight at 540x960 and 16 channels are 9.6 billion multiplications,
  // about what FSR 4's network does for a 1080p picture. Test weights: it measures time, nothing else.
  if (mode && std::string(mode) == "net") {
    auto num = [](const char* name, uint32_t fallback) { const char* v = getenv(name); return v && atoi(v) > 0 ? (uint32_t)atoi(v) : fallback; };
    const uint32_t H = num("THOR_NPU_ST_H", 540), W = num("THOR_NPU_ST_W", 960), C = num("THOR_NPU_ST_C", 16), L = num("THOR_NPU_ST_L", 8);
    const Qnn_DataType_t U8 = QNN_DATATYPE_UFIXED_POINT_8;
    VALIDATE(model.addTensor("in8", tensor("in8", QNN_TENSOR_TYPE_APP_WRITE, U8, true, {1, H, W, C})), err);
    for (uint32_t l = 0; l < L; l++)
      VALIDATE(conv(model, "net" + std::to_string(l), l ? keep("n" + std::to_string(l - 1)) : "in8", H, W, C, C, 3, dense_weights(C, C),
                    keep("n" + std::to_string(l)), QNN_TENSOR_TYPE_NATIVE, U8), err);
    VALIDATE(conv(model, "netout", keep("n" + std::to_string(L - 1)), H, W, C, 1, 3, dense_weights(C, 1), "out1", QNN_TENSOR_TYPE_APP_READ, U8), err);
    QnnModel* m[] = {&model};
    VALIDATE(getGraphInfoFromModels(*m, 1, graphsInfo), err);
    *numGraphsInfo = 1;
    return err;
  }

  // THOR_NPU_ST=plan: a network read from the text file THOR_NPU_ST_PLAN, so that a real one's shape can be timed, and checked
  // byte for byte, without its weights. One operation a line; "in8" is the input (_H x _W, _C channels), and several inputs
  // with commas between them are joined channel by channel:
  //   conv <name> <inputs> <kernel> <stride> <channels>     convolution (kernel 1, 2, 3, 5 or 7)
  //   up   <name> <inputs> <channels>                       transposed convolution, kernel 2, stride 2: twice the size
  //   add  <name> <a> <b>                                   sum, held at 255
  //   prelu <name> <input>                                  PReLU, one slope a channel: with THOR_NPU_ST_QUANT, the file's; else
  //                                                         with THOR_NPU_ST_DENSE=1 only (time only), 0.25, its input and result
  //                                                         encoded -128..127, so it has negatives
  //   out  <name>                                           that result is read back
  // The weights are one-hot (run_selftest.py's plan_outputs mirrors them), or dense with THOR_NPU_ST_DENSE=1 (time only).
  // THOR_NPU_ST_A16=1 makes every activation 16-bit, the weights staying 8-bit (time only: run_selftest.py checks 8-bit answers).
  // THOR_NPU_ST_QUANT=<file>: a trained network's own numbers instead (8-bit activations; conv, add and prelu only, no "up", no
  // joined inputs; it overrides _DENSE), one item a line, names as in the plan (neural_upscale/artcnn_npu.py and cnn_npu.py write
  // one):
  //   act <tensor> <scale> <offset>     an activation's encoding, float = (q + offset) * scale: in8 and every result
  //   w <conv> <scale> ...              its weight scales, one an output channel (signed 8-bit, symmetric)
  //   v <conv> <value> ...              its weights, -128..127, in [ky][kx][cin][cout] order
  //   b <conv> <value> ...              its bias, int32 at the input's scale times each channel's weight scale
  //   alpha <prelu> <scale> <offset> <byte> ...   its slopes, one a channel, unsigned 8-bit: slope = (byte + offset) * scale
  //                                     (new on 2026-12-05: cnn_npu.py proof checks it on the Thor before a network builds on it)
  // A ReLU is a result encoded with offset 0: the HTP holds anything below at 0. THOR_NPU_ST_BIAS=tensor gives the bias one fine
  // scale instead of one a channel (both are forms the HTP lists for 8-bit). A mismatch is said on stderr.
  if (mode && std::string(mode) == "plan") {
    struct Size { uint32_t h, w, c; };
    auto num = [](const char* name, uint32_t fallback) { const char* v = getenv(name); return v && atoi(v) > 0 ? (uint32_t)atoi(v) : fallback; };
    const char* qpath = getenv("THOR_NPU_ST_QUANT");
    const bool real = qpath && *qpath;
    const char* bias_mode = getenv("THOR_NPU_ST_BIAS");
    const bool bias_per_tensor = bias_mode && std::string(bias_mode) == "tensor";
    std::map<std::string, std::pair<float, int32_t>> act;
    std::map<std::string, std::vector<float>> wscale;
    std::map<std::string, std::vector<int32_t>> wval, bval;
    struct Slopes { float scale = 0; int32_t offset = 0; std::vector<uint8_t> bytes; };
    std::map<std::string, Slopes> slopes;
    if (real) {
      if (num("THOR_NPU_ST_A16", 0)) { std::fprintf(stderr, "thor_npu_selftest: THOR_NPU_ST_QUANT is for 8-bit activations only\n"); return MODEL_GRAPH_ERROR; }
      std::ifstream qf(qpath);
      if (!qf) { std::fprintf(stderr, "thor_npu_selftest: cannot read %s\n", qpath); return MODEL_GRAPH_ERROR; }
      for (std::string line; std::getline(qf, line);) {
        std::istringstream words(line.substr(0, line.find('#')));
        std::string kind, name;
        if (!(words >> kind >> name)) continue;
        if (kind == "act") { float s = 0; int32_t o = 0; words >> s >> o; act[name] = {s, o}; }
        else if (kind == "w") for (float s; words >> s;) wscale[name].push_back(s);
        else if (kind == "v") for (int32_t v; words >> v;) wval[name].push_back(v);
        else if (kind == "b") for (int32_t v; words >> v;) bval[name].push_back(v);
        else if (kind == "alpha") {
          Slopes& sl = slopes[name];
          sl.bytes.clear();
          words >> sl.scale >> sl.offset;
          for (int32_t v; words >> v;) {
            if (v < 0 || v > 255) { std::fprintf(stderr, "thor_npu_selftest: %s slope byte %d\n", name.c_str(), v); return MODEL_GRAPH_ERROR; }
            sl.bytes.push_back((uint8_t)v);
          }
        }
        else { std::fprintf(stderr, "thor_npu_selftest: unknown item '%s' in %s\n", kind.c_str(), qpath); return MODEL_GRAPH_ERROR; }
      }
    }
    // in8's and each result's encoding: scale 1, offset 0 without the file
    auto encoding = [&](const std::string& n, float& s, int32_t& o) {
      s = 1.0f; o = 0;
      if (!real) return true;
      auto it = act.find(n);
      if (it == act.end() || !(it->second.first > 0)) { std::fprintf(stderr, "thor_npu_selftest: no encoding for %s\n", n.c_str()); return false; }
      s = it->second.first; o = it->second.second;
      return true;
    };
    const Qnn_DataType_t U8 = num("THOR_NPU_ST_A16", 0) ? QNN_DATATYPE_UFIXED_POINT_16 : QNN_DATATYPE_UFIXED_POINT_8;
    const char* path = getenv("THOR_NPU_ST_PLAN");
    std::ifstream file(path ? path : "");
    std::vector<std::vector<std::string>> ops;
    std::set<std::string> read;
    for (std::string line; std::getline(file, line);) {
      std::istringstream words(line.substr(0, line.find('#')));
      std::vector<std::string> op;
      for (std::string word; words >> word;) op.push_back(word);
      if (op.empty()) continue;
      if (op[0] == "out") read.insert(op[1]); else ops.push_back(op);
    }
    if (ops.empty() || read.empty()) return MODEL_GRAPH_ERROR;
    std::map<std::string, Size> size{{"in8", {num("THOR_NPU_ST_H", 540), num("THOR_NPU_ST_W", 960), num("THOR_NPU_ST_C", 16)}}};
    const bool dense = !real && num("THOR_NPU_ST_DENSE", 0) != 0;
    // prelu without THOR_NPU_ST_QUANT (time only): the tensors it reads and writes take offset -128, so that the graph holds
    // negative values for it to scale
    std::set<std::string> signed_range;
    for (const auto& op : ops)
      if (op[0] == "prelu") {
        if ((!dense && !real) || op.size() != 3) {
          std::fprintf(stderr, "thor_npu_selftest: prelu %s: THOR_NPU_ST_QUANT or THOR_NPU_ST_DENSE=1 only, 'prelu <name> <input>'\n", op[1].c_str());
          return MODEL_GRAPH_ERROR;
        }
        if (!real) { signed_range.insert(op[1]); signed_range.insert(op[2]); }
      }
    auto test_offset = [&](const std::string& n) { return signed_range.count(n) ? -128 : 0; };
    float in_scale, out_scale;
    int32_t in_offset, out_offset;
    if (!encoding("in8", in_scale, in_offset)) return MODEL_GRAPH_ERROR;
    if (!real) in_offset = test_offset("in8");
    VALIDATE(model.addTensor("in8", tensor("in8", QNN_TENSOR_TYPE_APP_WRITE, U8, true, {1, size["in8"].h, size["in8"].w, size["in8"].c},
                                           nullptr, 0, in_scale, in_offset)), err);
    for (uint32_t s = 0; s < ops.size(); s++) {
      const std::vector<std::string>& op = ops[s];
      const std::string& name = op[1];
      const Qnn_TensorType_t type = read.count(name) ? QNN_TENSOR_TYPE_APP_READ : QNN_TENSOR_TYPE_NATIVE;
      if (op[0] == "add") {
        const Size z = size.at(op[2]);
        const char* in[] = {keep(op[2]), keep(op[3])};
        if (!encoding(name, out_scale, out_offset)) return MODEL_GRAPH_ERROR;
        if (!real) out_offset = test_offset(name);
        Qnn_Tensor_t out[] = {tensor(keep(name), type, U8, true, {1, z.h, z.w, z.c}, nullptr, 0, out_scale, out_offset)};
        VALIDATE(model.addNode(QNN_OPCONFIG_VERSION_1, keep("op_" + name), QNN_OP_PACKAGE_NAME_QTI_AISW, QNN_OP_ELEMENT_WISE_ADD, nullptr, 0, in, 2, out, 1), err);
        size[name] = z;
        continue;
      }
      if (op[0] == "prelu") {                         // the file's slopes; without it 64 / 256 = 0.25 for every channel
        const Size z = size.at(op[2]);
        float a_scale = 1.0f / 256, p_scale = 1.0f;
        int32_t a_offset = 0, p_offset = test_offset(name);
        if (real) {
          auto it = slopes.find(name);
          if (it == slopes.end() || it->second.bytes.size() != z.c || !(it->second.scale > 0)) {
            std::fprintf(stderr, "thor_npu_selftest: %s needs %u slopes and a scale above 0; %s has %zu\n", name.c_str(), z.c, qpath,
                         it == slopes.end() ? (size_t)0 : it->second.bytes.size());
            return MODEL_GRAPH_ERROR;
          }
          g_bytes.push_back(it->second.bytes);
          a_scale = it->second.scale; a_offset = it->second.offset;
          if (!encoding(name, p_scale, p_offset)) return MODEL_GRAPH_ERROR;
        }
        else g_bytes.emplace_back(z.c, (uint8_t)64);
        const char* aname = keep(name + "_alpha");
        VALIDATE(model.addTensor(aname, tensor(aname, QNN_TENSOR_TYPE_STATIC, U8, true, {1, 1, 1, z.c}, g_bytes.back().data(),
                                               (uint32_t)g_bytes.back().size(), a_scale, a_offset)), err);
        const char* in[] = {keep(op[2]), aname};
        Qnn_Tensor_t out[] = {tensor(keep(name), type, U8, true, {1, z.h, z.w, z.c}, nullptr, 0, p_scale, p_offset)};
        VALIDATE(model.addNode(QNN_OPCONFIG_VERSION_1, keep("op_" + name), QNN_OP_PACKAGE_NAME_QTI_AISW, QNN_OP_PRELU, nullptr, 0, in, 2, out, 1), err);
        size[name] = z;
        continue;
      }
      std::string from = op[2];
      if (real && (op[0] == "up" || from.find(',') != std::string::npos)) {
        std::fprintf(stderr, "thor_npu_selftest: %s: THOR_NPU_ST_QUANT takes no 'up' and no joined inputs\n", name.c_str());
        return MODEL_GRAPH_ERROR;
      }
      if (from.find(',') != std::string::npos && !size.count(from)) {
        std::istringstream list(from);
        std::vector<const char*> parts;
        Size z{0, 0, 0};
        for (std::string part; std::getline(list, part, ',');) { const Size p = size.at(part); z = {p.h, p.w, z.c + p.c}; parts.push_back(keep(part)); }
        Qnn_Param_t axis = QNN_PARAM_INIT;
        axis.paramType = QNN_PARAMTYPE_SCALAR;
        axis.name = QNN_OP_CONCAT_PARAM_AXIS;
        axis.scalarParam.dataType = QNN_DATATYPE_UINT_32;
        axis.scalarParam.uint32Value = 3;
        Qnn_Tensor_t out[] = {tensor(keep("join_" + from), QNN_TENSOR_TYPE_NATIVE, U8, true, {1, z.h, z.w, z.c})};
        VALIDATE(model.addNode(QNN_OPCONFIG_VERSION_1, keep("op_" + from), QNN_OP_PACKAGE_NAME_QTI_AISW, QNN_OP_CONCAT, &axis, 1, parts.data(), (uint32_t)parts.size(), out, 1), err);
        size[from] = z;
      }
      const Size z = size.at(from);
      const bool up = op[0] == "up";
      const uint32_t k = up ? 2 : (uint32_t)atoi(op[3].c_str()), stride = up ? 2 : (uint32_t)atoi(op[4].c_str()), c = (uint32_t)atoi(op[up ? 3 : 5].c_str());
      const Size o = up ? Size{z.h * 2, z.w * 2, c} : Size{(z.h + stride - 1) / stride, (z.w + stride - 1) / stride, c};
      std::vector<uint8_t> w(k * k * z.c * c, 0);
      for (uint32_t i = 0; i < c; i++) {
        const uint32_t p = i * std::max(1u, z.c / c) + s;
        if (!up) w[((((5 * i + s) % k) * k + (7 * i + 2 * s) % k) * z.c + p % z.c) * c + i] = 1;
        else for (uint32_t t = 0; t < 4; t++) w[(t * z.c + (p + t) % z.c) * c + i] = 1;    // each of the four new pixels copies another channel
      }
      if (dense) w = dense_weights(z.c, c, k);
      Real r{};
      if (real) {
        const size_t n = w.size();
        if (!encoding(from, r.in_scale, in_offset) || !encoding(name, r.out_scale, r.out_offset)) return MODEL_GRAPH_ERROR;
        if (wscale[name].size() != c || wval[name].size() != n || bval[name].size() != c) {
          std::fprintf(stderr, "thor_npu_selftest: %s needs %u weight scales, %zu weights and %u biases; %s has %zu, %zu and %zu\n",
                       name.c_str(), c, n, c, qpath, wscale[name].size(), wval[name].size(), bval[name].size());
          return MODEL_GRAPH_ERROR;
        }
        for (size_t i = 0; i < n; i++) {
          const int32_t v = wval[name][i];
          if (v < -128 || v > 127) { std::fprintf(stderr, "thor_npu_selftest: %s weight %zu is %d\n", name.c_str(), i, v); return MODEL_GRAPH_ERROR; }
          w[i] = (uint8_t)(int8_t)v;
        }
        r.wscale = &wscale[name];
        r.bias = &bval[name];
        r.bias_per_tensor = bias_per_tensor;
      }
      // Optional real-weight 3x3 graphs (ZeroSR15) repeat boundary cells at every layer.
      // One symmetric sample equals edge replication. Keep zero padding as the default.
      const char* input = keep(from.find(',') == std::string::npos ? from : "join_" + from);
      bool padded = false;
      if (const char* mode = getenv("THOR_NPU_ST_BORDER")) {
        if (!real || stride != 1 || k != 3 || up) return MODEL_GRAPH_ERROR;
        Qnn_Param_t scheme = QNN_PARAM_INIT;
        scheme.paramType = QNN_PARAMTYPE_SCALAR;
        scheme.name = QNN_OP_PAD_PARAM_SCHEME;
        scheme.scalarParam.dataType = QNN_DATATYPE_UINT_32;
        if (!strcmp(mode, "edge")) scheme.scalarParam.uint32Value = QNN_OP_PAD_SCHEME_EDGE;
        else if (!strcmp(mode, "symmetric")) scheme.scalarParam.uint32Value = QNN_OP_PAD_SCHEME_MIRROR_SYMMETRIC;
        else return MODEL_GRAPH_ERROR;
        Qnn_Param_t params[] = {scheme, u32_param(QNN_OP_PAD_PARAM_PAD_AMOUNT, "border_" + name, {4, 2}, {0, 0, 1, 1, 1, 1, 0, 0})};
        const char* in[] = {input};
        input = keep("border_" + name);
        Qnn_Tensor_t out[] = {tensor(input, QNN_TENSOR_TYPE_NATIVE, U8, true, {1, z.h + 2, z.w + 2, z.c},
                                    nullptr, 0, r.in_scale, in_offset)};
        VALIDATE(model.addNode(QNN_OPCONFIG_VERSION_1, keep("pad_" + name), QNN_OP_PACKAGE_NAME_QTI_AISW, QNN_OP_PAD,
                               params, 2, in, 1, out, 1), err);
        padded = true;
      }
      VALIDATE(conv(model, "op_" + name, input, o.h, o.w, z.c, c, k, std::move(w), keep(name), type, U8, stride, up,
                    real ? &r : nullptr, test_offset(name), padded), err);
      size[name] = o;
    }
    QnnModel* m[] = {&model};
    VALIDATE(getGraphInfoFromModels(*m, 1, graphsInfo), err);
    *numGraphsInfo = 1;
    return err;
  }

  // THOR_NPU_ST_C / _H / _W override route8's channel count and size (the channel count must be coprime with 5, 11
  // and 23, e.g. 4, 8, 12, 16, 24, 32), so the same library probes the layer shapes a real network would use.
  auto env_u32 = [](const char* name, uint32_t fallback) { const char* v = getenv(name); return v && atoi(v) > 0 ? (uint32_t)atoi(v) : fallback; };
  const uint32_t C8 = env_u32("THOR_NPU_ST_C", 32), H8 = env_u32("THOR_NPU_ST_H", ST_H8), W8 = env_u32("THOR_NPU_ST_W", ST_W8);

  // THOR_NPU_ST=concat: the wide-input, narrow-output case (LSFG's "beta" reads three 8-channel feature sets at once).
  // Three 8-channel routing convolutions of the input are concatenated to 24 channels on the processor, and three 3x3
  // one-hot convolutions each copy 8 of those 24 channels out (channel 3*o + k at tap ((5*o + k) mod 3, (7*o + 2*k) mod 3)),
  // so every lane of the 24-channel tensor is read back while no convolution writes more than 8 channels.
  if (mode && std::string(mode) == "concat") {
    const Qnn_DataType_t U8 = QNN_DATATYPE_UFIXED_POINT_8;
    VALIDATE(model.addTensor("in8", tensor("in8", QNN_TENSOR_TYPE_APP_WRITE, U8, true, {1, H8, W8, 8})), err);
    const char* parts[] = {"cat_a", "cat_b", "cat_c"};
    for (uint32_t l = 0; l < 3; l++)
      VALIDATE(conv(model, "cat_src" + std::to_string(l), "in8", H8, W8, 8, 8, 3, route_weights(l, 8), parts[l], QNN_TENSOR_TYPE_NATIVE, U8), err);
    Qnn_Param_t axis = QNN_PARAM_INIT;
    axis.paramType = QNN_PARAMTYPE_SCALAR;
    axis.name = QNN_OP_CONCAT_PARAM_AXIS;
    axis.scalarParam.dataType = QNN_DATATYPE_UINT_32;
    axis.scalarParam.uint32Value = 3;
    Qnn_Tensor_t cat[] = {tensor("cat24", QNN_TENSOR_TYPE_NATIVE, U8, true, {1, H8, W8, 24})};
    VALIDATE(model.addNode(QNN_OPCONFIG_VERSION_1, "concat24", QNN_OP_PACKAGE_NAME_QTI_AISW, QNN_OP_CONCAT, &axis, 1, parts, 3, cat, 1), err);
    static const char* outs[] = {"pick_0", "pick_1", "pick_2"};
    for (uint32_t k = 0; k < 3; k++) {
      std::vector<uint8_t> w(3 * 3 * 24 * 8, 0);
      for (uint32_t o = 0; o < 8; o++) w[((((5 * o + k) % 3) * 3 + (7 * o + 2 * k) % 3) * 24 + (3 * o + k)) * 8 + o] = 1;
      VALIDATE(conv(model, "pick" + std::to_string(k), "cat24", H8, W8, 24, 8, 3, std::move(w), outs[k], QNN_TENSOR_TYPE_APP_READ, U8), err);
    }
    QnnModel* m[] = {&model};
    VALIDATE(getGraphInfoFromModels(*m, 1, graphsInfo), err);
    *numGraphsInfo = 1;
    return err;
  }

  VALIDATE(model.addTensor("in8", tensor("in8", QNN_TENSOR_TYPE_APP_WRITE, QNN_DATATYPE_UFIXED_POINT_8, true, {1, H8, W8, C8})), err);
  VALIDATE(conv(model, "route8_0", "in8", H8, W8, C8, C8, 3, route_weights(0, C8), "route8_a", QNN_TENSOR_TYPE_NATIVE, QNN_DATATYPE_UFIXED_POINT_8), err);
  VALIDATE(conv(model, "route8_1", "route8_a", H8, W8, C8, C8, 3, route_weights(1, C8), "route8_b", QNN_TENSOR_TYPE_NATIVE, QNN_DATATYPE_UFIXED_POINT_8), err);
  VALIDATE(conv(model, "route8_2", "route8_b", H8, W8, C8, C8, 3, route_weights(2, C8), "out8", QNN_TENSOR_TYPE_APP_READ, QNN_DATATYPE_UFIXED_POINT_8), err);

  // THOR_NPU_ST=route8 leaves the 16-bit branch out: the CPU backend refuses a convolution on 16-bit activations.
  const char* only = getenv("THOR_NPU_ST");
  if (!only || std::string(only) != "route8") {
    VALIDATE(model.addTensor("in16", tensor("in16", QNN_TENSOR_TYPE_APP_WRITE, QNN_DATATYPE_UFIXED_POINT_16, true, {1, ST_H16, ST_W16, 8})), err);
    VALIDATE(conv(model, "sum16_0", "in16", ST_H16, ST_W16, 8, 16, 3, dense_weights(8, 16), "sum16_a", QNN_TENSOR_TYPE_NATIVE, QNN_DATATYPE_UFIXED_POINT_16), err);
    VALIDATE(conv(model, "sum16_1", "sum16_a", ST_H16, ST_W16, 16, 16, 1, pick_weights(16), "out16", QNN_TENSOR_TYPE_APP_READ, QNN_DATATYPE_UFIXED_POINT_16), err);
  }

  QnnModel* models[] = {&model};
  VALIDATE(getGraphInfoFromModels(*models, 1, graphsInfo), err);
  *numGraphsInfo = 1;
  return err;
}

QNN_API
ModelError_t QnnModel_freeGraphsInfo(GraphInfoPtr_t** graphs, uint32_t numGraphsInfo) {
  return qnn_wrapper_api::freeGraphsInfo(graphs, numGraphsInfo);
}
}
