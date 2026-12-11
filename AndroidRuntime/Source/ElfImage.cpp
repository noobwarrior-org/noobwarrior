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
// File: ElfImage.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Loads an Android x86_64 or arm64 ELF shared object into the host
//              process.
#include "ElfImage.h"
#include "Runtime.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#ifdef __APPLE__
#include <libkern/OSCacheControl.h>
#endif
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace NoobWarrior::Android {

namespace {

struct Elf64_Ehdr {
    uint8_t e_ident[16];
    uint16_t e_type, e_machine;
    uint32_t e_version;
    uint64_t e_entry, e_phoff, e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx;
};

struct Elf64_Phdr {
    uint32_t p_type, p_flags;
    uint64_t p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align;
};

struct Elf64_Dyn {
    int64_t d_tag;
    uint64_t d_val;
};

struct Elf64_Shdr {
    uint32_t sh_name, sh_type;
    uint64_t sh_flags, sh_addr, sh_offset, sh_size;
    uint32_t sh_link, sh_info;
    uint64_t sh_addralign, sh_entsize;
};

struct Elf64_Sym {
    uint32_t st_name;
    uint8_t st_info, st_other;
    uint16_t st_shndx;
    uint64_t st_value, st_size;
};

constexpr uint32_t PT_LOAD = 1, PT_DYNAMIC = 2, PT_NOTE = 4, PT_GNU_RELRO = 0x6474e552;
constexpr uint32_t PF_X = 1, PF_W = 2;
constexpr int64_t DT_NULL = 0, DT_STRTAB = 5, DT_SYMTAB = 6, DT_RELA = 7, DT_RELASZ = 8, DT_INIT = 12,
                  DT_JMPREL = 23, DT_PLTRELSZ = 2, DT_INIT_ARRAY = 25, DT_INIT_ARRAYSZ = 27,
                  DT_GNU_HASH = 0x6ffffef5, DT_ANDROID_RELA = 0x60000011, DT_ANDROID_RELASZ = 0x60000012;
constexpr uint64_t SHF_EXECINSTR = 4;
#if defined(__x86_64__)
constexpr uint16_t kMachine = 62;
constexpr uint32_t R_NONE = 0, R_ABS64 = 1, R_GLOB_DAT = 6, R_JUMP_SLOT = 7, R_RELATIVE = 8, R_IRELATIVE = 37;
constexpr size_t kStubPoolSize = 64 * 1024;
#elif defined(__aarch64__)
constexpr uint16_t kMachine = 183;
constexpr uint32_t R_NONE = 0, R_ABS64 = 257, R_GLOB_DAT = 1025, R_JUMP_SLOT = 1026, R_RELATIVE = 1027,
                   R_IRELATIVE = 1032;
constexpr size_t kStubPoolSize = 512 * 1024;
#endif
constexpr uint8_t STB_WEAK = 2;

constexpr size_t kStubSize = 32;
#ifdef __linux__
constexpr size_t kPageSize = 4096;
#else
constexpr size_t kPageSize = 16384;
#endif

const ElfImage *sImage = nullptr;
volatile long sInitIndex = -1;

struct Sleb128Decoder {
    const uint8_t *cur, *end;
    int64_t Pop() {
        int64_t value = 0;
        int shift = 0;
        uint8_t byte;
        do {
            if (cur >= end)
                Fatal("packed relocations: truncated stream");
            byte = *cur++;
            value |= int64_t(byte & 0x7f) << shift;
            shift += 7;
        } while (byte & 0x80);
        if (shift < 64 && (byte & 0x40))
            value |= -(int64_t(1) << shift);
        return value;
    }
};

}

extern "C" SYSV uint64_t NwUnresolvedImport(uint64_t index) {
    static std::atomic<long> counts[8192];
    long n = index < 8192 ? ++counts[index] : 0;
    if (n <= 3) {
        uintptr_t caller = (uintptr_t)__builtin_return_address(0);
        Log("[unimplemented] %s called from %s%s", sImage ? sImage->ImportName(index) : "?",
            DescribeAddress(caller).c_str(), n == 3 ? " (further calls suppressed)" : "");
    }
    return 0;
}

ElfImage::Response ElfImage::Load(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in)
        return Response::FileNotFound;
    mFile.resize((size_t)in.tellg());
    in.seekg(0);
    in.read((char *)mFile.data(), (std::streamsize)mFile.size());

    if (mFile.size() < sizeof(Elf64_Ehdr) || memcmp(mFile.data(), "\x7f" "ELF", 4) != 0 || mFile[4] != 2)
        return Response::NotElf64;
    auto *eh = (const Elf64_Ehdr *)mFile.data();
    if (eh->e_machine != kMachine || eh->e_phoff + (uint64_t)eh->e_phnum * sizeof(Elf64_Phdr) > mFile.size())
        return Response::NotElf64;
    auto *ph = (const Elf64_Phdr *)(mFile.data() + eh->e_phoff);

    uint64_t span = 0;
    for (int i = 0; i < eh->e_phnum; i++)
        if (ph[i].p_type == PT_LOAD)
            span = std::max(span, ph[i].p_vaddr + ph[i].p_memsz);
    if (!span)
        return Response::BadLayout;
    mSize = (span + 0xffff) & ~uint64_t(0xffff);

#ifdef _WIN32
    void *base = VirtualAlloc(nullptr, mSize + kStubPoolSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!base)
        return Response::AllocFailed;
#else
    void *base = mmap(nullptr, mSize + kStubPoolSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (base == MAP_FAILED)
        return Response::AllocFailed;
#endif
    mBase = (uintptr_t)base;
    mStubPool = (uint8_t *)base + mSize;
    sImage = this;

    for (int i = 0; i < eh->e_phnum; i++) {
        const Elf64_Phdr &p = ph[i];
        if (p.p_type == PT_LOAD) {
            if (p.p_offset + p.p_filesz > mFile.size())
                return Response::BadLayout;
            memcpy((void *)(mBase + p.p_vaddr), mFile.data() + p.p_offset, p.p_filesz);
            mSegments.push_back({mBase + p.p_vaddr, p.p_memsz, p.p_flags});
            if (p.p_offset <= eh->e_phoff && eh->e_phoff < p.p_offset + p.p_filesz) {
                mPhdr = (const void *)(mBase + p.p_vaddr + (eh->e_phoff - p.p_offset));
                mPhnum = eh->e_phnum;
            }
        } else if (p.p_type == PT_NOTE) {
            const uint8_t *n = mFile.data() + p.p_offset, *e = n + p.p_filesz;
            while (n + 12 <= e) {
                uint32_t namesz = *(const uint32_t *)n, descsz = *(const uint32_t *)(n + 4),
                         type = *(const uint32_t *)(n + 8);
                const uint8_t *desc = n + 12 + ((namesz + 3) & ~3u);
                if (type == 3 && namesz == 4 && memcmp(n + 12, "GNU", 4) == 0) {
                    static const char hex[] = "0123456789abcdef";
                    for (uint32_t k = 0; k < descsz; k++) {
                        mBuildId += hex[desc[k] >> 4];
                        mBuildId += hex[desc[k] & 15];
                    }
                }
                n = desc + ((descsz + 3) & ~3u);
            }
        }
    }

#if defined(__aarch64__)
    if (eh->e_shoff && eh->e_shentsize == sizeof(Elf64_Shdr) &&
        eh->e_shoff + (uint64_t)eh->e_shnum * sizeof(Elf64_Shdr) <= mFile.size()) {
        auto *sh = (const Elf64_Shdr *)(mFile.data() + eh->e_shoff);
        for (int i = 0; i < eh->e_shnum; i++)
            if ((sh[i].sh_flags & SHF_EXECINSTR) && sh[i].sh_addr && sh[i].sh_addr + sh[i].sh_size <= mSize)
                mCode.push_back({mBase + sh[i].sh_addr, sh[i].sh_size});
    }
#endif
    if (mCode.empty())
        for (const Segment &seg : mSegments)
            if (seg.flags & PF_X)
                mCode.push_back({seg.start, seg.size});

    for (int i = 0; i < eh->e_phnum; i++)
        if (ph[i].p_type == PT_DYNAMIC) {
            auto *dyn = (const Elf64_Dyn *)(mBase + ph[i].p_vaddr);
            for (; dyn->d_tag != DT_NULL; dyn++) {
                switch (dyn->d_tag) {
                case DT_STRTAB: mStrtab = (const char *)(mBase + dyn->d_val); break;
                case DT_SYMTAB: mSymtab = (const uint8_t *)(mBase + dyn->d_val); break;
                case DT_GNU_HASH: mGnuHash = (const uint32_t *)(mBase + dyn->d_val); break;
                case DT_RELA: mRelaAddr = dyn->d_val; break;
                case DT_RELASZ: mRelaSize = dyn->d_val; break;
                case DT_ANDROID_RELA: mAndroidRelaAddr = dyn->d_val; break;
                case DT_ANDROID_RELASZ: mAndroidRelaSize = dyn->d_val; break;
                case DT_JMPREL: mJmpRelAddr = dyn->d_val; break;
                case DT_PLTRELSZ: mJmpRelSize = dyn->d_val; break;
                case DT_INIT: mInitAddr = dyn->d_val; break;
                case DT_INIT_ARRAY: mInitArrayAddr = dyn->d_val; break;
                case DT_INIT_ARRAYSZ: mInitArraySize = dyn->d_val; break;
                default: break;
                }
            }
        }
    if (!mSymtab || !mStrtab)
        return Response::BadLayout;

    size_t symCount = CountSymbols();
    for (size_t i = 1; i < symCount; i++) {
        auto *s = (const Elf64_Sym *)(mSymtab + i * sizeof(Elf64_Sym));
        if (s->st_shndx != 0 && s->st_value)
            mExports.emplace(mStrtab + s->st_name, mBase + s->st_value);
    }

    if (mRelaSize)
        for (uint64_t off = 0; off < mRelaSize; off += 24) {
            auto *r = (const uint64_t *)(mBase + mRelaAddr + off);
            if (!ApplyRelocation(r[0], r[1], (int64_t)r[2]))
                return Response::BadRelocation;
        }
    if (mAndroidRelaSize &&
        !ApplyPackedRelocations((const uint8_t *)(mBase + mAndroidRelaAddr), mAndroidRelaSize))
        return Response::BadRelocation;
    if (mJmpRelSize)
        for (uint64_t off = 0; off < mJmpRelSize; off += 24) {
            auto *r = (const uint64_t *)(mBase + mJmpRelAddr + off);
            if (!ApplyRelocation(r[0], r[1], (int64_t)r[2]))
                return Response::BadRelocation;
        }
    return Response::Ok;
}

size_t ElfImage::CountSymbols() const {
    if (!mGnuHash)
        return 0;
    uint32_t nbuckets = mGnuHash[0], symoffset = mGnuHash[1], bloomSize = mGnuHash[2];
    const uint32_t *buckets = mGnuHash + 4 + bloomSize * 2;
    const uint32_t *chain = buckets + nbuckets;
    uint32_t last = 0;
    for (uint32_t i = 0; i < nbuckets; i++)
        last = std::max(last, buckets[i]);
    if (last < symoffset)
        return symoffset;
    while (!(chain[last - symoffset] & 1))
        last++;
    return last + 1;
}

bool ElfImage::ApplyPackedRelocations(const uint8_t *data, size_t size) {
    if (size < 4 || memcmp(data, "APS2", 4) != 0) {
        Log("packed relocations: unknown format");
        return false;
    }
    Sleb128Decoder d{data + 4, data + size};
    uint64_t count = (uint64_t)d.Pop();
    uint64_t offset = (uint64_t)d.Pop();
    uint64_t info = 0;
    int64_t addend = 0;
    uint64_t done = 0;
    while (done < count) {
        uint64_t groupSize = (uint64_t)d.Pop();
        uint64_t flags = (uint64_t)d.Pop();
        bool byInfo = flags & 1, byOffsetDelta = flags & 2, byAddend = flags & 4, hasAddend = flags & 8;
        uint64_t groupOffsetDelta = byOffsetDelta ? (uint64_t)d.Pop() : 0;
        if (byInfo)
            info = (uint64_t)d.Pop();
        if (hasAddend && byAddend)
            addend += d.Pop();
        else if (!hasAddend)
            addend = 0;
        for (uint64_t i = 0; i < groupSize; i++) {
            offset += byOffsetDelta ? groupOffsetDelta : (uint64_t)d.Pop();
            if (!byInfo)
                info = (uint64_t)d.Pop();
            if (hasAddend && !byAddend)
                addend += d.Pop();
            if (!ApplyRelocation(offset, info, addend))
                return false;
        }
        done += groupSize;
    }
    return true;
}

uintptr_t ElfImage::ResolveSymbol(uint32_t index) {
    if (auto it = mResolvedCache.find(index); it != mResolvedCache.end())
        return it->second;
    auto *s = (const Elf64_Sym *)(mSymtab + (size_t)index * sizeof(Elf64_Sym));
    const char *name = mStrtab + s->st_name;
    uintptr_t addr;
    if (s->st_shndx != 0)
        addr = mBase + s->st_value;
    else if (void *shim = FindRegisteredSymbol(name))
        addr = (uintptr_t)shim;
    else if ((s->st_info >> 4) == STB_WEAK)
        addr = 0;
    else
        addr = (uintptr_t)MakeUnresolvedStub(name);
    mResolvedCache.emplace(index, addr);
    return addr;
}

void *ElfImage::MakeUnresolvedStub(const std::string &name) {
    if (mStubUsed + kStubSize > kStubPoolSize)
        Fatal("stub pool exhausted");
    uint64_t index = mUnresolved.size();
    mUnresolved.push_back(name);
    uint8_t *p = mStubPool + mStubUsed;
    mStubUsed += kStubSize;
    WriteJumpStub(p, index, (const void *)&NwUnresolvedImport);
    return p;
}

bool ElfImage::ApplyRelocation(uint64_t offset, uint64_t info, int64_t addend) {
    uint32_t type = (uint32_t)info, sym = (uint32_t)(info >> 32);
    auto *where = (uint64_t *)(mBase + offset);
    switch (type) {
    case R_NONE: return true;
    case R_RELATIVE: *where = mBase + addend; return true;
    case R_ABS64: *where = ResolveSymbol(sym) + addend; return true;
#if defined(__x86_64__)
    case R_GLOB_DAT:
    case R_JUMP_SLOT: *where = ResolveSymbol(sym); return true;
#else
    case R_GLOB_DAT:
    case R_JUMP_SLOT: *where = ResolveSymbol(sym) + addend; return true;
#endif
    case R_IRELATIVE: {
        auto resolver = (SYSV uint64_t(*)(uint64_t))(mBase + addend);
        *where = resolver(0);
        return true;
    }
    default: Log("unsupported relocation type %u at 0x%llx", type, (unsigned long long)offset); return false;
    }
}

#if defined(__x86_64__)
void ElfImage::RewriteThreadPointerAccesses(uint32_t cookieDisp, uint32_t selfDisp, ElfPatchStats &stats) {
    for (const Segment &seg : mSegments) {
        if (!(seg.flags & PF_X))
            continue;
        uint8_t *b = (uint8_t *)seg.start;
        for (size_t i = 0; i + 9 <= seg.size; i++) {
            if (b[i] != 0x64 || (b[i + 1] != 0x48 && b[i + 1] != 0x4c) || (b[i + 3] & 0xc7) != 0x04 ||
                b[i + 4] != 0x25)
                continue;
            uint32_t disp;
            memcpy(&disp, b + i + 5, 4);
            if (disp == 0x28) {
                b[i] = 0x65;
                memcpy(b + i + 5, &cookieDisp, 4);
                stats.fsCookieReads++;
            } else if (disp == 0) {
                b[i] = 0x65;
                memcpy(b + i + 5, &selfDisp, 4);
                stats.fsSelfReads++;
            } else
                continue;
            i += 8;
        }
    }
}

void ElfImage::NeutralizeSyscalls(ElfPatchStats &stats) {
    static const uint8_t kCmpErr[] = {0x48, 0x3d, 0x01, 0xf0, 0xff, 0xff};
    static const uint8_t kXorR9[] = {0x45, 0x31, 0xc9};
    for (const Segment &seg : mSegments) {
        if (!(seg.flags & PF_X))
            continue;
        uint8_t *b = (uint8_t *)seg.start;
        for (size_t i = 3; i + 8 <= seg.size; i++) {
            if (b[i] != 0x0f || b[i + 1] != 0x05)
                continue;
            if (memcmp(b + i + 2, kCmpErr, sizeof(kCmpErr)) == 0 || memcmp(b + i - 3, kXorR9, sizeof(kXorR9)) == 0) {
                b[i + 1] = 0x0b;
                stats.syscalls++;
            }
        }
    }
}

#elif defined(__aarch64__)
namespace {

uint32_t BranchTo(uintptr_t from, uintptr_t to) {
    int64_t delta = (int64_t)to - (int64_t)from;
    if (delta & 3 || delta < -(int64_t(1) << 27) || delta >= (int64_t(1) << 27))
        Fatal("branch from 0x%llx to 0x%llx is out of range", (unsigned long long)from, (unsigned long long)to);
    return 0x14000000u | ((uint32_t)(delta >> 2) & 0x03ffffffu);
}

uint32_t BranchLinkTo(uintptr_t from, uintptr_t to) { return BranchTo(from, to) | 0x80000000u; }

}

void ElfImage::RewriteThreadPointerReads(uint32_t tsdSlot, ElfPatchStats &stats) {
    if (tsdSlot > 4095)
        Fatal("thread pointer TSD slot %u is out of reach", tsdSlot);
    for (const CodeRange &range : mCode) {
        auto *code = (uint32_t *)range.start;
        for (size_t i = 0; i < range.size / 4; i++) {
            const uint32_t insn = code[i];
            if ((insn & 0xffffffe0u) != 0xd53bd040u || (insn & 31) == 31)
                continue;
            const uint32_t rt = insn & 31;
            auto *stub = (uint32_t *)AllocateNearImage(16);
            const uintptr_t site = (uintptr_t)&code[i];
            stub[0] = 0xd53bd060u | rt;
            stub[1] = 0x927df000u | (rt << 5) | rt;
            stub[2] = 0xf9400000u | (tsdSlot << 10) | (rt << 5) | rt;
            stub[3] = BranchTo((uintptr_t)&stub[3], site + 4);
            code[i] = BranchTo(site, (uintptr_t)stub);
            stats.threadPointerReads++;
        }
    }
}

void ElfImage::RewriteCacheTypeReads(uint64_t value, ElfPatchStats &stats) {
    for (const CodeRange &range : mCode) {
        auto *code = (uint32_t *)range.start;
        for (size_t i = 0; i < range.size / 4; i++) {
            const uint32_t insn = code[i];
            if ((insn & 0xffffffe0u) != 0xd53b0020u || (insn & 31) == 31)
                continue;
            const uintptr_t site = (uintptr_t)&code[i];
            auto *stub = (uint32_t *)AllocateNearImage(16);
            stub[0] = 0x58000040u | (insn & 31);
            stub[1] = BranchTo((uintptr_t)&stub[1], site + 4);
            memcpy(&stub[2], &value, 8);
            code[i] = BranchTo(site, (uintptr_t)stub);
            stats.cacheTypeReads++;
        }
    }
}

void ElfImage::RouteSyscalls(void *gate, ElfPatchStats &stats) {
    for (const CodeRange &range : mCode) {
        auto *code = (uint32_t *)range.start;
        for (size_t i = 0; i < range.size / 4; i++) {
            if (code[i] != 0xd4000001u)
                continue;
            const uintptr_t site = (uintptr_t)&code[i];
            auto *stub = (uint32_t *)AllocateNearImage(32);
            stub[0] = 0xa9bf7bf0u;
            stub[1] = 0x58000070u;
            stub[2] = 0xd63f0200u;
            stub[3] = 0x14000003u;
            memcpy(&stub[4], &gate, 8);
            stub[6] = 0xa8c17bf0u;
            stub[7] = BranchTo((uintptr_t)&stub[7], site + 4);
            code[i] = BranchTo(site, (uintptr_t)stub);
            stats.syscalls++;
        }
    }
}
#endif

void ElfImage::WriteCode(uintptr_t address, const void *bytes, size_t size) {
#ifdef _WIN32
    DWORD old;
    VirtualProtect((void *)address, size, PAGE_EXECUTE_READWRITE, &old);
    memcpy((void *)address, bytes, size);
    VirtualProtect((void *)address, size, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)address, size);
#else
    if (mProtected) {
        const uintptr_t first = address & ~(kPageSize - 1);
        const uintptr_t last = (address + size + kPageSize - 1) & ~(kPageSize - 1);
        mprotect((void *)first, last - first, PROT_READ | PROT_WRITE);
        memcpy((void *)address, bytes, size);
        mprotect((void *)first, last - first, PROT_READ | PROT_EXEC);
    } else
        memcpy((void *)address, bytes, size);
#ifdef __APPLE__
    sys_icache_invalidate((void *)address, size);
#endif
#endif
}

