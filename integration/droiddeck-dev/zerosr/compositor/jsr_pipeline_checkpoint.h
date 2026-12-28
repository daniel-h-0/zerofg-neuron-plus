/* Checkpoint the compositor's own shared pipeline cache after a batch of
 * successful builds. Only the renderer calls Vulkan. A single file writer
 * drains the latest complete snapshot, so slow storage cannot block drawing.
 * The store and root remain valid until the renderer joins the writer. */
#ifndef JSR_PIPELINE_CHECKPOINT_H
#define JSR_PIPELINE_CHECKPOINT_H
#include <pthread.h>
#include "jsr_pipeline_cache.h"

struct jsr_pipeline_writer {
    pthread_mutex_t lock;
    pthread_cond_t work;
    pthread_t thread;
    int active, stop;
    struct jsr_pipeline_store *store;
    const char *root;
    void *pending;
    size_t bytes;
};
#define JSR_PIPELINE_WRITER_INIT { .lock = PTHREAD_MUTEX_INITIALIZER, .work = PTHREAD_COND_INITIALIZER }

static void *jsr_pipeline_writer_main(void *user) {
    struct jsr_pipeline_writer *w = user;
    pthread_mutex_lock(&w->lock);
    for (;;) {
        while (!w->pending && !w->stop) pthread_cond_wait(&w->work, &w->lock);
        if (!w->pending) break;
        void *p = w->pending;
        size_t n = w->bytes;
        w->pending = NULL;
        pthread_mutex_unlock(&w->lock);
        /* Only this worker touches store->loaded until join. No Vulkan
         * handles or pending driver calls are needed for the write. */
        jsr_pipeline_write(w->store, w->root, p, n);
        free(p);
        pthread_mutex_lock(&w->lock);
    }
    pthread_mutex_unlock(&w->lock);
    return NULL;
}

/* Only the renderer schedules snapshots and owns the thread lifetime. */
static void jsr_pipeline_checkpoint(struct jsr_pipeline_writer *w, struct jsr_pipeline_store *s,
                                    const char *root, VkDevice dev) {
    if (!s->cache || s->owner != dev) return;
    size_t n;
    void *p = jsr_pipeline_snapshot(s, dev, &n);
    if (!p) return;
    if (!w->active) {
        w->store = s;
        w->root = root;
        w->stop = 0;
        if (pthread_create(&w->thread, NULL, jsr_pipeline_writer_main, w)) {
            free(p);
            return;
        }
        w->active = 1;
    }
    pthread_mutex_lock(&w->lock);
    void *older = w->pending;
    w->pending = p;
    w->bytes = n;
    pthread_cond_signal(&w->work);
    pthread_mutex_unlock(&w->lock);
    free(older);
}

static void jsr_pipeline_finish(struct jsr_pipeline_writer *w) {
    if (!w->active) return;
    pthread_mutex_lock(&w->lock);
    w->stop = 1;
    pthread_cond_signal(&w->work);
    pthread_mutex_unlock(&w->lock);
    pthread_join(w->thread, NULL);
    w->active = 0;
}
#endif
