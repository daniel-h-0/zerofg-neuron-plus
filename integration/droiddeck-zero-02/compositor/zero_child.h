#pragma once
/* Private app-UID workers. No named sockets, service install or device state changes. */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#define ZERO_ROOT "/data/user/0/com.droiddeck.launcher.zero/files/jitter-trial/"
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
    if (!dladdr((const void*)&zero_spawn, &info) || !info.dli_fname ||
        strlen(info.dli_fname) > sizeof(path)-48 || !strchr(info.dli_fname, '/')) return -1;
    strcpy(path, info.dli_fname);
    *strrchr(path, '/') = 0;
    snprintf(ld,sizeof(ld),"LD_LIBRARY_PATH=%s:/vendor/lib64:/system/lib64",path);
    snprintf(adsp,sizeof(adsp),"ADSP_LIBRARY_PATH=" ZERO_WORK "%s;/vendor/dsp/cdsp;/vendor/lib/rfsa/adsp;/system/lib/rfsa/adsp",
             height == 720 ? "720" : height ? "1080" : "sr");
    strcat(path, height == 720 ? "/libzero720.so" : height ? "/libzero1080.so" : "/libzerosr.so");
    int s[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET|SOCK_CLOEXEC, 0, s)) return -1;
    snprintf(fd,sizeof(fd),"%d",s[1]);
    const char *env[] = {ld, adsp, "PATH=/system/bin:/vendor/bin", "ANDROID_ROOT=/system",
                        "ANDROID_DATA=/data", "ANDROID_ART_ROOT=/apex/com.android.art", NULL};
    const char *sr[] = {path, "--client-fd", fd, "--dir", ZERO_WORK "sr", "--opt", "3", NULL};
    const char *fg[] = {path, fd, NULL};
    pid_t pid = fork();
    if (pid == 0) {
        close(s[0]);
        if (fcntl(s[1],F_SETFD,0) < 0) _exit(125);
        execve(path, (char *const *)(height ? fg : sr), (char *const *)env);
        _exit(127);
    }
    close(s[1]);
    if (pid < 0) { close(s[0]); return -1; }
    if (child) *child = pid;
    else {
        pthread_t thread;
        if (pthread_create(&thread, NULL, zero_wait, (void*)(intptr_t)pid)) {
            close(s[0]);
            zero_wait((void*)(intptr_t)pid);
            return -1;
        }
        pthread_detach(thread);
    }
    return s[0];
}
#ifndef ZERO_CHECK
/* Tiny records at about 2 Hz. Compositor activity, never a scanout estimate. */
static void zero_report(const char *name, const char *msg) {
    char path[256], temp[260];
    snprintf(path, sizeof(path), ZERO_ROOT "%s", name);
    snprintf(temp, sizeof(temp), "%s.tmp", path);
    int fd = open(temp, O_CREAT|O_TRUNC|O_WRONLY|O_CLOEXEC|O_NOFOLLOW, 0600);
    if (fd < 0) return;
    int ok = write(fd, msg, strlen(msg)) == (ssize_t)strlen(msg);
    close(fd);
    if (ok) rename(temp, path);
}
#endif
