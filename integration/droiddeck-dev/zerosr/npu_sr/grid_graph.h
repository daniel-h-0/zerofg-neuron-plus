// ZeroSR Lite and shared knots on the actual source lattice. No SDK model library or per-size
// weight files. Build once per source size and keep all tensor metadata alive.
#pragma once
#include "grid_q8.h"
#include "knot_model.h"

struct GridGraph {
    // Knots needs the input, five parameters, one luma pad, four
    // tensors per block, head and output. Lite uses 15 slots.
    static constexpr unsigned capacity = 9 + 4*KNOT_DEPTH;
    uint32_t dims[capacity][4]{}, used = 0;
    KnotModel model;
    Qnn_ScaleOffset_t scales[KNOT_DEPTH + 1][KnotModel::first_channels]{};
    unsigned kernels = 0;
    uint32_t border[8]{}, unit[2]{1,1}, none[4]{}, inner[4]{1,1,1,1};
    Qnn* q = nullptr;
    Qnn_GraphHandle_t graph = nullptr;
    bool valid = true;

    Qnn_Tensor_t tensor(const char* name, Qnn_TensorType_t kind, Qnn_DataType_t type,
                        std::initializer_list<uint32_t> shape, Qnn_ScaleOffset_t quant,
                        const void* data=nullptr, uint32_t bytes=0, const float* per_axis=nullptr) {
        Qnn_Tensor_t t = QNN_TENSOR_INIT;
        if (!valid || used >= capacity || shape.size() > 4) { valid = false; return t; }
        t.version = QNN_TENSOR_VERSION_1;
        auto& a = t.v1;
        a.name = name; a.type = kind; a.dataFormat = QNN_TENSOR_DATA_FORMAT_FLAT_BUFFER;
        a.dataType = type; a.rank = (uint32_t)shape.size(); a.dimensions = dims[used++];
        std::copy(shape.begin(), shape.end(), a.dimensions);
        a.memType = QNN_TENSORMEMTYPE_RAW;
        a.clientBuf.data = const_cast<void*>(data);
        a.clientBuf.dataSize = bytes;
        if (per_axis) {
            const unsigned n = a.dimensions[3];
            if (kernels >= KNOT_DEPTH + 1 || !n || n > KnotModel::first_channels) { valid = false; return t; }
            auto s = scales[kernels++];
            for (unsigned i=0; i<n; i++) s[i] = {per_axis[i], 0};
            a.quantizeParams.encodingDefinition = QNN_DEFINITION_DEFINED;
            a.quantizeParams.quantizationEncoding = QNN_QUANTIZATION_ENCODING_AXIS_SCALE_OFFSET;
            a.quantizeParams.axisScaleOffsetEncoding = {3, n, s};
        } else if (quant.scale > 0) {
            a.quantizeParams.encodingDefinition = QNN_DEFINITION_DEFINED;
            a.quantizeParams.quantizationEncoding = QNN_QUANTIZATION_ENCODING_SCALE_OFFSET;
            a.quantizeParams.scaleOffsetEncoding = quant;
        }
        auto e = q->api.tensorCreateGraphTensor(graph, &t);
        if (e != QNN_SUCCESS) { say("Grid tensor %s failed %lu", name, (unsigned long)e); valid=false; }
        return t;
    }

    Qnn_Param_t param(const char* key, const char* name, std::initializer_list<uint32_t> shape,
                      uint32_t* data, uint32_t bytes) {
        Qnn_Param_t p = QNN_PARAM_INIT;
        p.name = key; p.paramType = QNN_PARAMTYPE_TENSOR;
        p.tensorParam = tensor(name, QNN_TENSOR_TYPE_STATIC, QNN_DATATYPE_UINT_32, shape, {}, data, bytes);
        return p;
    }

