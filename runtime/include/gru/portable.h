// The few POSIX calls the runtime uses that Windows' C library does not have.
#pragma once
#include <fcntl.h>
#ifndef O_BINARY
#define O_BINARY 0   // only Windows distinguishes text and binary files
#endif
#ifdef _WIN32
#include <io.h>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <sys/types.h>

namespace gru_portable {
inline long long pread(int fd, void* buf, size_t n, long long off) {   // the runtime drives the host from one thread, so seek-read-restore is safe
    long long cur = _lseeki64(fd, 0, SEEK_CUR); if (_lseeki64(fd, off, SEEK_SET) < 0) return -1;
    int r = _read(fd, buf, unsigned(n)); _lseeki64(fd, cur, SEEK_SET); return r; }
inline long long pwrite(int fd, const void* buf, size_t n, long long off) {
    long long cur = _lseeki64(fd, 0, SEEK_CUR); if (_lseeki64(fd, off, SEEK_SET) < 0) return -1;
    int r = _write(fd, buf, unsigned(n)); _lseeki64(fd, cur, SEEK_SET); return r; }
inline void srand48(long s) { std::srand(unsigned(s)); }
inline long lrand48() { return (long(std::rand()) << 16 ^ std::rand()) & 0x7fffffff; }
inline tm* gmtime_r(const time_t* t, tm* out) { return gmtime_s(out, t) ? nullptr : out; }
inline tm* localtime_r(const time_t* t, tm* out) { return localtime_s(out, t) ? nullptr : out; }
}  // namespace gru_portable
#define fsync(fd) _commit(fd)
#define timegm(t) _mkgmtime(t)
#define pread(...) gru_portable::pread(__VA_ARGS__)
#define pwrite(...) gru_portable::pwrite(__VA_ARGS__)
#define srand48(...) gru_portable::srand48(__VA_ARGS__)
#define lrand48(...) gru_portable::lrand48(__VA_ARGS__)
#define gmtime_r(...) gru_portable::gmtime_r(__VA_ARGS__)
#define localtime_r(...) gru_portable::localtime_r(__VA_ARGS__)
#endif
