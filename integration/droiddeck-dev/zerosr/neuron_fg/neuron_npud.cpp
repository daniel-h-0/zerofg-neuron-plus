/*
 * neuron_npud.cpp — Out-of-process Hexagon v73 ZeroFG Neuron+ session launcher for DroidDeck.
 *
 * Listens on abstract Unix SOCK_SEQPACKET sockets:
 *   @thor_neuron_fg_720   -> spawns unmodified Astra owner720  (1280x720,  VTCM flags=3)
 *   @thor_neuron_fg_1080  -> spawns unmodified Astra owner1080 (1920x1080, VTCM flags=18)
 *
 * Keeps zero Qualcomm/FastRPC libraries inside com.droiddeck.launcher (100% ABI parity),
 * guarantees at most one active VTCM/FastRPC session at a time (reaping stale sessions on
 * reconnect or resolution switch), and never starts or stops the cDSP.
 */
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <string>

static volatile sig_atomic_t g_stop = 0;
static pid_t g_child = -1;
static int g_child_height = 0;

static void logf(const char *fmt, ...) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    gmtime_r(&ts.tv_sec, &tm);
    fprintf(stdout, "[%02d:%02d:%02d.%03ld] neuron_npud: ",
            tm.tm_hour, tm.tm_min, tm.tm_sec, ts.tv_nsec / 1000000L);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stdout, fmt, ap);
    va_end(ap);
    fputc('\n', stdout);
    fflush(stdout);
}

static void on_sig(int) { g_stop = 1; }

// The cDSP's number changes from boot to boot, so find it by its name.
static bool cdsp_is_running(const char *root = "/sys/class/remoteproc") {
    auto line = [root](int i, const char *file, char (&buf)[96]) {
        char path[256];
        snprintf(path, sizeof(path), "%s/remoteproc%d/%s", root, i, file);
        FILE *f = fopen(path, "r");
        if (!f) return false;
        bool ok = fgets(buf, sizeof(buf), f) != nullptr;
        fclose(f);
        return ok;
    };
    char buf[96];
    for (int i = 0; i < 8; i++)
        if (line(i, "name", buf) && strstr(buf, "cdsp"))
            return line(i, "state", buf) && !strncmp(buf, "running", 7);
    return false;
}

static void reap_child(bool force_kill) {
    if (g_child <= 0) return;
    int st = 0;
    pid_t r = waitpid(g_child, &st, WNOHANG);
    if (r == g_child) {
        logf("session pid=%d (%dp) exited (status=%d)", (int)g_child, g_child_height, st);
        g_child = -1;
        g_child_height = 0;
        return;
    }
    if (!force_kill) return;
    logf("retiring previous session pid=%d (%dp) before new connection", (int)g_child, g_child_height);
    kill(g_child, SIGTERM);
    for (int i = 0; i < 40; i++) {
        r = waitpid(g_child, &st, WNOHANG);
        if (r == g_child) { g_child = -1; g_child_height = 0; return; }
        usleep(25000);
    }
    kill(g_child, SIGKILL);
    waitpid(g_child, &st, 0);
    g_child = -1;
    g_child_height = 0;
}

static int make_listener(const char *abs_name) {
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        logf("socket(%s) failed: %s", abs_name, strerror(errno));
        return -1;
    }
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    sa.sun_path[0] = '\0';
    size_t n = strlen(abs_name);
    if (n + 1 >= sizeof(sa.sun_path)) { close(fd); return -1; }
    memcpy(sa.sun_path + 1, abs_name, n);
    socklen_t len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + n);
    if (bind(fd, (struct sockaddr *)&sa, len) != 0) {
        logf("bind(@%s) failed: %s", abs_name, strerror(errno));
        close(fd);
        return -1;
    }
    if (listen(fd, 4) != 0) {
        logf("listen(@%s) failed: %s", abs_name, strerror(errno));
        close(fd);
        return -1;
    }
    return fd;
}

static void spawn_owner(const std::string &dir, int height, int client_fd) {
    reap_child(true);
    if (!cdsp_is_running()) {
        logf("refusing %dp session: cDSP is not running", height);
        close(client_fd);
        return;
    }
    std::string owner_path = dir + "/owner" + std::to_string(height);
    std::string adsp_path = dir + "/" + std::to_string(height) + ";/vendor/dsp/cdsp;/vendor/lib/rfsa/adsp;/system/lib/rfsa/adsp";
    std::string ld_path = dir + ":/system/lib64:/vendor/lib64";
    char fd_str[32];
    snprintf(fd_str, sizeof(fd_str), "%d", client_fd);

    pid_t pid = fork();
    if (pid < 0) {
        logf("fork failed: %s", strerror(errno));
        close(client_fd);
        return;
    }
    if (pid == 0) {
        setenv("ADSP_LIBRARY_PATH", adsp_path.c_str(), 1);
        setenv("LD_LIBRARY_PATH", ld_path.c_str(), 1);
        char *argv[] = {const_cast<char *>(owner_path.c_str()), fd_str, nullptr};
        execv(owner_path.c_str(), argv);
        fprintf(stderr, "execv(%s) failed: %s\n", owner_path.c_str(), strerror(errno));
        _exit(127);
    }
    close(client_fd);
    g_child = pid;
    g_child_height = height;
    logf("started %dp Neuron+ owner pid=%d (bin=%s)", height, (int)pid, owner_path.c_str());
}

int main(int argc, char **argv) {
    std::string dir = "/data/local/tmp/thor_neuron_npud";
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--dir") && i + 1 < argc) dir = argv[++i];
    }

    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);

    if (!cdsp_is_running()) {
        logf("ERROR: cDSP is not running; start via Thor NPU Kit first");
        return 1;
    }

    int fd720 = make_listener("thor_neuron_fg_720");
    int fd1080 = make_listener("thor_neuron_fg_1080");
    if (fd720 < 0 || fd1080 < 0) {
        if (fd720 >= 0) close(fd720);
        if (fd1080 >= 0) close(fd1080);
        return 2;
    }

    logf("listening on @thor_neuron_fg_720 and @thor_neuron_fg_1080 (dir=%s)", dir.c_str());

    struct pollfd pfds[2] = {
        {.fd = fd720, .events = POLLIN, .revents = 0},
        {.fd = fd1080, .events = POLLIN, .revents = 0},
    };
    while (!g_stop) {
        reap_child(false);
        int pr = poll(pfds, 2, 250);
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (pr == 0) continue;
        for (int i = 0; i < 2; i++) {
            if (!(pfds[i].revents & POLLIN)) continue;
            int cfd = accept(pfds[i].fd, nullptr, nullptr);
            if (cfd < 0) continue;
            spawn_owner(dir, i == 0 ? 720 : 1080, cfd);
        }
    }

    reap_child(true);
    close(fd720);
    close(fd1080);
    logf("shutdown complete");
    return 0;
}