void ElfImage::ApplyProtections() {
#ifdef _WIN32
    for (const Segment &seg : mSegments) {
        DWORD old;
        if (seg.flags & PF_X)
            VirtualProtect((void *)seg.start, seg.size, PAGE_EXECUTE_READ, &old);
    }
    DWORD old;
    VirtualProtect(mStubPool, kStubPoolSize, PAGE_EXECUTE_READWRITE, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)mBase, mSize + kStubPoolSize);
#else
    auto writable = [&](uintptr_t page) {
        for (const Segment &seg : mSegments)
            if ((seg.flags & PF_W) && seg.start < page + kPageSize && page < seg.start + seg.size)
                return true;
        return false;
    };
    for (const Segment &seg : mSegments) {
        if (!(seg.flags & PF_X))
            continue;
        uintptr_t first = seg.start & ~(kPageSize - 1);
        uintptr_t last = (seg.start + seg.size + kPageSize - 1) & ~(kPageSize - 1);
        if (writable(first))
            first += kPageSize;
        if (last > first && writable(last - kPageSize))
            last -= kPageSize;
        if (last > first && mprotect((void *)first, last - first, PROT_READ | PROT_EXEC) != 0)
            Fatal("could not make the code segment executable (errno %d)", errno);
    }
    if (mprotect(mStubPool, kStubPoolSize, PROT_READ | PROT_EXEC) != 0)
        Fatal("could not make the stub pool executable (errno %d)", errno);
