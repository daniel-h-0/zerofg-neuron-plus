#pragma once
/* Private app-UID workers. No named sockets, service install or device state changes. */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/prctl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "zero_app_config.h"
#define ZERO_WORK ZERO_ROOT "workers/"

static void *zero_wait(void *arg) {
    pid_t pid = (pid_t)(intptr_t)arg;
    while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {}
    return NULL;
}

/* Run only signed APK programs. Prepare all arguments before fork. */
static int zero_spawn(int height, pid_t *child) {
    Dl_info info;
    char path[1024], ld[1120], adsp[512], fd[24];
    if (child) *child = -1;
    if (height != 0 && height != 720 && height != 1080) { errno = EINVAL; return -1; }
    if (!dladdr((const void*)&zero_spawn, &info) || !info.dli_fname ||
        strlen(info.dli_fname) > sizeof(path)-48 || !strchr(info.dli_fname, '/')) {
        errno = ENOENT;
        return -1;
    }
    strcpy(path, info.dli_fname);
    *strrchr(path, '/') = 0;
    // Neuron+ workers self-load libcdsprpc.so via sphal and search only this
    // package's folder. Qualcomm's closed QNN HTP stub (libzerosr.so) still
    // needs /vendor/lib64 for libcdsprpc.so under execve on Android 13; keep
    // /system/lib64 before /vendor/lib64 so vendor never shadows system libs.
    snprintf(ld,sizeof(ld),height ? "LD_LIBRARY_PATH=%s" : "LD_LIBRARY_PATH=%s:/system/lib64:/vendor/lib64",path);
    snprintf(adsp,sizeof(adsp),"ADSP_LIBRARY_PATH=" ZERO_WORK "%s;/vendor/dsp/cdsp;/vendor/lib/rfsa/adsp;/system/lib/rfsa/adsp",
             height == 720 ? "720" : height ? "1080" : "sr");
    strcat(path, height == 720 ? "/libzero720.so" : height ? "/libzero1080.so" : "/libzerosr.so");
    int s[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET|SOCK_CLOEXEC, 0, s)) return -1;
    if (s[1] < 3 || s[1] > 65535) {
        close(s[0]); close(s[1]); errno = EMFILE;
        return -1;
    }
    snprintf(fd,sizeof(fd),"%d",s[1]);
    const char *env[] = {ld, adsp, "PATH=/system/bin:/vendor/bin", "ANDROID_ROOT=/system",
                        "ANDROID_DATA=/data", "ANDROID_ART_ROOT=/apex/com.android.art",
                        child && !height ? "ZERO_SR_REPORT=1" : NULL, NULL};
    const char *sr[] = {path, "--client-fd", fd, "--dir", ZERO_WORK "sr", "--opt", "3", NULL};
    const char *fg[] = {path, fd, NULL};
    const pid_t parent = getpid();
    pid_t pid = fork();
    if (pid == 0) {
        close(s[0]);
        // A timed-out probe cannot reap its own children. Bind only the
        // diagnostic workers to that process, including the fork/exec gap.
        if (child && (prctl(PR_SET_PDEATHSIG, SIGKILL, 0, 0, 0) || getppid() != parent)) _exit(125);
        // The app path needs a waiter. Do not let a worker enter DSP
        // initialization until that thread exists. The probe waits itself.
        if (!child) {
            char ready;
            ssize_t n;
            do { n = recv(s[1], &ready, 1, 0); } while (n < 0 && errno == EINTR);
            if (n != 1 || ready != '1') _exit(125);
        }
        if (fcntl(s[1],F_SETFD,0) < 0) _exit(125);
        execve(path, (char *const *)(height ? fg : sr), (char *const *)env);
        _exit(127);
    }
    if (pid < 0) {
        int err = errno;
        close(s[0]); close(s[1]); errno = err;
        return -1;
    }
    close(s[1]);
    if (child) *child = pid;
    else {
        pthread_t thread;
        int err = pthread_create(&thread, NULL, zero_wait, (void*)(intptr_t)pid);
        if (err) {
            shutdown(s[0], SHUT_RDWR);
            close(s[0]);
            zero_wait((void*)(intptr_t)pid);
            errno = err;
            return -1;
        }
        pthread_detach(thread);
        ssize_t n;
        do { n = send(s[0], "1", 1, MSG_NOSIGNAL); } while (n < 0 && errno == EINTR);
        if (n != 1) {
            err = n < 0 ? errno : EIO;
            close(s[0]); errno = err;
            return -1;
        }
    }
    return s[0];
}
