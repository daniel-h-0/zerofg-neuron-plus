"""Exercise the patched Wayland attachment blocks without a display or renderer."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def extract(source, start, stop):
    pos = source.index(start)
    return source[pos:source.index(stop, pos)]


def check(src):
    code = (src / 'compositor.c').read_text()
    take = extract(code, '    st->jitter_serial = st->jitter_commit_ns = 0;', '    st->attach =')
    detach = extract(code, '        if (!db) ', '        if (!buffer) g_pace.null_attaches++;')
    apply = extract(code, '            if (s->dmabuf != buffer || s->dmabuf_buf != db) {',
                    '            take_dmabuf(')
    scene = extract(code, '    jsr_attach_source(g_hud_surface', '    int vr_shown =')
    render = code[:code.index(scene)]
    if not 0 <= render.rfind('s->drawn = 0;') < render.rfind('add_tree(&dl, s,'):
        raise ValueError('sample the source only after building the scene')
    harness = r"""
#include <assert.h>
#include <stdatomic.h>
#include <stddef.h>
#include "jitter_shm.h"
struct dmabuf_buffer { uint64_t jitter_id; int width, height; };
struct state { uint64_t jitter_serial, jitter_commit_ns; int attach; struct dmabuf_buffer *buffer; };
struct surface {
    uint64_t jitter_surface, jitter_serial;
    struct jitter_attachment jitter_source;
    struct state *waiting;
    int pending_attach, drawn;
    struct dmabuf_buffer *pending_buffer, *dmabuf, *dmabuf_buf;
};
static uint64_t jitter_surface_count, jitter_buffer_count, clock_ns = 10;
static uint64_t now_ns(void) { return clock_ns++; }
static struct dmabuf_buffer *get_dmabuf(struct dmabuf_buffer *b) { return b && b->width ? b : NULL; }
static void take(struct surface *s, struct state *st, struct dmabuf_buffer *b) {
    s->pending_attach = 1;
    s->pending_buffer = b;
    TAKE
    st->attach = 1;
    st->buffer = b;
}
static void apply_buffer(struct surface *s, struct state *st) {
    struct dmabuf_buffer *buffer = st->buffer, *db = get_dmabuf(buffer);
    DETACH
    if (db) {
        APPLY
    }
    s->dmabuf = s->dmabuf_buf = db;
}
static _Atomic int g_stream_on;
static const struct jitter_attachment *sample;
static void jsr_attach_source(const struct jitter_attachment *a) { sample = a; }
static void scene(struct surface *g_hud_surface) {
    SCENE
}
int main(void) {
    struct surface s = {0};
    struct dmabuf_buffer a = {0,1280,720}, b = {0,1280,720}, c = {0,1280,720};
    struct state x = {0}, y = {0};
    take(&s, &x, &a); apply_buffer(&s, &x);
    take(&s, &y, &a); apply_buffer(&s, &y);
    assert(s.jitter_serial == 1 && s.jitter_source.commit_ns == 10);
    take(&s, &x, &b); s.waiting = &x;
    take(&s, &y, &b); s.waiting = NULL; apply_buffer(&s, &y);
    assert(s.jitter_source.serial == 2 && s.jitter_source.commit_ns == x.jitter_commit_ns);
    take(&s, &x, &c); s.waiting = &x;
    take(&s, &y, &a); s.waiting = NULL; apply_buffer(&s, &y);
    assert(s.jitter_source.serial == 4 && s.jitter_source.buffer == a.jitter_id);
    scene(&s); assert(!sample);
    s.drawn = 1; scene(&s); assert(sample == &s.jitter_source);
    g_stream_on = 1; scene(&s); assert(!sample);
    g_stream_on = 0;
    /* Leaving the DMA stream for a null or shared-memory attachment
       breaks identity even when the same game buffer comes back. */
    struct dmabuf_buffer shm = {0};
    for (int i = 0; i < 2; ++i) {
        uint64_t previous = s.jitter_source.surface;
        assert(previous && s.jitter_source.buffer == a.jitter_id);
        take(&s, &x, i ? &shm : NULL); apply_buffer(&s, &x);
        scene(&s); assert(!sample && !s.jitter_source.serial);
        take(&s, &x, &a); apply_buffer(&s, &x);
        scene(&s); assert(sample && sample->surface && sample->surface != previous);
        assert(sample->buffer == a.jitter_id && sample->commit_ns == x.jitter_commit_ns);
    }
    s.dmabuf_buf = NULL; scene(&s); assert(!sample);
    scene(NULL); assert(!sample);
}
"""
    harness = harness.replace('TAKE', take).replace('DETACH', detach)
    harness = harness.replace('APPLY', apply).replace('SCENE', scene)
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / 'attachment'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-Wall', '-Werror', '-I', str(src),
                        '-x', 'c', '-', '-o', str(exe)], check=True, input=harness, text=True)
        subprocess.run([exe], check=True)
    print('PASS compositor attachment repeats, replacements, detachments and scene membership')


if __name__ == '__main__':
    check(Path(sys.argv[1]))
