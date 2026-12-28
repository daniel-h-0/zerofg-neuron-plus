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
    scene = extract(code, '    const struct jitter_attachment *source =', '    static int cursor_layer_said;')
    if 'dl->top = s;\n    s->drawn = 1;' not in code:
        raise ValueError('track the last surface actually added to the draw list')
    render = code[:code.index(scene)]
    if not 0 <= render.rfind('s->drawn = 0;') < render.rfind('add_tree(&dl, s,') < render.rfind('add_cursor(&dl, w)'):
        raise ValueError('sample the source only after building the scene')
    harness = r"""
#include <assert.h>
#include <stdatomic.h>
#include <stddef.h>
#include <string.h>
#include "jitter_shm.h"
struct dmabuf_buffer { uint64_t jitter_id; int width, height; };
struct state { uint64_t jitter_serial, jitter_commit_ns; int attach; struct dmabuf_buffer *buffer; };
struct client_info { int pid; char name[64]; };
struct surface {
    struct client_info *resource;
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
static uint32_t owner_pid;
static int cursor_on, is_scope;
static void jsr_attach_source(const struct jitter_attachment *a, uint32_t pid, int gamescope) {
    is_scope = gamescope;
    sample = a;
    owner_pid = pid;
}
struct vkp_draw { int blend, dx, dy, dw, dh; float sx, sy, sw, sh; };
static struct vkp_draw game = {.dw=1280,.dh=720,.sw=1280,.sh=720};
static struct client_info *client_info_of(struct client_info *c) { return c; }
static struct client_info *wl_resource_get_client(struct client_info *c) { return c; }
static void scene(struct surface *g_hud_surface, struct surface *last) {
    struct { struct surface *top; int n; struct vkp_draw *d; } dl = {last, !!last, &game};
    const int w=1280,h=720;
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
    struct client_info client = {42};
    struct surface overlay = {0};
    s.resource = &client;
    scene(&s,&s); assert(!sample && !owner_pid);
    s.drawn = 1;
    scene(&s,&s); assert(sample == &s.jitter_source && owner_pid == 42);
    /* Preserve the old attachment for 720p but do not claim that the
     * game fills the composed scene when another draw is on top. */
    scene(&s,&overlay); assert(sample == &s.jitter_source && !owner_pid);
    scene(&s,NULL); assert(sample == &s.jitter_source && !owner_pid);
    cursor_on = 1; scene(&s,&s); assert(!owner_pid); cursor_on = 0;
    game.blend = 1; scene(&s,&s); assert(!owner_pid); game.blend = 0;
    game.dx = 1; scene(&s,&s); assert(!owner_pid); game.dx = 0;
    game.dh = 712; scene(&s,&s); assert(!owner_pid); game.dh = 720;
    game.sw = 1279; scene(&s,&s); assert(!owner_pid); game.sw = 1280;
    game.sy = 1; scene(&s,&s); assert(!owner_pid); game.sy = 0;
    scene(&s,&s); assert(owner_pid == 42);
    assert(!is_scope);
    strcpy(client.name, "gamescope-copy"); scene(&s,&s); assert(!is_scope);
    strcpy(client.name, "gamescope"); scene(&s,&s); assert(is_scope && owner_pid==42);
    scene(&s,&overlay); assert(!is_scope && !owner_pid);
    client.pid = -1; scene(&s,&s); assert(!owner_pid);
    s.resource = NULL; scene(&s,&s); assert(!owner_pid);
    s.resource = &client; client.pid = 42;
    g_stream_on = 1; scene(&s,&s); assert(!sample && !owner_pid);
    g_stream_on = 0;
    /* Leaving the DMA stream for a null or shared-memory attachment
       breaks identity even when the same game buffer comes back. */
    struct dmabuf_buffer shm = {0};
    for (int i = 0; i < 2; ++i) {
        uint64_t previous = s.jitter_source.surface;
        assert(previous && s.jitter_source.buffer == a.jitter_id);
        take(&s, &x, i ? &shm : NULL); apply_buffer(&s, &x);
        scene(&s,&s); assert(!sample && !s.jitter_source.serial);
        take(&s, &x, &a); apply_buffer(&s, &x);
        scene(&s,&s); assert(sample && sample->surface && sample->surface != previous);
        assert(sample->buffer == a.jitter_id && sample->commit_ns == x.jitter_commit_ns);
    }
    s.dmabuf_buf = NULL; scene(&s,&s); assert(!sample && !owner_pid);
    scene(NULL,NULL); assert(!sample && !owner_pid);
}
"""
    harness = harness.replace('TAKE', take).replace('DETACH', detach)
    harness = harness.replace('APPLY', apply).replace('SCENE', scene)
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / 'attachment'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-Wall', '-Werror', '-I', str(src),
                        '-x', 'c', '-', '-o', str(exe)], check=True, input=harness, text=True)
        subprocess.run([exe], check=True)
    print('PASS compositor attachment repeats, replacements, detachments and scene membership, cursor and foreground ownership')


if __name__ == '__main__':
    check(Path(sys.argv[1]))
