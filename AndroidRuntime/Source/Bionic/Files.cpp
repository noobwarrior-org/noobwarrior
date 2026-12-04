/*
 * Copyright (C) 2026 Hattozo
 *
 * This file is part of noobWarrior.
 *
 * noobWarrior is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 3 of the License, or (at your option) any later version.
 *
 * noobWarrior is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with noobWarrior; if not, see
 * <https://www.gnu.org/licenses/>.
 */
// === noobWarrior ===
// File: Files.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: bionic file descriptors, directories, memory mapping and the
//              raw syscall/fcntl/ioctl/prctl entry points.
#include "Bionic.h"
#include "Fd.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <direct.h>
#include <filesystem>
#include <fcntl.h>
#include <io.h>
#include <atomic>
#include <deque>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <sys/stat.h>

extern "C" SYSV void bionic_arc4random_buf(void *, size_t);
extern "C" SYSV int bionic_clock_gettime(int, void *);

using namespace NoobWarrior::Android;

namespace {

std::wstring sRoot;
constexpr const char *kFilesDir = "/data/user/0/com.roblox.client/files";
std::mutex sMapMutex;
std::map<uintptr_t, size_t> sReservations;
std::map<uintptr_t, void *> sFileViews;

struct FutexWaiter {
    volatile int32_t *addr;
    uint32_t bitset;
    bool woken = false;
    CONDITION_VARIABLE cv = CONDITION_VARIABLE_INIT;
    FutexWaiter *next = nullptr;
};

struct FutexBucket {
    SRWLOCK lock = SRWLOCK_INIT;
    FutexWaiter *head = nullptr;
};

FutexBucket sFutexBuckets[256];

FutexBucket &BucketFor(volatile int32_t *addr) {
    uintptr_t a = (uintptr_t)addr;
    return sFutexBuckets[((a >> 2) ^ (a >> 10)) & 255];
}

void Unlink(FutexBucket &b, FutexWaiter *w) {
    for (FutexWaiter **p = &b.head; *p; p = &(*p)->next)
        if (*p == w) {
            *p = w->next;
            return;
        }
}

long long SteadyMicros() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

int FutexWait(volatile int32_t *addr, int32_t val, uint32_t bitset, long long deadlineUs) {
    FutexBucket &b = BucketFor(addr);
    AcquireSRWLockExclusive(&b.lock);
    if (*addr != val) {
        ReleaseSRWLockExclusive(&b.lock);
        return 11;
    }
    FutexWaiter w{addr, bitset};
    w.next = b.head;
    b.head = &w;
    int result = 0;
    while (!w.woken) {
        DWORD ms = INFINITE;
        if (deadlineUs >= 0) {
            const long long now = SteadyMicros();
            if (now >= deadlineUs) {
                result = 110;
                break;
            }
            ms = (DWORD)std::min<long long>((deadlineUs - now + 999) / 1000, 0xfffffffe);
        }
        SleepConditionVariableSRW(&w.cv, &b.lock, ms, 0);
    }
    if (!w.woken)
        Unlink(b, &w);
    else
        result = 0;
    ReleaseSRWLockExclusive(&b.lock);
    return result;
}

int FutexWake(volatile int32_t *addr, int count, uint32_t bitset) {
    FutexBucket &b = BucketFor(addr);
    int woken = 0;
    AcquireSRWLockExclusive(&b.lock);
    for (FutexWaiter **p = &b.head; *p && woken < count;) {
        FutexWaiter *w = *p;
        if (w->addr == addr && (w->bitset & bitset)) {
            *p = w->next;
            w->woken = true;
            WakeConditionVariable(&w->cv);
            woken++;
        } else
            p = &w->next;
    }
    ReleaseSRWLockExclusive(&b.lock);
    return woken;
}

void *MapSharedFile(int fd, size_t len, int prot, long long off) {
    HANDLE file = (HANDLE)_get_osfhandle(fd);
    if (file == INVALID_HANDLE_VALUE)
        return nullptr;
    const bool writable = prot & 2;
    const unsigned long long end = (unsigned long long)off + len;
    HANDLE mapping = CreateFileMappingW(file, nullptr, writable ? PAGE_READWRITE : PAGE_READONLY, (DWORD)(end >> 32),
                                        (DWORD)end, nullptr);
    if (!mapping)
        return nullptr;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const unsigned long long aligned = (unsigned long long)off & ~((unsigned long long)si.dwAllocationGranularity - 1);
    const size_t delta = (size_t)(off - aligned);
    void *view = MapViewOfFile(mapping, writable ? FILE_MAP_WRITE : FILE_MAP_READ, (DWORD)(aligned >> 32), (DWORD)aligned,
                               len + delta);
    CloseHandle(mapping);
    if (!view)
        return nullptr;
    void *result = (char *)view + delta;
    sFileViews[(uintptr_t)result] = view;
    return result;
}

constexpr int L_O_WRONLY = 01, L_O_RDWR = 02, L_O_CREAT = 0100, L_O_EXCL = 0200, L_O_TRUNC = 01000,
              L_O_APPEND = 02000, L_O_DIRECTORY = 0200000;

int LinuxErrnoFromCrt(int e) {
    switch (e) {
    case ENOENT: return 2;
    case EACCES: return 13;
    case EEXIST: return 17;
    case ENOTDIR: return 20;
    case EISDIR: return 21;
    case EINVAL: return 22;
    case EMFILE: return 24;
    case ENOSPC: return 28;
    case EBADF: return 9;
    case ENOTEMPTY: return 39;
    default: return 5;
    }
}

std::wstring Widen(const std::string &s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n ? n - 1 : 0, L'\0');
    if (n > 1)
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

std::string Narrow(const std::wstring &w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n ? n - 1 : 0, '\0');
    if (n > 1)
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring HostPathW(const char *path) { return Widen(MapAndroidPath(path)); }

DWORD ProtToWin(int prot) {
    bool r = prot & 1, w = prot & 2, x = prot & 4;
    if (x) return w ? PAGE_EXECUTE_READWRITE : r ? PAGE_EXECUTE_READ : PAGE_EXECUTE;
    if (w) return PAGE_READWRITE;
    if (r) return PAGE_READONLY;
    return PAGE_NOACCESS;
}

struct BionicStat {
    unsigned long long st_dev, st_ino, st_nlink;
    unsigned st_mode, st_uid, st_gid, pad0;
    unsigned long long st_rdev;
    long long st_size, st_blksize, st_blocks;
    long long st_atime_, st_atime_nsec, st_mtime_, st_mtime_nsec, st_ctime_, st_ctime_nsec;
    long long reserved[3];
};

void FillStat(const struct _stat64 &h, BionicStat *s) {
    memset(s, 0, sizeof(*s));
    s->st_mode = (h.st_mode & _S_IFDIR) ? 0040000 | 0755 : 0100000 | 0644;
    s->st_nlink = 1;
    s->st_uid = s->st_gid = 10123;
    s->st_size = h.st_size;
    s->st_blksize = 4096;
    s->st_blocks = (h.st_size + 511) / 512;
    s->st_atime_ = h.st_atime;
    s->st_mtime_ = h.st_mtime;
    s->st_ctime_ = h.st_ctime;
}

struct BionicDirent {
    unsigned long long d_ino;
    long long d_off;
    unsigned short d_reclen;
    unsigned char d_type;
    char d_name[256];
};


std::string CpuInfo() {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    std::string s;
    for (DWORD i = 0; i < si.dwNumberOfProcessors; i++)
        s += "processor\t: " + std::to_string(i) +
             "\nvendor_id\t: GenuineIntel\nmodel name\t: noobWarrior x86_64\nflags\t\t: fpu sse sse2 ssse3 "
             "sse4_1 sse4_2 popcnt avx avx2\n\n";
    return s;
}

std::string MemInfo() {
    MEMORYSTATUSEX ms{sizeof(ms)};
    GlobalMemoryStatusEx(&ms);
    return "MemTotal:       " + std::to_string(ms.ullTotalPhys / 1024) + " kB\nMemFree:        " +
           std::to_string(ms.ullAvailPhys / 1024) + " kB\nMemAvailable:   " + std::to_string(ms.ullAvailPhys / 1024) +
           " kB\n";
}

std::string ProcSelfStat() {
    FILETIME created, exited, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    auto ticks = [](const FILETIME &t) { return ((uint64_t)t.dwHighDateTime << 32 | t.dwLowDateTime) / 100000; };
    std::string s = std::to_string(GetCurrentProcessId()) + " (com.roblox.client) R 1 0 0 0 -1 0 0 0 0 0 " +
                    std::to_string(ticks(user)) + " " + std::to_string(ticks(kernel)) + " 0 0 20 0 " +
                    std::to_string(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)) + " 0 0";
    for (int i = 0; i < 30; i++)
        s += " 0";
    return s + "\n";
}

