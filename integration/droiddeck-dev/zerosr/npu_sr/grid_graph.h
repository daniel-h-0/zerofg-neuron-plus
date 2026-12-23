// ZeroSR Lite on the actual source lattice. No SDK model library or per-size
// weight files. Build once per source size and keep all tensor metadata alive.
#pragma once
#include "grid_q8.h"

struct GridGraph {
    uint32_t dims[24][4]{}, used = 0;
    Qnn_ScaleOffset_t scales[2][8]{};
    uint32_t border[8]{0,0,1,1,1,1,0,0}, unit[2]{1,1}, none[4]{};
    Qnn* q = nullptr;
    Qnn_GraphHandle_t graph = nullptr;
    bool valid = true;

    Qnn_Tensor_t tensor(const char* name, Qnn_TensorType_t kind, Qnn_DataType_t type,
                        std::initializer_list<uint32_t> shape, Qnn_ScaleOffset_t quant,
                        const void* data=nullptr, uint32_t bytes=0, const float* per_axis=nullptr) {
        Qnn_Tensor_t t = QNN_TENSOR_INIT;
        if (!valid || used >= 24 || shape.size() > 4) { valid = false; return t; }
        t.version = QNN_TENSOR_VERSION_1;
        auto& a = t.v1;
        a.name = name; a.type = kind; a.dataFormat = QNN_TENSOR_DATA_FORMAT_FLAT_BUFFER;
        a.dataType = type; a.rank = (uint32_t)shape.size(); a.dimensions = dims[used++];
        std::copy(shape.begin(), shape.end(), a.dimensions);
        a.memType = QNN_TENSORMEMTYPE_RAW;
        a.clientBuf.data = const_cast<void*>(data);
        a.clientBuf.dataSize = bytes;
        if (per_axis) {
            auto s = scales[per_axis == kGridS1];
            for (unsigned i=0; i<8; i++) s[i] = {per_axis[i], 0};
            a.quantizeParams.encodingDefinition = QNN_DEFINITION_DEFINED;
            a.quantizeParams.quantizationEncoding = QNN_QUANTIZATION_ENCODING_AXIS_SCALE_OFFSET;
            a.quantizeParams.axisScaleOffsetEncoding = {3, 8, s};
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
               std::vector<Qnn_Tensor_t>& in, std::vector<Qnn_Tensor_t>& out) {
        q = &backend;
        if (q->api.graphCreate(ctx, "continuous_grid_lite", nullptr, &graph) != QNN_SUCCESS) return false;
        constexpr auto u8 = QNN_DATATYPE_UFIXED_POINT_8;
        constexpr auto tmp = QNN_TENSOR_TYPE_NATIVE, constant = QNN_TENSOR_TYPE_STATIC;
        Qnn_ScaleOffset_t input = {1.f/255.f, 0};
        auto x = tensor("luma", QNN_TENSOR_TYPE_APP_WRITE, u8, {1,h,w,1}, input);
        in = {x};
        auto edges = param(QNN_OP_PAD_PARAM_PAD_AMOUNT,"border",{4,2},border,sizeof border);
        Qnn_Param_t scheme = QNN_PARAM_INIT;
        scheme.paramType = QNN_PARAMTYPE_SCALAR; scheme.name = QNN_OP_PAD_PARAM_SCHEME;
        scheme.scalarParam.dataType = QNN_DATATYPE_UINT_32;
        // One cell per side makes inclusive mirror exactly edge replication.
        // Wider borders need a fresh equivalence check. See measurements/HTP.md.
        scheme.scalarParam.uint32Value = QNN_OP_PAD_SCHEME_MIRROR_SYMMETRIC;
        auto stride = param(QNN_OP_CONV_2D_PARAM_STRIDE,"stride",{2},unit,sizeof unit);
        auto dilation = param(QNN_OP_CONV_2D_PARAM_DILATION,"dilation",{2},unit,sizeof unit);
        auto pad = param(QNN_OP_CONV_2D_PARAM_PAD_AMOUNT,"padding",{2,2},none,sizeof none);
        Qnn_ScaleOffset_t conv[] = {{GRID_CONV0},{GRID_CONV1}};
        Qnn_ScaleOffset_t act[] = {{GRID_ACT0},{GRID_ACT1}};
        Qnn_ScaleOffset_t slope[] = {{GRID_SLOPE0},{GRID_SLOPE1}};
        for (int i=0; i<2; ++i) {
            uint32_t channels = i ? 8 : 1;
            auto padded = tensor(i?"edge1":"edge0", tmp, u8, {1,h+2,w+2,channels}, input);
            if (!op(i?"pad1":"pad0", QNN_OP_PAD, {x}, padded, {scheme,edges})) return false;
            auto weight = tensor(i?"w1":"w0", constant, QNN_DATATYPE_SFIXED_POINT_8,
                {3,3,channels,8}, {}, i?kGridW1:kGridW0, 72*channels, i?kGridS1:kGridS0);
            auto y = tensor(i?"y1":"y0", tmp, u8, {1,h,w,8}, conv[i]);
            if (!op(i?"conv1":"conv0", QNN_OP_CONV_2D, {padded,weight}, y, {stride,dilation,pad})) return false;
            auto a = tensor(i?"a1":"a0", constant, u8, {1,1,1,8}, slope[i], i?kGridA1:kGridA0, 8);
            x = tensor(i?"features":"hidden", i?QNN_TENSOR_TYPE_APP_READ:tmp, u8, {1,h,w,8}, act[i]);
            if (!op(i?"prelu1":"prelu0", QNN_OP_PRELU, {y,a}, x)) return false;
            input = act[i];
        }
        out = {x};
        auto e = q->api.graphFinalize(graph, nullptr, nullptr);
        if (e != QNN_SUCCESS) say("Grid finalize failed %lu", (unsigned long)e);
        return e == QNN_SUCCESS;
    }
};
