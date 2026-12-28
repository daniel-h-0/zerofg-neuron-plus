#!/usr/bin/env python3
"""Add ZeroSR to a copy of DroidDeck's effects_chain.c as scaling mode 9: into_chain.py WAYLANDCOMP_SRC

Each edit has to match exactly once, so another DroidDeck fails here and not on the screen.
"""
import sys
from pathlib import Path

EDITS = [
    ('static int spatial_mode(int m) { return m >= 3 && m <= 8; }', 'static int spatial_mode(int m) { return m >= 3 && m <= 9; }'),
    ('    if (mode < 0 || mode > 8) mode = 0;\n    set_begin(); g_set.scaling = mode;', '    if (mode < 0 || mode > 9) mode = 0;\n    set_begin(); g_set.scaling = mode;'),
    # alloc_ds also serves one retained feature target per context.
    ('    VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, FX_CONTEXTS * 5 + 6 + VKP_QUEUE_FRAMES};',
     '    /* Each context can retain two outputs, a scene, EASU, NIS and ZeroSR. */\n'
     '    const uint32_t sampled_sets = FX_CONTEXTS * 6 + 6 + VKP_QUEUE_FRAMES;\n'
     '    VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sampled_sets};'),
    ('                                      .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT, .maxSets = FX_CONTEXTS * 5 + 6 + VKP_QUEUE_FRAMES,', '                                      .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT, .maxSets = sampled_sets,'),
    # jitter_sr_hook.h already includes zsr_spatial.h and owns its teardown.
    ('    return (m >= 0 && m <= 8) ? n[m] : "?";',
     '    return m == 9 ? "ZeroSR" : (m >= 0 && m <= 8) ? n[m] : "?";'),
    # An increase on one axis alongside a reduction on the other needs a
    # downsampling filter. Keep that case on DroidDeck's plain scaling path.
    ('    const int nis_fallback = spatial == 7',
     '    if (spatial == 9 && (cw < scene_w || ch < scene_h)) spatial = 0;\n    const int nis_fallback = spatial == 7'),
    ('    if (spatial == 7 && nis_falls_back(in_w, in_h, cw, ch)) spatial = 4;',
     '    if (spatial == 9 && (cw < in_w || ch < in_h)) return 1;\n    if (spatial == 7 && nis_falls_back(in_w, in_h, cw, ch)) spatial = 4;'),
    ('    if (objects_ensure() != 0 || pipelines_ensure(spatial, &g_generated_settings) != 0) return 0;',
     '    if (objects_ensure() != 0 || pipelines_ensure(spatial, &g_generated_settings) != 0 ||\n        (spatial == 9 && zsr_create() != 0)) return 0;'),
    # ZeroSR owns this draw. A failed setup can use the ordinary
    # resize below, never a second filter chosen for a different mode.
    ('    if (use_jsr) jsr_flush_pending_dump();',
     '    if (use_jsr) jsr_flush_pending_dump();\n'
     '#ifdef ZSR_KNOTS\n'
     '    if (use_jsr && g_jsr_cfg.mode >= 1 &&\n'
     '        (spatial == 9 || g_jsr_cfg.grid_mode == JSR_GRID_ANY ||\n'
     '         (g_jsr_cfg.grid_mode == JSR_GRID_NPU && g_jsr_cfg.npu_knots))) spatial = 0;\n'
     '#endif'),
    # A saved GPU filter is dormant when a Zero profile already scaled
    # the picture. Allocate the feature target only on an actual draw.
    ('        } else if (spatial) {',
     '        } else if (spatial && (spatial != 9 || zsr_ensure(scene_w, scene_h) == 0)) {'),
    ('            } else if (spatial == 6) {\n                struct pc_rcas pc', '            } else if (spatial == 9) {\n                zsr_show(cmd, dst, g_scene.ds, scene_w, scene_h, zsr_cells(cmd, g_scene.ds, scene_w, scene_h, cw, ch, s->sharp_pct, 1.f));\n            } else if (spatial == 6) {\n                struct pc_rcas pc'),
]


def patch(text):
    # Current Zero already has the filter. Older trees need the same
    # edits to compare both models with identical scaling geometry.
    if all(text.count(result) == 1 for _, result in EDITS):
        return text
    for old, result in EDITS:
        if text.count(old) != 1 or result in text:
            raise ValueError(f"expected unmodified filter near {old[:78]!r}")
        text = text.replace(old, result)
    return text


def main():
    f = Path(sys.argv[1]) / 'effects_chain.c'; s = f.read_text()
    f.write_text(patch(s))


if __name__ == '__main__': main()