int OpenVirtual(const char *path) {
    if (!path)
        return -2;
    VirtualFile vf;
    vf.syntheticPath = path;
    if (!strcmp(path, "/dev/urandom") || !strcmp(path, "/dev/random"))
        vf.random = true;
    else if (!strcmp(path, "/proc/sys/vm/overcommit_memory"))
        vf.data = "0\n";
    else if (!strcmp(path, "/proc/cpuinfo"))
        vf.data = CpuInfo();
    else if (!strcmp(path, "/proc/meminfo"))
        vf.data = MemInfo();
    else if (!strcmp(path, "/proc/self/statm") || !strcmp(path, "/proc/self/status") || !strcmp(path, "/proc/self/stat"))
        SyntheticFileContents(path, &vf.data);
    else if (!strncmp(path, "/proc/", 6) || !strncmp(path, "/sys/", 5) || !strncmp(path, "/dev/", 5)) {
        static std::mutex mutex;
        static std::set<std::string> logged;
        std::lock_guard lock(mutex);
        if (logged.insert(path).second)
            Log("[open] no synthetic file for %s", path);
        return -1;
    } else
        return -2;
    return AddVirtual(std::move(vf));
}

struct DirStream {
    HANDLE find;
    WIN32_FIND_DATAW data;
    bool first;
    BionicDirent entry;
};

}

