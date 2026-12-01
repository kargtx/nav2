// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Compatibility shims so ARMv7 binaries built with newer GCC/glibc headers
// link only against GLIBC_2.4..2.15 symbols present on BMW EntryNav2 (libc 2.15).
#ifdef __arm__

#include <fcntl.h>
#include <stdarg.h>
#include <stddef.h>
#include <sys/stat.h>
#include <time.h>

extern "C" {

int __xstat(int ver, const char* path, struct stat* st);
int __xstat64(int ver, const char* path, struct stat64* st);
int __fxstat(int ver, int fd, struct stat* st);
int __fxstat64(int ver, int fd, struct stat64* st);
int __lxstat(int ver, const char* path, struct stat* st);

int compat_fcntl_24(int fd, int cmd, long arg);
__asm__(".symver compat_fcntl_24, fcntl@GLIBC_2.4");

int compat_clock_gettime_24(clockid_t clk_id, struct timespec* tp);
__asm__(".symver compat_clock_gettime_24, clock_gettime@GLIBC_2.4");

int __wrap_stat(const char* path, struct stat* st) {
    return __xstat(3, path, st);
}

int __wrap_stat64(const char* path, struct stat64* st) {
    return __xstat64(3, path, st);
}

void __wrap_explicit_bzero(void* s, size_t len) {
    volatile unsigned char* p = static_cast<volatile unsigned char*>(s);
    while (len--) *p++ = 0;
}

int __wrap_fstat(int fd, struct stat* st) {
    return __fxstat(3, fd, st);
}

int __wrap_fstat64(int fd, struct stat64* st) {
    return __fxstat64(3, fd, st);
}

int __wrap_lstat(const char* path, struct stat* st) {
    return __lxstat(3, path, st);
}

int __wrap_fcntl(int fd, int cmd, ...) {
    va_list ap;
    va_start(ap, cmd);
    long arg = va_arg(ap, long);
    va_end(ap);
    return compat_fcntl_24(fd, cmd, arg);
}

int __wrap_clock_gettime(clockid_t clk_id, struct timespec* tp) {
    return compat_clock_gettime_24(clk_id, tp);
}

}  // extern "C"

#endif
