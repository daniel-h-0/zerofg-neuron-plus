/*
 * spirv_jitter.h — standalone C11 SPIR-V binary rewriter for clip-space jitter injection.
 *
 * Patches Vertex (and optionally TessellationEvaluation) SPIR-V shaders to load a vec4
 * { jx_ndc, jy_ndc, w_guard, 0.0 } from a fixed 64-bit PhysicalStorageBuffer address
 * (encoded via uvec2 OpBitcast — requires PhysicalStorageBufferAddresses, NOT shaderInt64)
 * and apply gl_Position.xy += jitter_ndc * gl_Position.w immediately before every OpReturn
 * of the entry point function, unless (w_guard > 0.0 && floatBitsToUint(gl_Position.w) == 0x3f800000u).
 *
 * Zero descriptor-set changes, zero push-constant changes, zero CFG/branch additions (uses OpSelect).
 * Designed to pass spirv-val cleanly on SPIR-V 1.0 .. 1.6 modules.
 */
#ifndef THOR_SPIRV_JITTER_H
#define THOR_SPIRV_JITTER_H

#include <stddef.h>
#include <stdint.h>

/* SPIR-V constants (unified spec) */
#define SPV_MAGIC                         0x07230203u
#define SPV_OP_EXTENSION                  10u
#define SPV_OP_EXT_INST_IMPORT            11u
#define SPV_OP_MEMORY_MODEL               14u
#define SPV_OP_ENTRY_POINT                15u
#define SPV_OP_EXECUTION_MODE             16u
#define SPV_OP_CAPABILITY                 17u
#define SPV_OP_TYPE_VOID                  19u
#define SPV_OP_TYPE_BOOL                  20u
#define SPV_OP_TYPE_INT                   21u
#define SPV_OP_TYPE_FLOAT                 22u
#define SPV_OP_TYPE_VECTOR                23u
#define SPV_OP_TYPE_STRUCT                30u
#define SPV_OP_TYPE_POINTER               32u
#define SPV_OP_TYPE_FORWARD_POINTER       39u
#define SPV_OP_CONSTANT                   43u
#define SPV_OP_CONSTANT_COMPOSITE         44u
#define SPV_OP_FUNCTION                   54u
#define SPV_OP_FUNCTION_END               56u
#define SPV_OP_VARIABLE                   59u
#define SPV_OP_LOAD                       61u
#define SPV_OP_STORE                      62u
#define SPV_OP_ACCESS_CHAIN               65u
#define SPV_OP_DECORATE                   71u
#define SPV_OP_MEMBER_DECORATE            72u
#define SPV_OP_COMPOSITE_CONSTRUCT        80u
#define SPV_OP_COMPOSITE_EXTRACT          81u
#define SPV_OP_BITCAST                    124u
#define SPV_OP_FADD                       129u
#define SPV_OP_FMUL                       133u
#define SPV_OP_LOGICAL_AND                167u
#define SPV_OP_SELECT                     169u
#define SPV_OP_IEQUAL                     170u
#define SPV_OP_FORD_GREATER_THAN          186u
#define SPV_OP_RETURN                     253u

#define SPV_EXEC_VERTEX                   0u
#define SPV_EXEC_TESS_EVAL                2u
#define SPV_EXEC_GEOMETRY                 3u

#define SPV_ADDR_LOGICAL                  0u
#define SPV_ADDR_PSB64                    5348u
#define SPV_CAP_PSB_ADDRESSES             5347u

#define SPV_SC_OUTPUT                     3u
#define SPV_SC_PSB                        5349u

#define SPV_DEC_BLOCK                     2u
#define SPV_DEC_BUILTIN                   11u
#define SPV_DEC_NON_WRITABLE              24u
#define SPV_DEC_OFFSET                    35u

#define SPV_BUILTIN_POSITION              0u
#define SPV_MEM_ALIGNED                   2u

#define SPV_WORD(op, wc) (((uint32_t)(wc) << 16) | ((uint32_t)(op) & 0xffffu))