namespace NoobWarrior::Android {

bool SyntheticFileContents(const char *path, std::string *out) {
    if (!path)
        return false;
    if (!strcmp(path, "/proc/sys/vm/overcommit_memory")) *out = "0\n";
    else if (!strcmp(path, "/proc/cpuinfo")) *out = CpuInfo();
    else if (!strcmp(path, "/proc/meminfo")) *out = MemInfo();
    else if (!strcmp(path, "/proc/self/statm")) *out = "100000 50000 10000 1000 0 40000 0\n";
    else if (!strcmp(path, "/proc/self/status")) *out = "Name:\tcom.roblox.client\nVmRSS:\t200000 kB\nVmSize:\t4000000 kB\nThreads:\t100\n";
    else if (!strcmp(path, "/proc/self/stat")) *out = ProcSelfStat();
    else return false;
    return true;
}

void SetFilesystemRoot(const std::wstring &root) {
    sRoot = root;
    DWORD mhz = 0, size = sizeof(mhz);
    RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"~MHz", RRF_RT_REG_DWORD,
                 nullptr, &mhz, &size);
    const std::string khz = std::to_string((mhz ? mhz : 3000) * 1000ull) + "\n";
    const DWORD cpus = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    auto write = [&](const std::wstring &relative, const std::string &contents) {
        std::filesystem::path p = std::filesystem::path(root) / relative;
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
        if (FILE *f = _wfopen(p.c_str(), L"wb")) {
            fwrite(contents.data(), 1, contents.size(), f);
            fclose(f);
        }
    };
    const std::string range = "0-" + std::to_string(cpus ? cpus - 1 : 0) + "\n";
    write(L"sys/devices/system/cpu/possible", range);
    write(L"sys/devices/system/cpu/present", range);
    write(L"sys/devices/system/cpu/online", range);
    for (DWORD i = 0; i < cpus; i++) {
        const std::wstring dir = L"sys/devices/system/cpu/cpu" + std::to_wstring(i) + L"/cpufreq/";
        for (const wchar_t *name : {L"scaling_cur_freq", L"scaling_max_freq", L"cpuinfo_max_freq", L"cpuinfo_cur_freq"})
            write(dir + name, khz);
        for (const wchar_t *name : {L"scaling_min_freq", L"cpuinfo_min_freq"})
            write(dir + name, "800000\n");
    }
    write(L"proc/self/oom_score", "0\n");
    write(L"proc/self/oom_score_adj", "0\n");
}


