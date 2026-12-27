// Offscreen measurements only. For one fixed size, fork before Vulkan starts any threads.
// Linux binds PDEATHSIG to the thread which forked the child. If that
// thread were the SR thread, a clean shutdown could kill the worker.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

static int live_fd = -1, live_last = -1, live_import;
#ifdef VKP_KNOT_TIMELINE
static struct zsr_knot_queue live_queue;
#endif
static int live_overlap;
static pid_t live_child;
static char *live_worker;
static int live_indexed, live_cycle, live_launches;
// QNN diagnostics can span several writes to the inherited stderr.
// Publish trace records only after the worker is reaped.
static FILE *live_trace;
static char *live_text;
static size_t live_size;
static uint64_t live_start, live_next;
static struct jsr_img live_scenes[16];
static off_t live_offsets[16];
static int live_count;
static uint64_t live_ns(void);

static int live_dimension(const char **p, int limit) {
    char *end;
    NEED(**p >= '1' && **p <= '9');
    errno = 0;
    long value = strtol(*p, &end, 10);
    NEED(!errno && value <= limit);
    *p = end;
    return (int)value;
}

// Allocate the input ring before timing. The effect still has to manage
// its own resources as the size changes. size= bounds the upload buffer.
static void live_inputs(int w, int h, VkImageUsageFlags usage) {
    const char *p = getenv("ZSIZES");
    if (!p) return;
    for (;;) {
        NEED(live_count < (int)(sizeof(live_scenes)/sizeof(live_scenes[0])));
        int width = live_dimension(&p, w);
        NEED(*p == 'x');
        ++p;
        int height = live_dimension(&p, h);
        if (live_count) {
            const struct jsr_img *last = &live_scenes[live_count-1];
            live_offsets[live_count] = live_offsets[live_count-1] +
                (off_t)4 * last->w * last->h * (live_cycle ? live_cycle : 1);
        }
        NEED(jsr_img_create(&live_scenes[live_count], width, height, FX_FORMAT, usage) == 0);
        ++live_count;
        if (!*p) break;
        NEED(*p == ',');
        ++p;
    }
}

// An indexed run opens one private socket per settled graph. Only the SR
// thread launches workers. Check for overlap without waiting on the path
// being timed. After joining that thread, reap the final child normally.
static void live_reap(int last) {
    if (!live_child) return;
    int status = 0;
    pid_t child;
    do { child = waitpid(live_child, &status, last ? 0 : WNOHANG); } while (child < 0 && errno == EINTR);
    NEED(child == live_child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    live_child = 0;
}

int private_htp(void) {
    if (live_indexed && live_worker) {
        extern char **environ;
        live_reap(0);
        int pair[2];
        NEED(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair));
        posix_spawn_file_actions_t actions;
        NEED(!posix_spawn_file_actions_init(&actions));
        NEED(!posix_spawn_file_actions_adddup2(&actions, pair[1], 3));
        char *args[] = {live_worker, "--client-fd", "3", "--dir", ".", "--opt", "3", NULL};
        int rc = posix_spawn(&live_child, live_worker, &actions, NULL, args, environ);
        posix_spawn_file_actions_destroy(&actions);
        close(pair[1]);
        NEED(!rc && live_child > 0);
        fprintf(live_trace, "serial-open %d %d %d %llu\n", ++live_launches,
                g_npu_buf_iw, g_npu_buf_ih, (live_ns() - live_start) / 1000ull);
        return pair[0];
    }
    int fd = live_fd;
    live_fd = -1;
    return fd;
}
int private_hvx(void) { return -1; }

static int live_number(const char *name, int min, int max, int fallback) {
    const char *s = getenv(name);
    if (!s) return fallback;
    char *tail;
    long n = strtol(s, &tail, 10);
    NEED(*s && !*tail && n >= min && n <= max);
    return (int)n;
}