struct spv_buf {
    uint32_t *data;
    size_t len, cap;
    int oom;
};

static void spv_push(struct spv_buf *b, uint32_t w) {
    if (b->oom) return;
    if (b->len >= b->cap) {
        size_t ncap = b->cap ? b->cap * 2 : 1024;
        uint32_t *nd = (uint32_t *)malloc(ncap * sizeof(uint32_t));
        if (!nd) { b->oom = 1; return; }
        if (b->data && b->len) memcpy(nd, b->data, b->len * sizeof(uint32_t));
        free(b->data);
        b->data = nd;
        b->cap = ncap;
    }
    b->data[b->len++] = w;
}

static void spv_push_n(struct spv_buf *b, const uint32_t *words, size_t n) {
    for (size_t i = 0; i < n; i++) spv_push(b, words[i]);
}

static void spv_emit2(struct spv_buf *b, uint32_t op, uint32_t a) { spv_push(b, SPV_WORD(op, 2)); spv_push(b, a); }
static void spv_emit3(struct spv_buf *b, uint32_t op, uint32_t a, uint32_t c) {
    spv_push(b, SPV_WORD(op, 3)); spv_push(b, a); spv_push(b, c);
}
static void spv_emit4(struct spv_buf *b, uint32_t op, uint32_t a, uint32_t c, uint32_t d) {
    spv_push(b, SPV_WORD(op, 4)); spv_push(b, a); spv_push(b, c); spv_push(b, d);
}
static void spv_emit5(struct spv_buf *b, uint32_t op, uint32_t a, uint32_t c, uint32_t d, uint32_t e) {
    spv_push(b, SPV_WORD(op, 5)); spv_push(b, a); spv_push(b, c); spv_push(b, d); spv_push(b, e);
}
static void spv_emit6(struct spv_buf *b, uint32_t op, uint32_t a, uint32_t c, uint32_t d, uint32_t e, uint32_t f) {
    spv_push(b, SPV_WORD(op, 6)); spv_push(b, a); spv_push(b, c); spv_push(b, d); spv_push(b, e); spv_push(b, f);
}
static void spv_emit7(struct spv_buf *b, uint32_t op, uint32_t a, uint32_t c, uint32_t d, uint32_t e, uint32_t f, uint32_t g) {
    spv_push(b, SPV_WORD(op, 7)); spv_push(b, a); spv_push(b, c); spv_push(b, d); spv_push(b, e); spv_push(b, f); spv_push(b, g);
}

static void spv_emit_ext(struct spv_buf *b, const char *name) {
    size_t slen = strlen(name) + 1;
    size_t nwords = (slen + 3) / 4;
    spv_push(b, SPV_WORD(SPV_OP_EXTENSION, 1 + nwords));
    for (size_t i = 0; i < nwords; i++) {
        uint32_t w = 0;
        for (size_t j = 0; j < 4; j++) {
            size_t idx = i * 4 + j;
            if (idx < slen) w |= ((uint32_t)(uint8_t)name[idx]) << (j * 8);
        }
        spv_push(b, w);
    }
}

static int spv_str_eq(const uint32_t *words, size_t nwords, const char *target) {
    size_t tlen = strlen(target);
    if (tlen >= nwords * 4) return 0;
    const uint8_t *p = (const uint8_t *)words;
    for (size_t i = 0; i < tlen; i++) if (p[i] != (uint8_t)target[i]) return 0;
    return p[tlen] == 0;
}

static int spv_is_debug_op(uint32_t op) {
    return op == 3u /* OpSourceContinued */ || op == 4u /* OpSource */ ||
           op == 5u /* OpSourceExtension */ || op == 6u /* OpName */ ||
           op == 7u /* OpMemberName */ || op == 8u /* OpString */ ||
           op == 9u /* OpLine */ || op == 317u /* OpNoLine */ ||
           op == 330u /* OpModuleProcessed */;
}