std::string MapAndroidPath(const char *path) {
    if (!path)
        return {};
    std::string p = path;
    if (p.empty())
        return p;
    if (p[0] != '/') {
        if (p.rfind("./", 0) == 0)
            p = p.substr(2);
        p = std::string(kFilesDir) + "/" + p;
    }
    std::string out = Narrow(sRoot);
    for (char c : p)
        out += c == '/' ? '\\' : c;
    if (out.size() >= 240 && out.size() > 2 && out[1] == ':' && out.find("..") == std::string::npos) {
        for (char &c : out)
            if (c == '/')
                c = '\\';
        out = "\\\\?\\" + out;
    }
    return out;
}

}

BIONIC_FN(int, open_impl, const char *path, int flags, SysvVaList *ap) {
    int mode = (flags & L_O_CREAT) ? (int)ap->NextGp() : 0;
    if (int vfd = OpenVirtual(path); vfd != -2) {
        if (vfd < 0)
            SetErrno(2);
        return vfd;
    }
    std::wstring host = HostPathW(path);
    if (flags & L_O_DIRECTORY) {
        DWORD attr = GetFileAttributesW(host.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            SetErrno(attr == INVALID_FILE_ATTRIBUTES ? 2 : 20);
            return -1;
        }
        Log("[open] directory fd for %s unsupported", path);
        SetErrno(2);
        return -1;
    }
    int hostFlags = _O_BINARY | _O_NOINHERIT;
    hostFlags |= (flags & 3) == L_O_RDWR ? _O_RDWR : (flags & 3) == L_O_WRONLY ? _O_WRONLY : _O_RDONLY;
    if (flags & L_O_CREAT) hostFlags |= _O_CREAT;
    if (flags & L_O_EXCL) hostFlags |= _O_EXCL;
    if (flags & L_O_TRUNC) hostFlags |= _O_TRUNC;
    if (flags & L_O_APPEND) hostFlags |= _O_APPEND;
    int fd = _wopen(host.c_str(), hostFlags, (mode & 0200) ? _S_IREAD | _S_IWRITE : _S_IREAD);
    if (fd < 0) {
        SetErrno(LinuxErrnoFromCrt(errno));
        Log("[open] %s failed (errno %d)", path, *ErrnoLocation());
    }
    return fd;
}

BIONIC_FN(int, openat_impl, int dirfd, const char *path, int flags, SysvVaList *ap) {
    if (path && path[0] != '/' && dirfd != -100)
        Log("[openat] relative to fd %d unsupported: %s", dirfd, path);
    return bionic_open_impl(path, flags, ap);
}

BIONIC_FN(int, __open_2, const char *path, int flags) {
    SysvVaList none{48, 176, nullptr, nullptr};
    return bionic_open_impl(path, flags & ~L_O_CREAT, &none);
}