    bool op(const char* name, const char* type, std::vector<Qnn_Tensor_t> inputs,
            Qnn_Tensor_t output, std::vector<Qnn_Param_t> params = {}) {
        if (!valid) return false;
        Qnn_OpConfig_t c = QNN_OPCONFIG_INIT;
        c.version = QNN_OPCONFIG_VERSION_1;
        c.v1.name = name; c.v1.packageName = QNN_OP_PACKAGE_NAME_QTI_AISW; c.v1.typeName = type;
        c.v1.numOfParams = params.size(); c.v1.params = params.data();
        c.v1.numOfInputs = inputs.size(); c.v1.inputTensors = inputs.data();
        c.v1.numOfOutputs = 1; c.v1.outputTensors = &output;
        auto e = q->api.graphAddNode(graph, c);
        if (e != QNN_SUCCESS) { say("Grid op %s failed %lu", name, (unsigned long)e); return false; }
        return true;
    }

    bool build(Qnn& backend, Qnn_ContextHandle_t ctx, uint32_t w, uint32_t h,
               std::vector<Qnn_Tensor_t>& in, std::vector<Qnn_Tensor_t>& out,
               int pct = -1, uint32_t ow = 0, uint32_t oh = 0) {
        const bool knots = pct >= 0;
        if (knots && (pct > 100 || !zsr_side(w,h,ow,oh))) return false;
        q = &backend;
        // Keep the cost of each fresh size down. Leave legacy Lite's
        // graph configuration unchanged.
        QnnHtpGraph_CustomConfig_t hc = QNN_HTP_GRAPH_CUSTOM_CONFIG_INIT;
        hc.option = QNN_HTP_GRAPH_CONFIG_OPTION_OPTIMIZATION;
        hc.optimizationOption.type = QNN_HTP_GRAPH_OPTIMIZATION_TYPE_FINALIZE_OPTIMIZATION_FLAG;
        hc.optimizationOption.floatValue = 1.f;
        QnnGraph_Config_t gc = QNN_GRAPH_CONFIG_INIT;
        gc.option = QNN_GRAPH_CONFIG_OPTION_CUSTOM; gc.customConfig = &hc;
        const QnnGraph_Config_t* gcfg[] = {&gc, nullptr};
        if (q->api.graphCreate(ctx, knots ? "zerosr_knots" : "continuous_grid_lite",
                                knots ? gcfg : nullptr, &graph) != QNN_SUCCESS) return false;
        constexpr auto u8 = QNN_DATATYPE_UFIXED_POINT_8;
        constexpr auto tmp = QNN_TENSOR_TYPE_NATIVE, constant = QNN_TENSOR_TYPE_STATIC;
        Qnn_ScaleOffset_t input = {1.f/255.f, 0};
        auto x = tensor("luma", QNN_TENSOR_TYPE_APP_WRITE, u8, {1,h,w,1}, input);
        in = {x};
        const uint32_t side = knots ? KnotModel::side : 3;
        border[2] = border[3] = border[4] = border[5] = side/2;
        auto edges = param(QNN_OP_PAD_PARAM_PAD_AMOUNT,"border",{4,2},border,sizeof border);
        Qnn_Param_t scheme = QNN_PARAM_INIT;
        scheme.paramType = QNN_PARAMTYPE_SCALAR; scheme.name = QNN_OP_PAD_PARAM_SCHEME;
        scheme.scalarParam.dataType = QNN_DATATYPE_UINT_32;
        // Inclusive reflection of the luma plane. With one cell on each
        // side this is also edge replication, as required by Grid Lite.
        scheme.scalarParam.uint32Value = QNN_OP_PAD_SCHEME_MIRROR_SYMMETRIC;
        auto stride = param(QNN_OP_CONV_2D_PARAM_STRIDE,"stride",{2},unit,sizeof unit);
        auto dilation = param(QNN_OP_CONV_2D_PARAM_DILATION,"dilation",{2},unit,sizeof unit);
        auto pad = param(QNN_OP_CONV_2D_PARAM_PAD_AMOUNT,"padding",{2,2},none,sizeof none);
        auto hidden_pad = knots
            ? param(QNN_OP_CONV_2D_PARAM_PAD_AMOUNT, "hidden_border", {2,2}, inner, sizeof inner)
            : pad;
        struct Block {
            const char *edge, *pad, *weight, *y, *conv, *slope, *x, *prelu;
        };
        static constexpr Block names[] = {
            {"edge0", "pad0", "w0", "y0", "conv0", "a0", "hidden",   "prelu0"},
            {"edge1", "pad1", "w1", "y1", "conv1", "a1", "features", "prelu1"},
            {"edge2", "pad2", "w2", "y2", "conv2", "a2", "detail",   "prelu2"}
        };
        static_assert(KNOT_DEPTH == sizeof(names)/sizeof(names[0]), "Missing HTP tensor names");
        const int depth = knots ? KNOT_DEPTH : 2;
        Qnn_ScaleOffset_t conv[KNOT_DEPTH] = {{GRID_CONV0},{GRID_CONV1}};
        Qnn_ScaleOffset_t act[KNOT_DEPTH] = {{GRID_ACT0},{GRID_ACT1}};
        Qnn_ScaleOffset_t slope[KNOT_DEPTH] = {{GRID_SLOPE0},{GRID_SLOPE1}};
        const int8_t* data[KNOT_DEPTH] = {kGridW0,kGridW1};
        const float* scale[KNOT_DEPTH] = {kGridS0,kGridS1};
        const uint8_t* alpha[KNOT_DEPTH] = {kGridA0,kGridA1};
        if (knots) {
            model.prepare(w, h, ow, oh, pct);
            for (int i = 0; i < depth; ++i) {
                const auto a = model.conv(i), b = model.activation(i);
                conv[i] = {a.scale, a.offset};
                act[i] = {b.scale, b.offset};
                slope[i] = {model.slope[i].scale, model.slope[i].offset};
                alpha[i] = model.slope[i].values;
            }
            data[0] = model.first.weights[0];
            data[1] = model.second.weights[0];
            data[2] = model.third.weights[0];
            scale[0] = model.first.scale;
            scale[1] = model.second.scale;
            scale[2] = model.third.scale;
        }
        constexpr auto i8 = QNN_DATATYPE_SFIXED_POINT_8;
        uint32_t channels = 1; // luma, then the preceding block's output width
        for (int i = 0; i < depth; ++i) {
            const auto& name = names[i];
            const uint32_t k = i ? 3 : side;
            const uint32_t width = knots ? (i ? KnotModel::channels : KnotModel::first_channels) : 8;
            // Mirror the source to preserve constant images.
            // Hidden tensors are zero-centred. Their convolution can handle
            // missing neighbours without materialising a larger hidden plane.
            const bool fused = knots && i;
            auto padded = x;
            if (!fused) {
                padded = tensor(name.edge, tmp, u8, {1,h+k-1,w+k-1,channels}, input);
                if (!op(name.pad, QNN_OP_PAD, {x}, padded, {scheme,edges})) return false;
            }
            auto weight = tensor(name.weight, constant, i8, {k,k,channels,width},
                                 {}, data[i], k*k*width*channels, scale[i]);
            auto y = tensor(name.y, tmp, u8, {1,h,w,width}, conv[i]);
            if (!op(name.conv, QNN_OP_CONV_2D, {padded,weight}, y, {stride,dilation,fused ? hidden_pad : pad})) return false;
            auto a = tensor(name.slope, constant, u8, {1,1,1,width}, slope[i], alpha[i], width);
            x = tensor(name.x, i == depth-1 && !knots ? QNN_TENSOR_TYPE_APP_READ : tmp,
                       u8, {1,h,w,width}, act[i]);
            if (!op(name.prelu, QNN_OP_PRELU, {y,a}, x)) return false;
            input = act[i];
            channels = width;
        }
        if (knots) {
            auto weight = tensor("head", constant, i8, {1,1,KnotModel::channels,4}, {}, model.head.weights,
                                 sizeof(model.head.weights), model.head.scale);
            auto result = tensor("knots", QNN_TENSOR_TYPE_APP_READ, u8, {1,h,w,4}, {model.output.scale, model.output.offset});
            if (!op("readout", QNN_OP_CONV_2D, {x,weight}, result, {stride,dilation,pad})) return false;
            x = result;
        }
        out = {x};
        auto e = q->api.graphFinalize(graph, nullptr, nullptr);
        if (e != QNN_SUCCESS) say("Grid finalize failed %lu", (unsigned long)e);
        return e == QNN_SUCCESS;
    }
};