static int spv_is_annotation_op(uint32_t op) {
    return op == 71u /* OpDecorate */ || op == 72u /* OpMemberDecorate */ ||
           op == 73u /* OpDecorationGroup */ || op == 74u /* OpGroupDecorate */ ||
           op == 75u /* OpGroupMemberDecorate */ || op == 5632u /* OpDecorateId */ ||
           op == 5633u /* OpDecorateString */ || op == 5634u /* OpMemberDecorateString */;
}

struct spv_patch_result {
    uint32_t *code;       /* malloc'd patched SPIR-V if patched == 1, else NULL */
    size_t word_count;
    int patched;          /* 1 = patched, 0 = untouched */
    int has_vertex;
    int has_position;
    int returns_patched;
    int error;            /* non-zero if malformed/unsupported */
};

/*
 * Patch a SPIR-V shader module to apply BDA clip-space jitter on BuiltIn Position.
 * bda_addr: 64-bit VkDeviceAddress of a 16-byte struct { float jx_ndc, jy_ndc, w_guard, pad; }.
 * patch_tes: also patch TessellationEvaluation shaders (usually 1).
 */
static struct spv_patch_result spv_patch_jitter(const uint32_t *in, size_t nwords, uint64_t bda_addr, int patch_tes) {
    struct spv_patch_result res;
    memset(&res, 0, sizeof(res));
    if (!in || nwords < 5 || in[0] != SPV_MAGIC) { res.error = 1; return res; }

    uint32_t version = in[1];
    uint32_t bound = in[3];
    if (bound == 0 || bound > (1u << 24)) { res.error = 2; return res; }

    /* Pass 1: inspect capabilities, extensions, entry points, BuiltIn Position, and existing types */
    int has_cap_psb = 0;
    int has_ext_psb = 0;
    uint32_t entry_func = 0;
    int entry_is_vertex_like = 0;

    /* BuiltIn Position tracking (up to 8 candidates for struct member or bare var) */
    uint32_t pos_struct_ids[8]; uint32_t pos_member_idxs[8]; int n_pos_structs = 0;
    uint32_t pos_bare_var = 0;

    /* Track pointer types: ptr_id -> (storage_class, pointee_id) via small dynamic array or direct scan */
    uint32_t ty_bool = 0, ty_u32 = 0, ty_f32 = 0, ty_v4f = 0, ty_v2u = 0;
    uint32_t ty_ptr_out_v4f = 0;
    uint32_t const_u32_0 = 0, const_f32_0 = 0, const_w_one = 0;

    /* For locating output variable pointing to pos_struct_ids */
    struct { uint32_t ptr_id, pointee; } out_ptrs[512];
    int n_out_ptrs = 0;
    uint32_t pos_var_id = 0;
    uint32_t pos_member_idx = 0;
    int pos_is_struct_member = 0;

    /* Locate section boundaries (word index in `in`) */
    size_t first_func = nwords;
    size_t pos_after_caps = 5;
    size_t pos_after_exts = 5;
    size_t pos_after_annots = 5;

