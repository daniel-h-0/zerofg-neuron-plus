// Run from a disposable directory containing the executable under each
// worker name. Each test worker echoes its pid through the private socket.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {
void check(bool ok, const char *why) { if (!ok) throw std::runtime_error(why); }
#include "../../suite/private_child.hpp"

bool refuse_waiter;
int witness[2];
int create_waiter(pthread_t *thread, const pthread_attr_t *attrs, void *(*entry)(void *), void *arg) {
    if (refuse_waiter) return EAGAIN;
    return pthread_create(thread, attrs, entry, arg);
}
int observe_exec(const char *path, char *const *args, char *const *env) {
    if (refuse_waiter) {
        ssize_t n = write(witness[1], "!", 1);
        _exit(n == 1 ? 100 : 101);
    }
    return execve(path, args, env);
}
#define ZERO_CHECK
#define pthread_create create_waiter
#define execve observe_exec
#include "../../app/zero_child.h"
#undef execve
#undef pthread_create

int worker(int argc, char **argv) {
    const bool sr = argc > 2;
    const bool app = strstr(argv[0], "libzero") != nullptr;
    const bool small = strstr(argv[0], "720") != nullptr;
    assert(argc == (sr ? (app ? 7 : 5) : 2));
    if (sr) {
        assert(!strcmp(argv[1], "--client-fd") && !strcmp(argv[3], "--dir"));
        if (app) assert(!strcmp(argv[4], ZERO_WORK "sr") &&
                        !strcmp(argv[5], "--opt") && !strcmp(argv[6], "3"));
    }
    const int fd = atoi(argv[sr ? 2 : 1]);
    assert(fd >= 3 && fcntl(fd, F_GETFD) == 0);
    assert(bool(getenv("ZERO_TEST_INHERIT")) == !app);
    const char *ld = getenv("LD_LIBRARY_PATH");
    const char *dsp = getenv("ADSP_LIBRARY_PATH");
    char dir[4096];
    assert(getcwd(dir, sizeof(dir)));
    assert(ld && dsp);
    // The app's Neuron+ workers search only their own folder. The QNN worker
    // and the standalone launcher add the system's, then the vendor's.
    const std::string paths(ld);
    const auto colon = paths.find(':');
    if (app && !sr) assert(colon == std::string::npos);
    else assert(colon != std::string::npos && paths.substr(colon) == ":/system/lib64:/vendor/lib64");
    char first[4096];
    assert(realpath(paths.substr(0, colon).c_str(), first) && !strcmp(first, dir));
    const char *suffix = app ? (sr ? ZERO_WORK "sr;" : small ? ZERO_WORK "720;" : ZERO_WORK "1080;")
                             : (sr ? ";/vendor/dsp/cdsp;" :
                               small ? "/720;/vendor/dsp/cdsp;" : "/1080;/vendor/dsp/cdsp;");
    assert(strstr(dsp, suffix));
    char request = 0;
    assert(recv(fd, &request, 1, 0) == 1 && (request == '?' || request == '!' || request == 'S' || request == 'F'));
    if (!app) {
        const unsigned deadline = request == '!' ? 171 : 50;
        const unsigned left = alarm(0);
        assert(left <= deadline && left + 10 >= deadline);
    } else assert(!alarm(0));
    assert(bool(getenv("ZERO_SR_REPORT")) == (request == 'S'));
    int death=-1;
    assert(!prctl(PR_GET_PDEATHSIG, &death));
    assert(death==((request=='?' || request=='!') ? 0 : SIGKILL));
    const pid_t id = getpid();
    assert(send(fd, &id, sizeof(id), MSG_NOSIGNAL) == sizeof(id));
    close(fd);
    return 0;
}

pid_t query(int fd, char request = '?') {
    assert(fd >= 0 && fcntl(fd, F_GETFD) == FD_CLOEXEC);
    assert(send(fd, &request, 1, MSG_NOSIGNAL) == 1);
    pid_t pid = 0;
    assert(recv(fd, &pid, sizeof(pid), 0) == sizeof(pid) && pid > 0);
    close(fd);
    return pid;
}
}

int main(int argc, char **argv) {
    if (argc > 1) return worker(argc, argv);
    char dir[4096];
    assert(getcwd(dir, sizeof(dir)));
    assert(!setenv("ZERO_TEST_INHERIT", "yes", 1));
    assert(!setenv("LD_LIBRARY_PATH", "original", 1) && !setenv("ADSP_LIBRARY_PATH", "original", 1));
    for (int height : {0, 720, 1080}) {
        const bool sr = height == 0;
        Child child;
        int fd = child.start(dir, sr ? "zsr_npud" : "owner"+std::to_string(height), sr, sr ? 1080 : height);
        assert(query(fd) == child.pid && child.finish() && child.finish());
        fd = child.start(dir, sr ? "zsr_npud" : "owner"+std::to_string(height),
                         sr, sr ? 1080 : height, 4840*3);
        assert(query(fd,'!') == child.pid && child.finish());
        fd = child.start(dir, "missing-worker", sr);
        close(fd);
        assert(!child.finish());
    }
    Child invalid;
    try { invalid.start(dir, "owner720", false, 720, 18001); assert(false); }
    catch (const std::runtime_error&) { assert(invalid.pid < 0); }
    try { invalid.start(dir, "owner720", false, 721); assert(false); }
    catch (const std::runtime_error&) { assert(invalid.pid < 0); }
    assert(!strcmp(getenv("LD_LIBRARY_PATH"), "original") && !strcmp(getenv("ADSP_LIBRARY_PATH"), "original"));

    // A failed waiter must never start a DSP program or consume another
    // worker's exit status. This check has no timing dependency.
    assert(!pipe2(witness, O_NONBLOCK | O_CLOEXEC));
    refuse_waiter = true;
    assert(zero_spawn(1080, nullptr) == -1 && errno == EAGAIN);
    char byte;
    assert(read(witness[0], &byte, 1) == -1 && errno == EAGAIN);
    close(witness[0]);
    close(witness[1]);
    refuse_waiter = false;
    assert(zero_spawn(480, nullptr) == -1 && errno == EINVAL);

    for (int height : {0, 720, 1080}) {
        pid_t pid = -1;
        const int fd = zero_spawn(height, &pid);
        assert(pid > 0 && query(fd, height ? 'F' : 'S') == pid);
        int status;
        assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && !WEXITSTATUS(status));
        pid = query(zero_spawn(height, nullptr));
        for (int i = 0; i < 200 && kill(pid, 0) == 0; ++i) usleep(10000);
        assert(kill(pid, 0) == -1 && errno == ESRCH);
    }
    assert(waitpid(-1, nullptr, WNOHANG) == -1 && errno == ECHILD);
    assert(!strcmp(getenv("LD_LIBRARY_PATH"), "original"));
    assert(!strcmp(getenv("ADSP_LIBRARY_PATH"), "original"));
}
