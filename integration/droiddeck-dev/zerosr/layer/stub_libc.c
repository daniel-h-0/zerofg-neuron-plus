/* Minimal stub for linking the aarch64 glibc Vulkan layer without a sysroot (never shipped). */
#include <stddef.h>
void *malloc(size_t n) { (void)n; return 0; }
void *calloc(size_t a, size_t b) { (void)a; (void)b; return 0; }
void *realloc(void *p, size_t n) { (void)p; (void)n; return 0; }
void free(void *p) { (void)p; }
char *getenv(const char *k) { (void)k; return 0; }
void *memcpy(void *d, const void *s, size_t n) { (void)s; (void)n; return d; }
void *memset(void *d, int c, size_t n) { (void)c; (void)n; return d; }
size_t strlen(const char *s) { (void)s; return 0; }
int strcmp(const char *a, const char *b) { (void)a; (void)b; return 0; }
int strncmp(const char *a, const char *b, size_t n) { (void)a; (void)b; (void)n; return 0; }
int vsnprintf(char *b, size_t n, const char *f, void *ap) { (void)b; (void)n; (void)f; (void)ap; return 0; }
int open(const char *p, int fl, ...) { (void)p; (void)fl; return -1; }
long read(int fd, void *b, size_t n) { (void)fd; (void)b; (void)n; return -1; }
long write(int fd, const void *b, size_t n) { (void)fd; (void)b; (void)n; return -1; }
long pwrite(int fd, const void *b, size_t n, long off) { (void)fd; (void)b; (void)n; (void)off; return -1; }
int flock(int fd, int op) { (void)fd; (void)op; return -1; }
int close(int fd) { (void)fd; return 0; }
int clock_gettime(int id, void *ts) { (void)id; (void)ts; return 0; }
int getpid(void) { return 0; }
long pread(int fd, void *b, size_t n, long off) { (void)fd; (void)b; (void)n; (void)off; return -1; }
int nanosleep(const void *t, void *r) { (void)t; (void)r; return 0; }
int rename(const char *a, const char *b) { (void)a; (void)b; return -1; }
int unlink(const char *p) { (void)p; return -1; }