BIONIC_FN(int, close, int fd) {
    if (CloseVirtual(fd))
        return 0;
    return fd > 2 ? _close(fd) : 0;
}
BIONIC_FN(long long, read, int fd, void *buf, size_t n) {
    long long r;
    if (ReadVirtual(fd, buf, n, &r))
        return r;
    int c = _read(fd, buf, (unsigned)n);
    if (c < 0) SetErrno(9);
    return c;
}
BIONIC_FN(long long, __read_chk, int fd, void *buf, size_t n, size_t) { return bionic_read(fd, buf, n); }
BIONIC_FN(long long, write, int fd, const void *buf, size_t n) {
    long long r;
    if (WriteVirtual(fd, buf, n, &r))
        return r;
    if (fd == 1 || fd == 2) {
        fwrite(buf, 1, n, stderr);
        fflush(stderr);
        return (long long)n;
    }
    int c = _write(fd, buf, (unsigned)n);
    if (c < 0) SetErrno(9);
    return c;
}
BIONIC_FN(long long, __write_chk, int fd, const void *buf, size_t n, size_t) { return bionic_write(fd, buf, n); }
struct BionicIovec { void *base; size_t len; };
BIONIC_FN(long long, writev, int fd, const BionicIovec *iov, int cnt) {
    long long total = 0;
    for (int i = 0; i < cnt; i++) {
        long long r = bionic_write(fd, iov[i].base, iov[i].len);
        if (r < 0) return total ? total : r;
        total += r;
    }
    return total;
}
BIONIC_FN(long long, lseek, int fd, long long off, int whence) { return _lseeki64(fd, off, whence); }
BIONIC_FN(long long, pread64, int fd, void *buf, size_t n, long long off) {
    long long vr;
    if (PreadVirtual(fd, buf, n, off, &vr))
        return vr;
    long long cur = _lseeki64(fd, 0, SEEK_CUR);
    _lseeki64(fd, off, SEEK_SET);
    int r = _read(fd, buf, (unsigned)n);
    _lseeki64(fd, cur, SEEK_SET);
    return r;
}
BIONIC_ALIAS(pread, bionic_pread64);
BIONIC_FN(long long, __pread_chk, int fd, void *buf, size_t n, long long off, size_t) { return bionic_pread64(fd, buf, n, off); }
BIONIC_FN(long long, pwrite, int fd, const void *buf, size_t n, long long off) {
    long long cur = _lseeki64(fd, 0, SEEK_CUR);
    _lseeki64(fd, off, SEEK_SET);
    int r = _write(fd, buf, (unsigned)n);
    _lseeki64(fd, cur, SEEK_SET);
    return r;
}
BIONIC_FN(int, fsync, int fd) { return _commit(fd); }
BIONIC_FN(int, ftruncate, int fd, long long len) { return _chsize_s(fd, len) == 0 ? 0 : -1; }
BIONIC_FN(int, posix_fallocate, int fd, long long off, long long len) { return 0; }
BIONIC_FN(int, fchmod, int, unsigned) { return 0; }
BIONIC_FN(int, fchown, int, unsigned, unsigned) { return 0; }