    size_t pc = 5;
    while (pc < nwords) {
        uint32_t word = in[pc];
        uint32_t op = word & 0xffffu;
        uint32_t wc = word >> 16;
        if (wc == 0 || pc + wc > nwords) { res.error = 3; return res; }

        if (op == SPV_OP_CAPABILITY) {
            if (wc >= 2 && in[pc + 1] == SPV_CAP_PSB_ADDRESSES) has_cap_psb = 1;
            pos_after_caps = pc + wc;
            if (pos_after_exts < pos_after_caps) pos_after_exts = pos_after_caps;
            if (pos_after_annots < pos_after_caps) pos_after_annots = pos_after_caps;
        } else if (op == SPV_OP_EXTENSION) {
            if (wc >= 2 && spv_str_eq(&in[pc + 1], wc - 1, "SPV_KHR_physical_storage_buffer")) has_ext_psb = 1;
            pos_after_exts = pc + wc;
            if (pos_after_annots < pos_after_exts) pos_after_annots = pos_after_exts;
        } else if (op == SPV_OP_EXT_INST_IMPORT || op == SPV_OP_MEMORY_MODEL ||
                   op == SPV_OP_ENTRY_POINT || op == SPV_OP_EXECUTION_MODE ||
                   spv_is_debug_op(op) || spv_is_annotation_op(op)) {
            if (pc + wc > pos_after_annots) pos_after_annots = pc + wc;
        }

        if (op == SPV_OP_ENTRY_POINT && wc >= 4) {
            uint32_t em = in[pc + 1];
            if (em == SPV_EXEC_VERTEX || (patch_tes && em == SPV_EXEC_TESS_EVAL)) {
                /* If a module has multiple entry points, only patch if a single vertex-like one */
                if (!entry_func) { entry_func = in[pc + 2]; entry_is_vertex_like = 1; res.has_vertex = 1; }
                else { entry_is_vertex_like = 0; }
            }
        } else if (op == SPV_OP_MEMBER_DECORATE && wc >= 5) {
            if (in[pc + 3] == SPV_DEC_BUILTIN && in[pc + 4] == SPV_BUILTIN_POSITION && n_pos_structs < 8) {
                pos_struct_ids[n_pos_structs] = in[pc + 1];
                pos_member_idxs[n_pos_structs] = in[pc + 2];
                n_pos_structs++;
            }
        } else if (op == SPV_OP_DECORATE && wc >= 4) {
            if (in[pc + 2] == SPV_DEC_BUILTIN && in[pc + 3] == SPV_BUILTIN_POSITION) {
                pos_bare_var = in[pc + 1];
            }
        } else if (op == SPV_OP_TYPE_BOOL && wc == 2) {
            if (!ty_bool) ty_bool = in[pc + 1];
        } else if (op == SPV_OP_TYPE_INT && wc == 4) {
            if (in[pc + 2] == 32 && in[pc + 3] == 0 && !ty_u32) ty_u32 = in[pc + 1];
        } else if (op == SPV_OP_TYPE_FLOAT && wc == 3) {
            if (in[pc + 2] == 32 && !ty_f32) ty_f32 = in[pc + 1];
        } else if (op == SPV_OP_TYPE_VECTOR && wc == 4) {
            if (ty_f32 && in[pc + 2] == ty_f32 && in[pc + 3] == 4 && !ty_v4f) ty_v4f = in[pc + 1];
            if (ty_u32 && in[pc + 2] == ty_u32 && in[pc + 3] == 2 && !ty_v2u) ty_v2u = in[pc + 1];
        } else if (op == SPV_OP_TYPE_POINTER && wc == 4) {
            if (in[pc + 2] == SPV_SC_OUTPUT) {
                if (ty_v4f && in[pc + 3] == ty_v4f && !ty_ptr_out_v4f) ty_ptr_out_v4f = in[pc + 1];
                if (n_out_ptrs < 512) { out_ptrs[n_out_ptrs].ptr_id = in[pc + 1]; out_ptrs[n_out_ptrs].pointee = in[pc + 3]; n_out_ptrs++; }
            }
        } else if (op == SPV_OP_CONSTANT && wc == 4) {
            if (ty_u32 && in[pc + 1] == ty_u32 && in[pc + 3] == 0u && !const_u32_0) const_u32_0 = in[pc + 2];
            if (ty_u32 && in[pc + 1] == ty_u32 && in[pc + 3] == 0x3f800000u && !const_w_one) const_w_one = in[pc + 2];
            if (ty_f32 && in[pc + 1] == ty_f32 && in[pc + 3] == 0u && !const_f32_0) const_f32_0 = in[pc + 2];
        } else if (op == SPV_OP_VARIABLE && wc >= 4 && pc < first_func) {
            if (in[pc + 3] == SPV_SC_OUTPUT) {
                uint32_t vty = in[pc + 1], vid = in[pc + 2];
                if (pos_bare_var && vid == pos_bare_var) {
                    pos_var_id = vid;
                    pos_is_struct_member = 0;
                    if (!ty_ptr_out_v4f) ty_ptr_out_v4f = vty;
                } else {
                    for (int k = 0; k < n_out_ptrs; k++) {
                        if (out_ptrs[k].ptr_id == vty) {
                            for (int s = 0; s < n_pos_structs; s++) {
                                if (out_ptrs[k].pointee == pos_struct_ids[s]) {
                                    pos_var_id = vid;
                                    pos_member_idx = pos_member_idxs[s];
                                    pos_is_struct_member = 1;
                                }
                            }
                        }
                    }
                }
            }
        } else if (op == SPV_OP_FUNCTION) {
            if (first_func == nwords) first_func = pc;
            break; /* no types/globals after first function */
        }

        pc += wc;
    }