#ifdef __APPLE__
    sys_icache_invalidate((void *)mBase, mSize + kStubPoolSize);
#endif
    mProtected = true;
#endif
}

void ElfImage::RunInitializers(int argc, char **argv, char **envp) {
    using InitFn = SYSV void (*)(int, char **, char **);
    if (mInitAddr)
        ((InitFn)(mBase + mInitAddr))(argc, argv, envp);
    size_t n = mInitArraySize / 8;
    auto *arr = (const uint64_t *)(mBase + mInitArrayAddr);
    Log("running %zu initializers", n);
    for (size_t i = 0; i < n; i++) {
        if (arr[i] == 0 || arr[i] == ~0ull)
            continue;
        sInitIndex = (long)i;
        ((InitFn)arr[i])(argc, argv, envp);
    }
    sInitIndex = -1;
}

std::vector<uintptr_t> ElfImage::FindPattern(const std::string &pattern) const {
    std::vector<int> bytes;
    for (size_t i = 0; i < pattern.size();) {
        if (pattern[i] == ' ') { i++; continue; }
        if (pattern[i] == '?') { bytes.push_back(-1); i += (i + 1 < pattern.size() && pattern[i + 1] == '?') ? 2 : 1; continue; }
        bytes.push_back((int)strtol(pattern.substr(i, 2).c_str(), nullptr, 16));
        i += 2;
    }
    std::vector<uintptr_t> hits;
    for (const CodeRange &seg : mCode) {
        auto *b = (const uint8_t *)seg.start;
        for (size_t i = 0; i + bytes.size() <= seg.size; i++) {
            size_t k = 0;
            while (k < bytes.size() && (bytes[k] < 0 || b[i + k] == bytes[k]))
                k++;
            if (k == bytes.size())
                hits.push_back(seg.start + i);
        }
    }
    return hits;
}

uint8_t *ElfImage::AllocateNearImage(size_t size) {
    size = (size + 15) & ~size_t(15);
#ifndef _WIN32
    if (mProtected)
        Fatal("the stub pool is sealed");
#endif
    if (mStubUsed + size > kStubPoolSize)
        Fatal("stub pool exhausted");
    uint8_t *p = mStubPool + mStubUsed;
    mStubUsed += size;
    return p;
}

void *ElfImage::FindExport(const std::string &name) const {
    auto it = mExports.find(name);
    return it == mExports.end() ? nullptr : (void *)it->second;
}

std::string ElfImage::NearestExport(uintptr_t address, uintptr_t *offset) const {
    const std::string *best = nullptr;
    uintptr_t bestAddr = 0;
    for (auto &[name, addr] : mExports)
        if (addr <= address && addr > bestAddr) {
            bestAddr = addr;
            best = &name;
        }
    if (offset)
        *offset = best ? address - bestAddr : 0;
    return best ? *best : std::string();
}

long CurrentInitializerIndex() { return sInitIndex; }

}
