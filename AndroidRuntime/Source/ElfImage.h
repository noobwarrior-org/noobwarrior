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
// File: ElfImage.h
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Loads an Android x86_64 or arm64 ELF shared object into the host
//              process.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace NoobWarrior::Android {

struct ElfPatchStats {
    size_t fsCookieReads = 0;
    size_t fsSelfReads = 0;
    size_t threadPointerReads = 0;
    size_t cacheTypeReads = 0;
    size_t syscalls = 0;
};

class ElfImage {
public:
    enum class Response { Ok, FileNotFound, NotElf64, BadLayout, AllocFailed, BadRelocation };

    Response Load(const std::filesystem::path &path);
#if defined(__x86_64__)
    void RewriteThreadPointerAccesses(uint32_t cookieDisp, uint32_t selfDisp, ElfPatchStats &stats);
    void NeutralizeSyscalls(ElfPatchStats &stats);
#elif defined(__aarch64__)
    void RewriteThreadPointerReads(uint32_t tsdSlot, ElfPatchStats &stats);
    void RouteSyscalls(void *gate, ElfPatchStats &stats);
    void RewriteCacheTypeReads(uint64_t value, ElfPatchStats &stats);
#endif
    void WriteCode(uintptr_t address, const void *bytes, size_t size);
    void ApplyProtections();
    void RunInitializers(int argc, char **argv, char **envp);

    void *FindExport(const std::string &name) const;
    std::vector<uintptr_t> FindPattern(const std::string &pattern) const;
    uint8_t *AllocateNearImage(size_t size);
    std::string NearestExport(uintptr_t address, uintptr_t *offset) const;

    uintptr_t Base() const { return mBase; }
    size_t Size() const { return mSize; }
    const std::string &BuildId() const { return mBuildId; }
    size_t UnresolvedImportCount() const { return mUnresolved.size(); }
    const char *ImportName(size_t index) const { return mUnresolved[index].c_str(); }
    const void *ProgramHeaders() const { return mPhdr; }
    uint16_t ProgramHeaderCount() const { return mPhnum; }

private:
    struct Segment {
        uintptr_t start;
        size_t size;
        uint32_t flags;
    };
    struct CodeRange {
        uintptr_t start;
        size_t size;
    };

    bool ParseDynamic();
    bool ApplyRelocation(uint64_t offset, uint64_t info, int64_t addend);
    bool ApplyPackedRelocations(const uint8_t *data, size_t size);
    uintptr_t ResolveSymbol(uint32_t index);
    void *MakeUnresolvedStub(const std::string &name);
    size_t CountSymbols() const;

    std::vector<uint8_t> mFile;
    uintptr_t mBase = 0;
    size_t mSize = 0;
    std::vector<Segment> mSegments;
    std::vector<CodeRange> mCode;
    bool mProtected = false;
    const void *mPhdr = nullptr;
    uint16_t mPhnum = 0;
    std::string mBuildId;

    const uint8_t *mSymtab = nullptr;
    const char *mStrtab = nullptr;
    const uint32_t *mGnuHash = nullptr;
    uint64_t mRelaAddr = 0, mRelaSize = 0;
    uint64_t mAndroidRelaAddr = 0, mAndroidRelaSize = 0;
    uint64_t mJmpRelAddr = 0, mJmpRelSize = 0;
    uint64_t mInitAddr = 0, mInitArrayAddr = 0, mInitArraySize = 0;

    std::unordered_map<std::string, uintptr_t> mExports;
    std::unordered_map<uint32_t, uintptr_t> mResolvedCache;
    std::vector<std::string> mUnresolved;
    uint8_t *mStubPool = nullptr;
    size_t mStubUsed = 0;
};

}