    if (!entry_is_vertex_like || !entry_func || !pos_var_id || !ty_f32 || !ty_v4f) {
        return res; /* not a patchable vertex shader; pass through untouched */
    }
    res.has_position = 1;

    /* Allocate fresh IDs for any missing types/constants and for our PSB struct */
    uint32_t next_id = bound;
    int emit_ty_bool = 0, emit_ty_u32 = 0, emit_ty_v2u = 0, emit_ptr_out_v4f = 0;
    int emit_c_u32_0 = 0, emit_c_f32_0 = 0, emit_c_w_one = 0, emit_c_member = 0;

    if (!ty_bool)        { ty_bool = next_id++; emit_ty_bool = 1; }
    if (!ty_u32)         { ty_u32 = next_id++; emit_ty_u32 = 1; }
    if (!ty_v2u)         { ty_v2u = next_id++; emit_ty_v2u = 1; }
    if (!ty_ptr_out_v4f) { ty_ptr_out_v4f = next_id++; emit_ptr_out_v4f = 1; }

    if (!const_u32_0)    { const_u32_0 = next_id++; emit_c_u32_0 = 1; }
    if (!const_f32_0)    { const_f32_0 = next_id++; emit_c_f32_0 = 1; }
    if (!const_w_one)    { const_w_one = next_id++; emit_c_w_one = 1; }

    uint32_t const_member_id = const_u32_0;
    if (pos_is_struct_member && pos_member_idx != 0) {
        const_member_id = next_id++;
        emit_c_member = 1;
    }

    /* PSB struct { vec4 data; } at offset 0, NonWritable, Block */
    uint32_t psb_struct_ty  = next_id++;
    uint32_t psb_struct_ptr = next_id++;
    uint32_t psb_v4f_ptr    = next_id++;
    uint32_t const_addr_lo  = next_id++;
    uint32_t const_addr_hi  = next_id++;
    uint32_t const_addr_v2u = next_id++;

    int need_ext_psb = (version < 0x00010500u && !has_ext_psb);

    /* Pass 2: emit rewritten SPIR-V */
    struct spv_buf out;
    memset(&out, 0, sizeof(out));
    out.cap = nwords + 128;
    out.data = (uint32_t *)malloc(out.cap * sizeof(uint32_t));
    if (!out.data) { res.error = 4; return res; }

    /* Header (bound fixed up at end) */
    spv_push_n(&out, in, 5);

    int emitted_cap = has_cap_psb;
    int emitted_ext = !need_ext_psb;
    int emitted_annots = 0;
    int emitted_types = 0;