BIONIC_FN(int, fstat, int fd, BionicStat *s) {
    struct _stat64 h;
    if (_fstat64(fd, &h) != 0) {
        SetErrno(9);
        return -1;
    }
    FillStat(h, s);
    return 0;
}
BIONIC_FN(int, stat, const char *path, BionicStat *s) {
    struct _stat64 h;
    if (_wstat64(HostPathW(path).c_str(), &h) != 0) {
        SetErrno(2);
        return -1;
    }
    FillStat(h, s);
    return 0;
}
BIONIC_ALIAS(lstat, bionic_stat);
BIONIC_FN(int, access, const char *path, int mode) {
    DWORD attr = GetFileAttributesW(HostPathW(path).c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) {
        SetErrno(2);
        return -1;
    }
    return 0;
}
BIONIC_FN(int, mkdir, const char *path, unsigned) {
    if (CreateDirectoryW(HostPathW(path).c_str(), nullptr))
        return 0;
    SetErrno(GetLastError() == ERROR_ALREADY_EXISTS ? 17 : 2);
    return -1;
}
BIONIC_FN(int, rmdir, const char *path) { return RemoveDirectoryW(HostPathW(path).c_str()) ? 0 : (SetErrno(2), -1); }
BIONIC_FN(int, unlink, const char *path) { return DeleteFileW(HostPathW(path).c_str()) ? 0 : (SetErrno(2), -1); }
BIONIC_FN(int, rename, const char *a, const char *b) {
    if (MoveFileExW(HostPathW(a).c_str(), HostPathW(b).c_str(), MOVEFILE_REPLACE_EXISTING))
        return 0;
    const DWORD error = GetLastError();
    Log("[rename] %s -> %s failed (Windows error %lu)", a ? a : "", b ? b : "", error);
    SetErrno(error == ERROR_ACCESS_DENIED || error == ERROR_SHARING_VIOLATION ? 13 : 2);
    return -1;
}
BIONIC_FN(char *, getcwd, char *buf, size_t n) {
    const char *cwd = kFilesDir;
    if (!buf) buf = (char *)bionic_malloc(n = strlen(cwd) + 1);
    if (strlen(cwd) + 1 > n) { SetErrno(34); return nullptr; }
    strcpy(buf, cwd);
    return buf;
}
BIONIC_FN(char *, realpath, const char *path, char *out) {
    if (!out) out = (char *)bionic_malloc(4096);
    strncpy(out, path, 4095);
    out[4095] = 0;
    return out;
}
BIONIC_FN(long long, readlink, const char *path, char *buf, size_t n) {
    if (path && strcmp(path, "/proc/self/exe") == 0) {
        const char *exe = "/system/bin/app_process64";
        size_t l = std::min(n, strlen(exe));
        memcpy(buf, exe, l);
        return (long long)l;
    }
    SetErrno(22);
    return -1;
}
BIONIC_FN(long long, __readlink_chk, const char *path, char *buf, size_t n, size_t) { return bionic_readlink(path, buf, n); }
BIONIC_FN(int, utime, const char *, const void *) { return 0; }
BIONIC_FN(int, utimes, const char *, const void *) { return 0; }

struct BionicStatvfs {
    unsigned long long f_bsize, f_frsize, f_blocks, f_bfree, f_bavail, f_files, f_ffree, f_favail, f_fsid, f_flag,
        f_namemax;
    uint32_t spare[6];
};
BIONIC_FN(int, statvfs, const char *path, BionicStatvfs *s) {
    memset(s, 0, sizeof(*s));
    ULARGE_INTEGER freeAvail, total, totalFree;
    GetDiskFreeSpaceExW(sRoot.c_str(), &freeAvail, &total, &totalFree);
    s->f_bsize = s->f_frsize = 4096;
    s->f_blocks = total.QuadPart / 4096;
    s->f_bfree = totalFree.QuadPart / 4096;
    s->f_bavail = freeAvail.QuadPart / 4096;
    s->f_namemax = 255;
    return 0;
}