static void live_open(int loops) {
    live_trace = open_memstream(&live_text, &live_size);
    NEED(live_trace);
    live_rate = live_number("PACE", 1, 1000, 0);
    live_last = live_number("ZLAST", 0, 1000000, -1);
    char *path = live_worker = getenv("ZWORKER");
    live_indexed = live_number("ZINDEX", 0, 1, 0);
    // One clip per geometry. Every clip begins on phase zero. Switching
    // sizes changes which clip we read without restarting its motion.
    live_cycle = live_number("ZCYCLE", 4, 1024, 0);
    if (live_cycle) NEED(live_indexed && live_cycle % 4 == 0);
    // For a registered camera path the GPU can also write every display
    // pixel on the simulated clock. Never time or launch a worker that way.
    if (live_indexed) NEED(getenv("ZSIZES") && (live_rate || (!path && live_cycle)) &&
                           !loops && live_last < 0);
    else NEED(!getenv("ZSIZES") || (!path && !loops));
    live_import = live_number("ZIMPORT", 0, 1, 0);
    NEED(!live_import || path);
    live_overlap = live_number("ZOVERLAP", 0, 1, 0);
    NEED(!live_overlap || path);
#ifndef VKP_KNOT_TIMELINE
    NEED(!live_overlap);
#endif
#ifndef ZSR_KNOT_BUFFER
    NEED(!live_import);
#endif
    NEED(!loops || (!path && !live_rate));
    if (!path || live_indexed) return;
    int pair[2];
    NEED(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair));
    char fd[24];
    snprintf(fd, sizeof(fd), "%d", pair[1]);
    char *args[] = {path, "--client-fd", fd, "--dir", ".", "--opt", "3", NULL};
    pid_t parent = getpid();
    live_child = fork();
    NEED(live_child >= 0);
    if (!live_child) {
        close(pair[0]);
        // Some runtimes print startup notices to stdout at exit.
        if (dup2(STDERR_FILENO, STDOUT_FILENO) < 0 ||
            prctl(PR_SET_PDEATHSIG, SIGKILL, 0, 0, 0) || getppid() != parent ||
            fcntl(pair[1], F_SETFD, 0) < 0) _exit(125);
        execv(path, args);
        _exit(127);
    }
    close(pair[1]);
    live_fd = pair[0];
    live_launches = 1;
}

static uint64_t live_ns(void) {
    struct timespec ts;
    NEED(!clock_gettime(CLOCK_MONOTONIC, &ts));
    return (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

// Never compress the following interval to make up for a missed deadline.
static void live_before(int frame) {
    if (!live_rate) return;
    if (live_next) {
        struct timespec deadline = {live_next / 1000000000, live_next % 1000000000};
        int error;
        do { error = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &deadline, NULL); } while (error == EINTR);
        NEED(!error);
    }
    sim_ns = live_ns();
    if (!live_start) live_start = sim_ns;
    live_next = sim_ns + 1000000000ull / live_rate;
    fprintf(live_trace, "input %d %llu\n", frame, (sim_ns - live_start) / 1000ull);
}

// Timestamp queries bracket the scaler only. These separate CPU times
// include submission, the output copy, fence and clock observation.
static int live_after(int frame) {
    FILE *hz = fopen("/sys/class/kgsl/kgsl-3d0/gpuclk", "r");
    unsigned long clock_hz = 0;
    if (hz) {
        if (fscanf(hz, "%lu", &clock_hz) != 1) clock_hz = 0;
        fclose(hz);
    }
    fprintf(live_trace, "rate %d %lu %llu %llu\n", frame, clock_hz,
            (unsigned long long)g_jsr_frames_locked, (unsigned long long)g_jsr_frames_grid);
    if (live_rate) fprintf(live_trace, "complete %d %llu\n", frame, (live_ns() - live_start) / 1000ull);
    if (live_worker) {
        // Unpaced pixel checks give the graph time to warm up. They
        // cannot tell us the fraction of responses available in time.
        if (!live_rate) usleep(!frame ? 750000 : 16500);
        pthread_mutex_lock(&g_npu_mu);
        fprintf(live_trace, "answer %d %llu %llu %u %llu %llu\n", frame,
                (unsigned long long)g_npu_uploaded, (unsigned long long)g_npu_frames_ok,
                g_npu_last_exec_us, (unsigned long long)g_npu_source,
                (unsigned long long)g_npu_delay.display.source);
        pthread_mutex_unlock(&g_npu_mu);
    }
    return !live_rate && (live_last < 0 || !frame || frame == live_last);
}

static void live_publish(void) {
    NEED(!ferror(live_trace) && fclose(live_trace) == 0);
    fputc('\n', stderr);
    NEED(fwrite(live_text, 1, live_size, stderr) == live_size);
    free(live_text);
}

static void live_close(void) {
    if (!live_worker) { live_publish(); return; }
    jsr_npu_stop();
    if (live_fd >= 0) close(live_fd);
    live_reap(1);
    live_publish();
    fprintf(stderr, "reaped %d status 0\n", live_launches);
#ifdef VKP_KNOT_TIMELINE
    if (live_overlap) {
        fprintf(stderr, "timeline %llu failed %d\n", (unsigned long long)live_queue.issued, g_knot_wait_failed);
        NEED(live_queue.issued && !g_knot_wait_failed && !live_queue.busy);
        vkp_effects_knot_queue(NULL);
        zsr_knot_queue_destroy(g_dev, &live_queue);
    }
#endif
#ifdef ZSR_KNOT_BUFFER
    if (live_import) {
        NEED(g_knot_packet.buffer);
        jsr_knot_buffer_destroy();
    }
#endif
    fprintf(stderr, "worker %llu grid %llu htp %u\n", (unsigned long long)g_npu_frames_ok,
            (unsigned long long)g_jsr_frames_grid, g_npu_last_exec_us);
    NEED(g_npu_frames_ok && g_jsr_frames_grid);
}