    uint32_t cur_func = 0;
    pc = 5;
    while (pc < nwords) {
        uint32_t word = in[pc];
        uint32_t op = word & 0xffffu;
        uint32_t wc = word >> 16;

        /* Insert capability right after existing OpCapability block */
        if (!emitted_cap && pc >= pos_after_caps) {
            spv_emit2(&out, SPV_OP_CAPABILITY, SPV_CAP_PSB_ADDRESSES);
            emitted_cap = 1;
        }
        /* Insert extension right after existing OpExtension block */
        if (!emitted_ext && pc >= pos_after_exts) {
            spv_emit_ext(&out, "SPV_KHR_physical_storage_buffer");
            emitted_ext = 1;
        }
        /* Insert our struct decorations right after existing annotations */
        if (!emitted_annots && pc >= pos_after_annots) {
            spv_emit4(&out, SPV_OP_MEMBER_DECORATE, psb_struct_ty, 0u, SPV_DEC_NON_WRITABLE);
            spv_emit5(&out, SPV_OP_MEMBER_DECORATE, psb_struct_ty, 0u, SPV_DEC_OFFSET, 0u);
            spv_emit3(&out, SPV_OP_DECORATE, psb_struct_ty, SPV_DEC_BLOCK);
            emitted_annots = 1;
        }
        /* Insert our types and constants right before first OpFunction */
        if (!emitted_types && pc >= first_func) {
            if (emit_ty_bool)     spv_emit2(&out, SPV_OP_TYPE_BOOL, ty_bool);
            if (emit_ty_u32)      spv_emit4(&out, SPV_OP_TYPE_INT, ty_u32, 32u, 0u);
            if (emit_ty_v2u)      spv_emit4(&out, SPV_OP_TYPE_VECTOR, ty_v2u, ty_u32, 2u);
            if (emit_ptr_out_v4f) spv_emit4(&out, SPV_OP_TYPE_POINTER, ty_ptr_out_v4f, SPV_SC_OUTPUT, ty_v4f);

            spv_emit3(&out, SPV_OP_TYPE_FORWARD_POINTER, psb_struct_ptr, SPV_SC_PSB);
            spv_emit3(&out, SPV_OP_TYPE_STRUCT, psb_struct_ty, ty_v4f);
            spv_emit4(&out, SPV_OP_TYPE_POINTER, psb_struct_ptr, SPV_SC_PSB, psb_struct_ty);
            spv_emit4(&out, SPV_OP_TYPE_POINTER, psb_v4f_ptr, SPV_SC_PSB, ty_v4f);

            if (emit_c_u32_0)     spv_emit4(&out, SPV_OP_CONSTANT, ty_u32, const_u32_0, 0u);
            if (emit_c_f32_0)     spv_emit4(&out, SPV_OP_CONSTANT, ty_f32, const_f32_0, 0u);
            if (emit_c_w_one)     spv_emit4(&out, SPV_OP_CONSTANT, ty_u32, const_w_one, 0x3f800000u);
            if (emit_c_member)    spv_emit4(&out, SPV_OP_CONSTANT, ty_u32, const_member_id, pos_member_idx);

            spv_emit4(&out, SPV_OP_CONSTANT, ty_u32, const_addr_lo, (uint32_t)(bda_addr & 0xffffffffull));
            spv_emit4(&out, SPV_OP_CONSTANT, ty_u32, const_addr_hi, (uint32_t)(bda_addr >> 32));
            spv_emit5(&out, SPV_OP_CONSTANT_COMPOSITE, ty_v2u, const_addr_v2u, const_addr_lo, const_addr_hi);
            emitted_types = 1;
        }

        if (op == SPV_OP_MEMORY_MODEL && wc == 3) {
            /* Upgrade Logical -> PhysicalStorageBuffer64, keep memory model (GLSL450/Vulkan) */
            uint32_t addr_model = in[pc + 1];
            if (addr_model == SPV_ADDR_LOGICAL) addr_model = SPV_ADDR_PSB64;
            spv_emit3(&out, SPV_OP_MEMORY_MODEL, addr_model, in[pc + 2]);
            pc += wc;
            continue;
        }

        if (op == SPV_OP_FUNCTION && wc >= 3) {
            cur_func = in[pc + 2];
        } else if (op == SPV_OP_FUNCTION_END) {
            cur_func = 0;
        } else if (op == SPV_OP_RETURN && cur_func == entry_func) {
            /* Inject jitter epilogue right before OpReturn */
            uint32_t pos_ptr = pos_var_id;
            if (pos_is_struct_member) {
                pos_ptr = next_id++;
                spv_emit5(&out, SPV_OP_ACCESS_CHAIN, ty_ptr_out_v4f, pos_ptr, pos_var_id, const_member_id);
            }
            uint32_t pos_val   = next_id++;
            uint32_t pos_x     = next_id++;
            uint32_t pos_y     = next_id++;
            uint32_t pos_z     = next_id++;
            uint32_t pos_w     = next_id++;
            uint32_t w_bits    = next_id++;
            uint32_t is_one    = next_id++;
            uint32_t buf_ptr   = next_id++;
            uint32_t field_ptr = next_id++;
            uint32_t hdr_val   = next_id++;
            uint32_t jx        = next_id++;
            uint32_t jy        = next_id++;
            uint32_t w_guard   = next_id++;
            uint32_t guard_on  = next_id++;
            uint32_t skip      = next_id++;
            uint32_t dx        = next_id++;
            uint32_t dy        = next_id++;
            uint32_t new_x     = next_id++;
            uint32_t new_y     = next_id++;
            uint32_t out_x     = next_id++;
            uint32_t out_y     = next_id++;
            uint32_t new_pos   = next_id++;

            spv_emit4(&out, SPV_OP_LOAD, ty_v4f, pos_val, pos_ptr);
            spv_emit5(&out, SPV_OP_COMPOSITE_EXTRACT, ty_f32, pos_x, pos_val, 0u);
            spv_emit5(&out, SPV_OP_COMPOSITE_EXTRACT, ty_f32, pos_y, pos_val, 1u);
            spv_emit5(&out, SPV_OP_COMPOSITE_EXTRACT, ty_f32, pos_z, pos_val, 2u);
            spv_emit5(&out, SPV_OP_COMPOSITE_EXTRACT, ty_f32, pos_w, pos_val, 3u);

            spv_emit4(&out, SPV_OP_BITCAST, ty_u32, w_bits, pos_w);
            spv_emit5(&out, SPV_OP_IEQUAL, ty_bool, is_one, w_bits, const_w_one);

            spv_emit4(&out, SPV_OP_BITCAST, psb_struct_ptr, buf_ptr, const_addr_v2u);
            spv_emit5(&out, SPV_OP_ACCESS_CHAIN, psb_v4f_ptr, field_ptr, buf_ptr, const_u32_0);
            spv_emit6(&out, SPV_OP_LOAD, ty_v4f, hdr_val, field_ptr, SPV_MEM_ALIGNED, 16u);

            spv_emit5(&out, SPV_OP_COMPOSITE_EXTRACT, ty_f32, jx, hdr_val, 0u);
            spv_emit5(&out, SPV_OP_COMPOSITE_EXTRACT, ty_f32, jy, hdr_val, 1u);
            spv_emit5(&out, SPV_OP_COMPOSITE_EXTRACT, ty_f32, w_guard, hdr_val, 2u);

            spv_emit5(&out, SPV_OP_FORD_GREATER_THAN, ty_bool, guard_on, w_guard, const_f32_0);
            spv_emit5(&out, SPV_OP_LOGICAL_AND, ty_bool, skip, is_one, guard_on);

            spv_emit5(&out, SPV_OP_FMUL, ty_f32, dx, jx, pos_w);
            spv_emit5(&out, SPV_OP_FMUL, ty_f32, dy, jy, pos_w);
            spv_emit5(&out, SPV_OP_FADD, ty_f32, new_x, pos_x, dx);
            spv_emit5(&out, SPV_OP_FADD, ty_f32, new_y, pos_y, dy);

            spv_emit6(&out, SPV_OP_SELECT, ty_f32, out_x, skip, pos_x, new_x);
            spv_emit6(&out, SPV_OP_SELECT, ty_f32, out_y, skip, pos_y, new_y);

            spv_emit7(&out, SPV_OP_COMPOSITE_CONSTRUCT, ty_v4f, new_pos, out_x, out_y, pos_z, pos_w);
            spv_emit3(&out, SPV_OP_STORE, pos_ptr, new_pos);

            res.returns_patched++;
        }

        spv_push_n(&out, &in[pc], wc);
        pc += wc;
    }

    if (out.oom || res.returns_patched == 0) {
        free(out.data);
        if (out.oom) res.error = 5;
        return res;
    }

    out.data[3] = next_id;
    res.code = out.data;
    res.word_count = out.len;
    res.patched = 1;
    return res;
}

#endif /* THOR_SPIRV_JITTER_H */