BIONIC_FN(void *, opendir, const char *path) {
    auto *d = new DirStream{};
    std::wstring pattern = HostPathW(path) + L"\\*";
    d->find = FindFirstFileW(pattern.c_str(), &d->data);
    if (d->find == INVALID_HANDLE_VALUE) {
        delete d;
        SetErrno(2);
        return nullptr;
    }
    d->first = true;
    return d;
}
BIONIC_FN(BionicDirent *, readdir, void *dir) {
    auto *d = (DirStream *)dir;
    if (!d->first && !FindNextFileW(d->find, &d->data))
        return nullptr;
    d->first = false;
    std::string name = Narrow(d->data.cFileName);
    memset(&d->entry, 0, sizeof(d->entry));
    d->entry.d_reclen = sizeof(BionicDirent);
    d->entry.d_type = (d->data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 4 : 8;
    strncpy(d->entry.d_name, name.c_str(), 255);
    return &d->entry;
}
BIONIC_FN(int, closedir, void *dir) {
    auto *d = (DirStream *)dir;
    FindClose(d->find);
    delete d;
    return 0;
}

BIONIC_FN(void *, mmap, void *addr, size_t len, int prot, int flags, int fd, long long off) {
    constexpr int MAP_SHARED = 0x01, MAP_FIXED = 0x10, MAP_ANONYMOUS = 0x20;
    void *result = nullptr;
    if ((flags & MAP_SHARED) && !(flags & (MAP_FIXED | MAP_ANONYMOUS)) && fd >= 0 && prot != 0) {
        std::lock_guard lock(sMapMutex);
        if (void *shared = MapSharedFile(fd, len, prot, off))
            return shared;
    }
    {
        std::lock_guard lock(sMapMutex);
        if ((flags & MAP_FIXED) && addr) {
            result = VirtualAlloc(addr, len, MEM_COMMIT, ProtToWin(prot ? prot : 1));
            if (!result)
                result = VirtualAlloc(addr, len, MEM_RESERVE | MEM_COMMIT, ProtToWin(prot ? prot : 1));
        } else if (prot == 0) {
            result = VirtualAlloc(nullptr, len, MEM_RESERVE, PAGE_NOACCESS);
        } else {
            result = VirtualAlloc(nullptr, len, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        }
        if (result && !(flags & MAP_FIXED))
            sReservations[(uintptr_t)result] = len;
    }
    if (!result) {
        Log("[mmap] failed len=0x%zx prot=%d flags=0x%x err=%lu", len, prot, flags, GetLastError());
        SetErrno(12);
        return (void *)-1;
    }
    if (!(flags & MAP_ANONYMOUS) && fd >= 0) {
        long long cur = _lseeki64(fd, 0, SEEK_CUR);
        _lseeki64(fd, off, SEEK_SET);
        size_t done = 0;
        while (done < len) {
            int r = _read(fd, (char *)result + done, (unsigned)std::min<size_t>(len - done, 1 << 30));
            if (r <= 0) break;
            done += (size_t)r;
        }
        _lseeki64(fd, cur, SEEK_SET);
    }
    if (prot != 0 && prot != 3) {
        DWORD old;
        VirtualProtect(result, len, ProtToWin(prot), &old);
    }
    return result;
}
BIONIC_FN(int, munmap, void *addr, size_t len) {
    std::lock_guard lock(sMapMutex);
    if (auto view = sFileViews.find((uintptr_t)addr); view != sFileViews.end()) {
        UnmapViewOfFile(view->second);
        sFileViews.erase(view);
        return 0;
    }
    auto it = sReservations.find((uintptr_t)addr);
    if (it != sReservations.end() && it->second == len) {
        VirtualFree(addr, 0, MEM_RELEASE);
        sReservations.erase(it);
    } else
        VirtualFree(addr, len, MEM_DECOMMIT);
    return 0;
}
BIONIC_FN(int, mprotect, void *addr, size_t len, int prot) {
    if (prot != 0)
        VirtualAlloc(addr, len, MEM_COMMIT, PAGE_READWRITE);
    DWORD old;
    if (!VirtualProtect(addr, len, ProtToWin(prot), &old)) {
        Log("[mprotect] %p+0x%zx prot=%d failed err=%lu", addr, len, prot, GetLastError());
        SetErrno(12);
        return -1;
    }
    return 0;
}
BIONIC_FN(int, madvise, void *addr, size_t len, int advice) {
    if (advice == 4) {
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery(addr, &mbi, sizeof(mbi)) && mbi.State == MEM_COMMIT) {
            DWORD prot = mbi.Protect;
            VirtualFree(addr, len, MEM_DECOMMIT);
            VirtualAlloc(addr, len, MEM_COMMIT, prot);
        }
    }
    return 0;
}
BIONIC_FN(void *, mremap, void *, size_t, size_t, int) { SetErrno(38); return (void *)-1; }
BIONIC_FN(int, msync, void *addr, size_t len, int) {
    FlushViewOfFile(addr, len);
    return 0;
}
BIONIC_FN(int, mlock, const void *, size_t) { return 0; }

BIONIC_FN(int, fcntl_impl, int fd, int cmd, SysvVaList *ap) {
    switch (cmd) {
    case 1: return 1;
    case 2: return 0;
    case 3: return 2 | (VirtualNonblock(fd) ? 04000 : 0);
    case 4: SetVirtualNonblock(fd, ((int)ap->NextGp() & 04000) != 0); return 0;
    default: Log("[fcntl] fd %d cmd %d unsupported", fd, cmd); SetErrno(22); return -1;
    }
}
BIONIC_FN(int, tcgetattr, int, void *) { SetErrno(25); return -1; }
BIONIC_FN(int, tcsetattr, int, int, const void *) { SetErrno(25); return -1; }

BIONIC_FN(long long, syscall_impl, long long no, SysvVaList *ap) {
    switch (no) {
    case 39: return (long long)GetCurrentProcessId();
    case 186: return (long long)GetCurrentThreadId();
    case 202: {
        auto *uaddr = (volatile int32_t *)ap->NextGp();
        const int rawOp = (int)ap->NextGp();
        const int op = rawOp & 0x7f;
        const int val = (int)ap->NextGp();
        auto *timeout = (const long long *)ap->NextGp();
        ap->NextGp();
        const uint32_t val3 = (uint32_t)ap->NextGp();
        if (op == 0 || op == 9) {
            const uint32_t bitset = op == 9 ? val3 : ~0u;
            if (!bitset) {
                SetErrno(22);
                return -1;
            }
            long long deadline = -1;
            if (timeout) {
                long long ns = timeout[0] * 1000000000LL + timeout[1];
                if (op == 9) {
                    struct {
                        long long s, ns;
                    } now;
                    bionic_clock_gettime((rawOp & 256) ? 0 : 1, &now);
                    ns -= now.s * 1000000000LL + now.ns;
                }
                deadline = SteadyMicros() + (ns <= 0 ? 0 : (ns + 999) / 1000);
            }
            const int r = FutexWait(uaddr, val, bitset, deadline);
            if (r) {
                SetErrno(r);
                return -1;
            }
            return 0;
        }
        if (op == 1 || op == 10) {
            const uint32_t bitset = op == 10 ? val3 : ~0u;
            if (!bitset) {
                SetErrno(22);
                return -1;
            }
            return FutexWake(uaddr, val, bitset);
        }
        Log("[futex] op %d unsupported", op);
        SetErrno(38);
        return -1;
    }
    case 318: {
        void *buf = (void *)ap->NextGp();
        size_t n = (size_t)ap->NextGp();
        bionic_arc4random_buf(buf, n);
        return (long long)n;
    }
    default:
        Log("[syscall] %lld unsupported (from %s)", no, DescribeAddress((uintptr_t)__builtin_return_address(0)).c_str());
        SetErrno(38);
        return -1;
    }
}

BIONIC_FN(int, prctl_impl, int option, SysvVaList *ap) {
    if (option == 15) {
        const char *name = (const char *)ap->NextGp();
        if (name) {
            std::wstring w(name, name + strlen(name));
            SetThreadDescription(GetCurrentThread(), w.c_str());
        }
        return 0;
    }
    return 0;
}

extern "C" void bionic_open_entry();
extern "C" void bionic_openat_entry();
extern "C" void bionic_fcntl_entry();
extern "C" void bionic_ioctl_entry();
extern "C" void bionic_syscall_entry();
extern "C" void bionic_prctl_entry();
BIONIC_ALIAS(open, bionic_open_entry);
BIONIC_ALIAS(openat, bionic_openat_entry);
BIONIC_ALIAS(fcntl, bionic_fcntl_entry);
BIONIC_ALIAS(ioctl, bionic_ioctl_entry);
BIONIC_ALIAS(syscall, bionic_syscall_entry);
BIONIC_ALIAS(prctl, bionic_prctl_entry);

