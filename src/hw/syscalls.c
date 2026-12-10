/*
 * Minimal newlib system calls. The firmware does no file I/O; these exist
 * only because newlib's reentrancy layer references them (the linker drops
 * them again with --gc-sections). The heap (_sbrk) comes from nosys.specs.
 */
#include <errno.h>

int _close(int fd) { (void)fd; errno = ENOSYS; return -1; }
int _lseek(int fd, int offset, int whence) { (void)fd; (void)offset; (void)whence; errno = ENOSYS; return -1; }
int _read(int fd, char* buf, int len) { (void)fd; (void)buf; (void)len; errno = ENOSYS; return -1; }
int _write(int fd, const char* buf, int len) { (void)fd; (void)buf; (void)len; errno = ENOSYS; return -1; }
