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
// File: CompileServerScripts719.cpp
// Started by: Hattozo
// Started on: 11/30/2026
// Description: Player 0.719: replaces replicated bytecode with locally compiled source.
#include "Patches.h"
#include "MsvcString.h"
#include "../ClientScriptCompiler.h"
#include "../ScriptBytecodeWire.h"
#include "../ScriptSourceEmbed.h"
#include "../SourceCarrier.h"

#include <windows.h>
#include <dbghelp.h>

#include <atomic>
#include <algorithm>
#include <process.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#if defined(_M_X64) && defined(NOOBHOOK_CLIENT_SCRIPT_COMPILER)

namespace {

constexpr DWORD kPlayerTimeDateStamp = 0xE75D9ACB;
constexpr DWORD kPlayerSizeOfImage = 0x081D8000;
constexpr uint32_t kLoaderRva = 0x1C81E80;
constexpr uint32_t kLoaderResumeRva = kLoaderRva + 15;
constexpr char kRunnerMarker[] = "NWMARKER_9f3a7c21";
constexpr char kRunnerSource[] =
    "print(\"NWRUNNER started\")\n"
    "local rs=game:GetService(\"ReplicatedStorage\")\n"
    "local done={}\n"
    "task.spawn(function()\n"
    " while true do\n"
    "  for _,v in ipairs(rs:GetChildren()) do\n"
    "   if v:IsA(\"StringValue\") and v.Name:sub(1,9)==\"NWSource_\" and not done[v] then\n"
    "    done[v]=true\n"
    "    local ok,fn=pcall(loadstring,v.Value)\n"
    "    if ok and type(fn)==\"function\" then\n"
    "     local ok2,err=pcall(fn)\n"
    "     print(\"NWSOURCE run \"..v.Name..\" ok=\"..tostring(ok2)..\" err=\"..tostring(err))\n"
    "    else\n"
    "     print(\"NWSOURCE compile \"..v.Name..\" \"..tostring(fn))\n"
    "    end\n"
    "   end\n"
    "  end\n"
    "  task.wait(0.5)\n"
    " end\n"
    "end)\n"
    "return {}\n";

struct CodecSlot {
    uint32_t valueRva;
    uint32_t slotRva;
    bool stringView;
    uint32_t pad;
};

constexpr CodecSlot kCodecs[] = {
    { 0x1C80E30, 0x074E2CB8, false, 0 },
    { 0x1C81060, 0x074E2CA8, true,  0 },
    { 0x1C81510, 0x074E2CB0, false, 0 },
};

using CodecFn = void* (*)(void* out, const void* input, void* a3, uintptr_t a4);

struct View {
    const char* data;
    size_t size;
};

std::once_flag gInitOnce;
std::atomic<uint64_t> gCompiledCount { 0 };
std::atomic<uint64_t> gRefusedCount { 0 };
std::unordered_set<uint64_t> gTrusted;
uintptr_t gPlayerBase = 0;
std::string gEmptyString;
View gEmptyView {};
std::atomic<uint32_t> gTlsIndex { 0xFFFFFFFFu };
IMAGE_TLS_DIRECTORY64* gTlsDirectory = nullptr;
extern "C" uint64_t gCapturedR13;std::atomic<uint64_t> gTrapHits { 0 };
void* gTrapHandler = nullptr;
bool gStrictPolicy = false;

void EnsureThreadTls();
void HandleLoaderHit(void* blob, uint64_t hit);

bool WriteMsvcString(void* object, std::string_view value) {
    const auto* bytes = static_cast<const unsigned char*>(object);
    if (!NoobHook::MsvcString::Writable(bytes, NoobHook::MsvcString::kObjectSize))
        return false;
    size_t capacity = 0;
    std::memcpy(&capacity, bytes + NoobHook::MsvcString::kCapacityOffset, sizeof(capacity));
    if (value.size() > capacity || capacity > NoobHook::MsvcString::kMaxSize)
        return false;

    char* data = reinterpret_cast<char*>(const_cast<unsigned char*>(bytes));
    if (capacity >= 16)
        std::memcpy(&data, bytes, sizeof(data));
    const size_t length = value.size();
    if (!NoobHook::MsvcString::Writable(data, length + 1))
        return false;
    if (length)
        std::memcpy(data, value.data(), length);
    data[length] = '\0';
    std::memcpy(const_cast<unsigned char*>(bytes) + NoobHook::MsvcString::kSizeOffset,
                &length, sizeof(length));
    return true;
}

LONG CALLBACK LoaderTrapHandler(EXCEPTION_POINTERS* info) {
    if (!info || !info->ExceptionRecord || !info->ContextRecord)
        return EXCEPTION_CONTINUE_SEARCH;
    if (info->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP)
        return EXCEPTION_CONTINUE_SEARCH;
    if (info->ExceptionRecord->ExceptionAddress !=
        reinterpret_cast<void*>(gPlayerBase + 0x1C81E80))
        return EXCEPTION_CONTINUE_SEARCH;

    EnsureThreadTls();
    auto* context = info->ContextRecord;
    const uint64_t hit = gTrapHits.fetch_add(1, std::memory_order_relaxed);

    void HandleLoaderHit(void* blob, uint64_t hit);
    __try {
        HandleLoaderHit(reinterpret_cast<void*>(context->Rdx), hit);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }

    context->Dr6 = 0;
    context->EFlags |= 0x10000;
    return EXCEPTION_CONTINUE_EXECUTION;
}

void HandleLoaderHit(void* blob, uint64_t hit) {
    std::string_view wire;
    if (NoobHook::MsvcString::View(blob, wire) && !wire.empty()) {
        std::string raw;
        std::string_view source;
        size_t bytecodeSize = 0;
        if (NoobHook::ScriptBytecodeWire::Decode(wire, raw) &&
            (NoobHook::ClientScriptCompiler::TakesSourceFooter(raw, source, &bytecodeSize) ||
             NoobHook::ScriptSourceEmbed::Extract(raw, source))) {
            std::string bytecode;
            std::string error;
            if (NoobHook::ClientScriptCompiler::Compile(source, bytecode, error)) {
                std::string payload;
                NoobHook::ScriptBytecodeWire::EncodeRaw(bytecode, payload);
                if (WriteMsvcString(blob, payload)) {
                    if (hit < 8)
                        NoobHook::Out("CompileServerScripts719",
                                      "hwbp: compiled source=%zu -> bytecode=%zu", source.size(),
                                      bytecode.size());
                } else if (hit < 8) {
                    NoobHook::Out("CompileServerScripts719",
                                  "hwbp: compiled %zu bytes but the script string has no room",
                                  bytecode.size());
                }
            } else if (hit < 8) {
                NoobHook::Out("CompileServerScripts719", "hwbp: compile failed: %s",
                              error.c_str());
            }
        } else if (hit < 8) {
            NoobHook::Out("CompileServerScripts719",
                          "hwbp: %zu-byte script payload has no source", wire.size());
        }
    }
}

void InstallLoaderTrap() {
    if (gTrapHandler)
        return;
    gTrapHandler = AddVectoredExceptionHandler(1, LoaderTrapHandler);
    NoobHook::Out("CompileServerScripts719", "loader trap handler: %s",
                  gTrapHandler ? "registered" : "FAILED");
}

bool Trusted(std::string_view raw);

bool LooksLikeCoreScript(std::string_view source) {
    if (source.size() >= 2 && source[0] == '-' && source[1] == '-') {
        // Luau type directives and CoreScript banners ("--!nonstrict", "--!strict")
        if (source.size() >= 3 && source[2] == '!')
            return true;
    }
    return source.find("Roblox") != std::string_view::npos ||
           source.find("CoreScript") != std::string_view::npos;
}

bool BuildLocalWire(std::string_view bytecode, std::string_view source, bool raw,
                    std::string& wire) {
    std::string payload(bytecode);
    if (!NoobHook::SourceCarrier::Append(payload, source))
        return false;
    NoobHook::ScriptBytecodeWire::AppendScheme0Trailer(payload);
    if (raw) {
        NoobHook::ScriptBytecodeWire::EncodeRaw(payload, wire);
    } else if (!NoobHook::ScriptBytecodeWire::Encode(payload, wire)) {
        NoobHook::ScriptBytecodeWire::EncodeRaw(payload, wire);
    }
    return true;
}

struct LateRegion {
    uintptr_t base;
    size_t size;
};

bool LateInRegions(const std::vector<LateRegion>& regions, uintptr_t p, size_t n) {
    size_t low = 0;
    size_t high = regions.size();
    while (low < high) {
        const size_t mid = (low + high) / 2;
        if (regions[mid].base <= p)
            low = mid + 1;
        else
            high = mid;
    }
    if (!low)
        return false;
    const LateRegion& region = regions[low - 1];
    return p >= region.base && p + n <= region.base + region.size;
}

uint64_t gStartTick = 0;
std::atomic<int> gLateCompiled { 0 };
std::atomic<int> gLateRefused { 0 };

bool LateScanRange(uintptr_t regionBase, size_t regionSize, size_t scanFrom,
                   std::string_view match, const std::vector<LateRegion>& regions,
                   std::unordered_set<uintptr_t>& handled,
                   std::vector<unsigned char>& buffer) {
    for (size_t offset = scanFrom; offset < regionSize; offset += buffer.size()) {
        const size_t chunk = (std::min)(buffer.size(), regionSize - offset);
        if (chunk < 0x40)
            break;
        std::memcpy(buffer.data(), reinterpret_cast<const void*>(regionBase + offset), chunk);
        for (size_t i = 0; i + 0x20 <= chunk; i += 8) {
            uintptr_t data = 0;
            size_t size = 0, capacity = 0;
            std::memcpy(&data, buffer.data() + i, sizeof(data));
            if (data < 0x10000 || (data & 7))
                continue;
            if (!LateInRegions(regions, data, 12))
                continue;
            std::memcpy(&size, buffer.data() + i + 0x10, sizeof(size));
            std::memcpy(&capacity, buffer.data() + i + 0x18, sizeof(capacity));
            if (size < 12 || size > 0x100000u || capacity < size || capacity > 0x200000u)
                continue;
            if (!LateInRegions(regions, data, size + 1))
                continue;
            if (reinterpret_cast<const char*>(data)[size] != '\0')
                continue;
            const uintptr_t object = regionBase + offset + i;
            if (handled.count(object))
                continue;
            std::string raw;
            if (!NoobHook::ScriptBytecodeWire::Decode(
                    std::string_view(reinterpret_cast<const char*>(data), size), raw))
                continue;
            if (!match.empty() && raw.find(match) == std::string::npos)
                continue;
            static std::atomic<int> sTrustedLate { 0 };
            if (Trusted(raw)) {
                const int count = sTrustedLate.fetch_add(1, std::memory_order_relaxed);
                if (count < 8)
                    NoobHook::Out("CompileServerScripts719",
                                  "trusted wire skipped t=%.1fs: raw=%zu",
                                  (GetTickCount64() - gStartTick) / 1000.0, raw.size());
                continue;
            }

            std::string_view source;
            size_t serverBytecodeSize = 0;
            const bool sourced =
                NoobHook::ClientScriptCompiler::TakesSourceFooter(raw, source, &serverBytecodeSize) ||
                NoobHook::ScriptSourceEmbed::Extract(raw, source);

            if (LooksLikeCoreScript(source))
                continue;
            void* stringObject = reinterpret_cast<void*>(object);
            if (sourced && !source.empty()) {
                std::string bytecode;
                std::string error;
                if (NoobHook::ClientScriptCompiler::Compile(source, bytecode, error)) {
                    std::string replacement;
                    if (!BuildLocalWire(bytecode, source, false, replacement)) {
                        NoobHook::Out("CompileServerScripts719", "late payload build failed");
                        continue;
                    }
                    if (replacement.size() > capacity) {
                        std::string rawForm;
                        if (BuildLocalWire(bytecode, source, true, rawForm) &&
                            rawForm.size() <= capacity)
                            replacement = std::move(rawForm);
                    }
                    if (WriteMsvcString(stringObject, replacement)) {
                        handled.insert(object);
                        const int count = gLateCompiled.fetch_add(1);
                        const bool forceLog = source.find("NWRUNNER") != std::string_view::npos ||
                                              source.find("NWLATE") != std::string_view::npos ||
                                              source.find("NWREFUSE") != std::string_view::npos;
                        if (count < 24 || forceLog)
                            NoobHook::Out(
                                "CompileServerScripts719",
                                "late compiled t=%.1fs: obj=%p wire=%zu->%zu source=%zu "
                                "server_bytecode=%zu [%.32s]",
                                (GetTickCount64() - gStartTick) / 1000.0, stringObject, size,
                                replacement.size(), source.size(), serverBytecodeSize,
                                source.data());
                        continue;
                    }
                } else {
                    const int count = gLateCompiled.fetch_add(1);
                    if (count < 24)
                        NoobHook::Out("CompileServerScripts719", "late compile failed t=%.1fs: %s",
                                      (GetTickCount64() - gStartTick) / 1000.0, error.c_str());
                }
            }

            if (Trusted(raw))
                continue;
            if (GetEnvironmentVariableA("NOOBHOOK_REFUSE_QUEUED", nullptr, 0) == 0)
                continue;

            if (WriteMsvcString(stringObject, std::string_view())) {
                handled.insert(object);
                const int count = gLateRefused.fetch_add(1);
                if (count < 64)
                    NoobHook::Out("CompileServerScripts719",
                                  "refused queued wire t=%.1fs: obj=%p (%zu bytes, no source)",
                                  (GetTickCount64() - gStartTick) / 1000.0, stringObject, size);
            }
        }
    }
    return true;
}

bool LateScanRangeSafe(uintptr_t regionBase, size_t regionSize, size_t scanFrom,
                       std::string_view match, const std::vector<LateRegion>& regions,
                       std::unordered_set<uintptr_t>& handled,
                       std::vector<unsigned char>& buffer) {
    __try {
        return LateScanRange(regionBase, regionSize, scanFrom, match, regions, handled,
                             buffer);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void LateWirePass(std::string_view match, bool full) {
    static std::unordered_map<uintptr_t, size_t> sSeen;
    static std::unordered_set<uintptr_t> sHandled;

    std::vector<LateRegion> regions;
    SYSTEM_INFO systemInfo {};
    GetSystemInfo(&systemInfo);
    uintptr_t cursor = 0x10000;
    const uintptr_t limit = reinterpret_cast<uintptr_t>(systemInfo.lpMaximumApplicationAddress);
    while (cursor < limit) {
        MEMORY_BASIC_INFORMATION memory {};
        if (!VirtualQuery(reinterpret_cast<const void*>(cursor), &memory, sizeof(memory)))
            break;
        const uintptr_t base = reinterpret_cast<uintptr_t>(memory.BaseAddress);
        const size_t size = memory.RegionSize;
        if (!size)
            break;
        if (memory.State == MEM_COMMIT && memory.Type == MEM_PRIVATE &&
            (memory.Protect == PAGE_READWRITE || memory.Protect == PAGE_WRITECOPY ||
             memory.Protect == PAGE_EXECUTE_READWRITE))
            regions.push_back({ base, size });
        cursor = base + size;
    }
    std::sort(regions.begin(), regions.end(),
              [](const LateRegion& left, const LateRegion& right) { return left.base < right.base; });
    static std::vector<unsigned char> buffer;
    if (buffer.size() < (1u << 20))
        buffer.resize(1u << 20);

    for (auto regionIt = regions.rbegin(); regionIt != regions.rend(); ++regionIt) {
        const LateRegion& region = *regionIt;
        size_t scanFrom = 0;
        auto seen = sSeen.find(region.base);
        if (seen != sSeen.end()) {
            if (seen->second > region.size)
                seen->second = 0;
            if (!full) {
                if (seen->second >= region.size)
                    continue;
                scanFrom = seen->second & ~static_cast<size_t>(7);
            }
        }
        if (LateScanRangeSafe(region.base, region.size, scanFrom, match, regions, sHandled, buffer)) {
            sSeen[region.base] = region.size;
        } else if (seen == sSeen.end()) {
            sSeen.emplace(region.base, 0);
        }
    }
}

unsigned __stdcall LateWireThread(void* parameter) {
    const auto* match = static_cast<const std::string*>(parameter);
    NoobHook::Out("CompileServerScripts719", "late wire scan started [%s]",
                  match->empty() ? "all wires" : match->c_str());
    for (int pass = 0; pass < 1200; ++pass) {
        LateWirePass(*match, (pass % 8) == 0);
        if ((pass % 100) == 0)
            NoobHook::Out("CompileServerScripts719", "late scan p%d compiled=%d refused=%d", pass,
                          gLateCompiled.load(), gLateRefused.load());
        Sleep(pass < 300 ? 10 : 50);
    }
    NoobHook::Out("CompileServerScripts719", "late wire scan finished compiled=%d refused=%d",
                  gLateCompiled.load(), gLateRefused.load());
    return 0;
}

void StartLateWireScan() {
    static std::string sMatch;
    char match[64] = {};
    const bool enabled = GetEnvironmentVariableA("NOOBHOOK_LATE_SCAN", nullptr, 0) > 0 ||
                         GetEnvironmentVariableA("NOOBHOOK_LATE_MATCH", match, sizeof(match)) > 0;
    if (!enabled)
        return;
    sMatch = match;
    uintptr_t thread = _beginthreadex(nullptr, 0, &LateWireThread, &sMatch, 0, nullptr);
    NoobHook::Out("CompileServerScripts719", "late wire thread=%p err=%lu",
                  reinterpret_cast<void*>(thread), GetLastError());
}

constexpr uint32_t kVtableRva = 0x5FD5D08;
void* gFakeVtableStorage[130] = {};
void** const gFakeVtable = &gFakeVtableStorage[1];
using VtableAssignFn = void* (*)(void* self, void* a, void* b);
VtableAssignFn gOriginalVtableSlot = nullptr;
std::atomic<uint64_t> gVtableHits { 0 };

void* FindWireString(void* value) {
    if (!value || !NoobHook::MsvcString::Readable(value, 0x10))
        return nullptr;
    uintptr_t payload = 0;
    std::memcpy(&payload, static_cast<const unsigned char*>(value) + 8, sizeof(payload));
    if (!payload || !NoobHook::MsvcString::Readable(reinterpret_cast<const void*>(payload), 0x20))
        return nullptr;
    return reinterpret_cast<void*>(payload + 0x10);
}

int TryRewriteWireAtValue(void* value) {
    void* stringObject = FindWireString(value);
    if (!stringObject)
        return 0;
    std::string_view wire;
    if (!NoobHook::MsvcString::View(stringObject, wire) || wire.size() < 12)
        return 0;
    std::string raw;
    if (!NoobHook::ScriptBytecodeWire::Decode(wire, raw))
        return 0;
    if (Trusted(raw)) {
        static std::atomic<int> sTrustedVt { 0 };
        const int count = sTrustedVt.fetch_add(1, std::memory_order_relaxed);
        if (count < 8)
            NoobHook::Out("CompileServerScripts719", "trusted wire skipped (vtable): raw=%zu",
                          raw.size());
        return 0;
    }
    std::string_view source;
    size_t serverBytecodeSize = 0;
    if (!NoobHook::ClientScriptCompiler::TakesSourceFooter(raw, source, &serverBytecodeSize) &&
        !NoobHook::ScriptSourceEmbed::Extract(raw, source))
        return 0;
    if (LooksLikeCoreScript(source))
        return 0;
    if (source.empty()) {
        static std::atomic<int> sRefused { 0 };
        const int refused = sRefused.fetch_add(1, std::memory_order_relaxed);
        if (refused < 8)
            NoobHook::Out("CompileServerScripts719",
                          "refused %zu bytes of server bytecode (no source)", raw.size());
        return 2;
    }

    char match[64] = {};
    if (GetEnvironmentVariableA("NOOBHOOK_SRC_MATCH", match, sizeof(match)) > 0 &&
        source.find(match) == std::string_view::npos)
        return 0;

    std::string bytecode;
    std::string error;
    if (!NoobHook::ClientScriptCompiler::Compile(source, bytecode, error)) {
        NoobHook::Out("CompileServerScripts719", "wire rewrite: compile failed: %s", error.c_str());
        return 0;
    }
    std::string replacement;
    if (!BuildLocalWire(bytecode, source, false, replacement)) {
        NoobHook::Out("CompileServerScripts719", "wire rewrite: payload build failed");
        return 0;
    }
    size_t capacity = 0;
    if (NoobHook::MsvcString::Readable(stringObject, NoobHook::MsvcString::kObjectSize))
        std::memcpy(&capacity,
                    static_cast<const unsigned char*>(stringObject) +
                        NoobHook::MsvcString::kCapacityOffset,
                    sizeof(capacity));
    if (replacement.size() > capacity) {
        std::string rawForm;
        if (BuildLocalWire(bytecode, source, true, rawForm) && rawForm.size() <= capacity)
            replacement = std::move(rawForm);
    }
    if (!WriteMsvcString(stringObject, replacement)) {
        NoobHook::Out("CompileServerScripts719",
                      "wire rewrite: no room (%zu > capacity %zu) source=%zu bytecode=%zu",
                      replacement.size(), capacity, source.size(), bytecode.size());
        return 0;
    }
    char head[49] = {};
    const size_t shown = source.size() < 48 ? source.size() : 48;
    for (size_t i = 0; i < shown; ++i) {
        const unsigned char c = static_cast<unsigned char>(source[i]);
        head[i] = (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : ' ';
    }
    NoobHook::Out("CompileServerScripts719",
                  "compiled locally: source=%zu server_bytecode=%zu wire=%zu->%zu [%s]",
                  source.size(), serverBytecodeSize, wire.size(), replacement.size(), head);
    return 1;
}

extern "C" void* NoobVtableAssign(void* self, void* a, void* b) {
    const uint64_t hits = gVtableHits.fetch_add(1, std::memory_order_relaxed);
    if (hits == 0)
        NoobHook::Out("CompileServerScripts719", "vtable assign online self=%p a=%p b=%p",
                      self, a, b);
    int action = 0;
    __try {
        action = TryRewriteWireAtValue(b);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    const bool allowBytecode =
        GetEnvironmentVariableA("NOOBHOOK_ALLOW_BYTECODE", nullptr, 0) > 0;
    if (!allowBytecode && action == 2) {
        static std::atomic<int> sRefusedPolicy { 0 };
        const int count = sRefusedPolicy.fetch_add(1, std::memory_order_relaxed);
        if (count < 8)
            NoobHook::Out("CompileServerScripts719",
                          "refused server bytecode assignment #%d (no local source)", count);
        return nullptr;
    }
    if (gOriginalVtableSlot)
        return gOriginalVtableSlot(self, a, b);
    return nullptr;
}

#ifdef NOOBHOOK_HYPERION
void LoaderRewriteImpl(void* blob) {
    std::string_view wire;
    if (!NoobHook::MsvcString::View(blob, wire) || wire.empty())
        return;

    if (NoobHook::ScriptBytecodeWire::IsRawContainer(wire))
        return;

    std::string raw;
    if (!NoobHook::ScriptBytecodeWire::Decode(wire, raw))
        return;

    std::string_view source;
    size_t serverBytecodeSize = 0;
    const bool haveSource =
        NoobHook::ClientScriptCompiler::TakesSourceFooter(raw, source, &serverBytecodeSize) ||
        NoobHook::ScriptSourceEmbed::Extract(raw, source);

    std::string bytecode;
    std::string error;
    if (!haveSource || !NoobHook::ClientScriptCompiler::Compile(source, bytecode, error)) {
        std::string refusal;
        NoobHook::ScriptBytecodeWire::EncodeRaw(std::string_view("\0", 1), refusal);
        if (WriteMsvcString(blob, refusal)) {
            const uint64_t refused = gRefusedCount.fetch_add(1, std::memory_order_relaxed);
            if (refused < 16)
                NoobHook::Out("CompileServerScripts719",
                              "loader: refused %zu-byte server payload without compilable source",
                              wire.size());
        }
        return;
    }

    std::string payload;
    NoobHook::ScriptBytecodeWire::EncodeRaw(bytecode, payload);
    if (!WriteMsvcString(blob, payload)) {
        const uint64_t refused = gRefusedCount.fetch_add(1, std::memory_order_relaxed);
        if (refused < 16)
            NoobHook::Out("CompileServerScripts719",
                          "loader: compiled %zu bytes but the script string has no room",
                          bytecode.size());
        return;
    }

    const uint64_t compiled = gCompiledCount.fetch_add(1, std::memory_order_relaxed);
    if (compiled < 16)
        NoobHook::Out("CompileServerScripts719",
                      "compiled locally: source=%zu server_bytecode=%zu bytecode=%zu",
                      source.size(), serverBytecodeSize, bytecode.size());
}
#endif


bool AllocateTlsIndex() {
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&AllocateTlsIndex), &self))
        return false;
    const auto* base = reinterpret_cast<const unsigned char*>(self);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0)
        return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE)
        return false;
    const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_TLS];
    if (!directory.VirtualAddress || !directory.Size)
        return false;
    gTlsDirectory = const_cast<IMAGE_TLS_DIRECTORY64*>(
        reinterpret_cast<const IMAGE_TLS_DIRECTORY64*>(base + directory.VirtualAddress));

    const DWORD index = TlsAlloc();
    if (index == TLS_OUT_OF_INDEXES)
        return false;
    *reinterpret_cast<DWORD*>(gTlsDirectory->AddressOfIndex) = index;
    gTlsIndex.store(index, std::memory_order_release);
    return true;
}

void EnsureThreadTls() {
    uint32_t index = gTlsIndex.load(std::memory_order_acquire);
    if (index == 0xFFFFFFFFu) {
        uint32_t expected = 0xFFFFFFFFu;
        if (gTlsIndex.compare_exchange_strong(expected, 0xFFFFFFFEu,
                                             std::memory_order_acq_rel)) {
            if (!AllocateTlsIndex()) {
                gTlsIndex.store(0xFFFFFFFFu, std::memory_order_release);
                return;
            }
        } else {
            for (int spin = 0; spin < 100000 && gTlsIndex.load(std::memory_order_acquire) == 0xFFFFFFFEu; ++spin)
                YieldProcessor();
        }
        index = gTlsIndex.load(std::memory_order_acquire);
    }
    if (index == 0xFFFFFFFFu || index == 0xFFFFFFFEu || !gTlsDirectory)
        return;
    if (TlsGetValue(index) != nullptr)
        return;

    const size_t rawSize = static_cast<size_t>(
        gTlsDirectory->EndAddressOfRawData - gTlsDirectory->StartAddressOfRawData);
    const size_t total = rawSize + static_cast<size_t>(gTlsDirectory->SizeOfZeroFill);
    void* block = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, total ? total : 1);
    if (!block)
        return;
    if (rawSize)
        std::memcpy(block, reinterpret_cast<const void*>(gTlsDirectory->StartAddressOfRawData),
                    rawSize);
    TlsSetValue(index, block);
}

bool ReadView(const void* object, std::string_view& out) {    View view {};
    if (!NoobHook::MsvcString::Readable(object, sizeof(view)))
        return false;
    std::memcpy(&view, object, sizeof(view));
    if (!view.data || view.size > NoobHook::MsvcString::kMaxSize)
        return false;
    if (view.size && !NoobHook::MsvcString::Readable(view.data, view.size))
        return false;
    out = std::string_view(view.data, view.size);
    return true;
}

bool Trusted(std::string_view raw) {
    return gTrusted.contains(XXH3_64bits(raw.data(), raw.size()));
}

bool DecompressLz4(const char* source, size_t sourceSize, std::string& out, size_t outSize) {
    out.clear();
    out.reserve(outSize);
    size_t i = 0;
    while (i < sourceSize) {
        const uint8_t token = static_cast<uint8_t>(source[i++]);
        size_t literal = token >> 4;
        if (literal == 15) {
            uint8_t byte;
            do {
                if (i >= sourceSize) return false;
                byte = static_cast<uint8_t>(source[i++]);
                literal += byte;
            } while (byte == 255);
        }
        if (literal > sourceSize - i) return false;
        out.append(source + i, literal);
        i += literal;
        if (i >= sourceSize) break;
        if (sourceSize - i < 2) return false;
        const size_t offset = static_cast<uint8_t>(source[i]) |
                              (static_cast<uint8_t>(source[i + 1]) << 8);
        i += 2;
        size_t match = token & 15;
        if (match == 15) {
            uint8_t byte;
            do {
                if (i >= sourceSize) return false;
                byte = static_cast<uint8_t>(source[i++]);
                match += byte;
            } while (byte == 255);
        }
        match += 4;
        if (offset == 0 || offset > out.size() || out.size() + match > outSize) return false;
        const size_t start = out.size() - offset;
        for (size_t k = 0; k < match; ++k)
            out.push_back(out[start + k]);
    }
    return out.size() == outSize;
}

void TrustPayload(std::string_view value) {
    std::string raw;
    if (value.size() <= NoobHook::ScriptBytecodeWire::kScheme0TrailerSize + 12)
        return;
    if (!NoobHook::ScriptBytecodeWire::Decode(value, raw))
        return;
    if (!raw.empty() && raw[0] != '\0')
        gTrusted.insert(XXH3_64bits(raw.data(), raw.size()));
}

void TrustPropChunk(const std::string& body) {
    if (body.size() < 9)
        return;
    const uint32_t nameLength = NoobHook::ScriptBytecodeWire::ReadU32(body.data() + 4);
    if (nameLength > body.size() - 9)
        return;
    const uint8_t type = static_cast<uint8_t>(body[8 + nameLength]);
    if (type != 1 && type != 29)
        return;
    size_t cursor = 9 + nameLength;
    while (body.size() - cursor >= 4) {
        const uint32_t length = NoobHook::ScriptBytecodeWire::ReadU32(body.data() + cursor);
        cursor += 4;
        if (length > body.size() - cursor)
            return;
        TrustPayload(std::string_view(body.data() + cursor, length));
        cursor += length;
    }
}

bool TrustCoreScriptsFile(const std::wstring& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return false;
    const std::string data((std::istreambuf_iterator<char>(file)),
                           std::istreambuf_iterator<char>());
    if (data.size() < 32 || data.compare(0, 8, "<roblox!") != 0)
        return false;

    size_t p = 32;
    std::string body;
    while (data.size() - p >= 16) {
        const std::string_view name(data.data() + p, 4);
        const uint32_t compressed = NoobHook::ScriptBytecodeWire::ReadU32(data.data() + p + 4);
        const uint32_t uncompressed = NoobHook::ScriptBytecodeWire::ReadU32(data.data() + p + 8);
        p += 16;
        const size_t stored = compressed ? compressed : uncompressed;
        if (stored > data.size() - p)
            return false;
        const char* chunk = data.data() + p;
        p += stored;
        if (name == std::string_view("END\0", 4))
            break;
        if (name != "PROP")
            continue;

        if (!compressed) {
            body.assign(chunk, uncompressed);
        } else if (compressed >= 4 && NoobHook::ScriptBytecodeWire::ReadU32(chunk) == 0xFD2FB528u) {
            body.resize(uncompressed);
            const size_t got = ZSTD_decompress(body.data(), body.size(), chunk, compressed);
            if (ZSTD_isError(got) || got != uncompressed)
                return false;
        } else if (!DecompressLz4(chunk, compressed, body, uncompressed)) {
            return false;
        }
        TrustPropChunk(body);
    }
    return true;
}

std::wstring ExecutableDirectory() {
    wchar_t path[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring dir(path, length);
    const size_t slash = dir.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : dir.substr(0, slash + 1);
}

void LoadTrustedCoreScripts() {
    const std::wstring base = ExecutableDirectory();
    for (const wchar_t* relative : {
             L"ExtraContent\\models\\InExperience\\InExperience.rbxm",
             L"ExtraContent\\models\\UniversalApp\\UniversalApp.rbxm",
             L"content\\models\\DataModelPatch\\DataModelPatch.rbxm",
             L"ExtraContent\\models\\CrossExpVoiceDataModelPatch\\CrossExpVoiceDataModelPatch.rbxm" }) {
        if (TrustCoreScriptsFile(base + relative))
            break;
    }
    gStrictPolicy = !gTrusted.empty();
    if (GetEnvironmentVariableA("NOOBHOOK_STRICT", nullptr, 0) > 0) {
        char value[8] = {};
        if (GetEnvironmentVariableA("NOOBHOOK_STRICT", value, sizeof(value)) > 0 &&
            value[0] == '0')
            gStrictPolicy = false;
    }
    NoobHook::Out("CompileServerScripts719", "trusted %zu local CoreScript blobs (strict=%s)",
                  gTrusted.size(), gStrictPolicy ? "yes" : "no (trust file unreadable)");
}

const void* Refusal(bool stringView) {
    if (stringView)
        return new View { nullptr, 0 };
    return new std::string();
}

const void* RefuseInput(const void* input, bool stringView) {
    if (!stringView && input) {
        if (WriteMsvcString(const_cast<void*>(input), std::string_view()))
            return input;
    }
    return RefuseInput(input, stringView);
}

const void* Replacement(std::string&& wire, bool stringView) {
    constexpr uint64_t kMaxReplacements = 8192;
    if (gCompiledCount.load(std::memory_order_relaxed) >= kMaxReplacements)
        return nullptr;

    auto* owned = new std::string(std::move(wire));
    if (stringView) {
        auto* view = new View { owned->data(), owned->size() };
        return view;
    }
    return owned;
}

const void* Rewrite(const void* input, bool stringView) {
    EnsureThreadTls();
    static std::atomic<int> sCalls { 0 };
    const int call = sCalls.fetch_add(1, std::memory_order_relaxed);
    static std::atomic<bool> sCtxCaptured { false };
    if (!sCtxCaptured.exchange(true) && gCapturedR13) {
        const uintptr_t ctx = gCapturedR13;
        if (NoobHook::MsvcString::Readable(reinterpret_cast<const void*>(ctx), 0xA0)) {
            uintptr_t object = 0;
            std::memcpy(&object, reinterpret_cast<const void*>(ctx + 0x90), sizeof(object));
            if (object && NoobHook::MsvcString::Readable(reinterpret_cast<const void*>(object), 8)) {
                uintptr_t vtable = 0;
                std::memcpy(&vtable, reinterpret_cast<const void*>(object), sizeof(vtable));
                uintptr_t slot = 0;
                if (NoobHook::MsvcString::Readable(reinterpret_cast<const void*>(vtable + 0x20),
                                                    sizeof(slot)))
                    std::memcpy(&slot, reinterpret_cast<const void*>(vtable + 0x20),
                                sizeof(slot));
                char location[48] = "outside";
                if (vtable > gPlayerBase && vtable < gPlayerBase + 0x9000000)
                    std::snprintf(location, sizeof(location), "rva=0x%zX",
                                  static_cast<size_t>(vtable - gPlayerBase));
                NoobHook::Out("CompileServerScripts719",
                              "ctx capture: ctx=0x%llX obj=0x%llX vtable=0x%llX (%s) slot=0x%llX",
                              static_cast<unsigned long long>(ctx),
                              static_cast<unsigned long long>(object),
                              static_cast<unsigned long long>(vtable), location,
                              static_cast<unsigned long long>(slot));
                if (gOriginalVtableSlot && vtable == gPlayerBase + kVtableRva) {
                    void* previous = _InterlockedCompareExchangePointer(
                        reinterpret_cast<void* volatile*>(object),
                        reinterpret_cast<void*>(gFakeVtable),
                        reinterpret_cast<void*>(vtable));
                    if (previous == reinterpret_cast<void*>(vtable)) {
                        NoobHook::Out("CompileServerScripts719",
                                      "vtable redirect installed on object 0x%llX",
                                      static_cast<unsigned long long>(object));
                    }
                }
            }
        }
    }
    static std::atomic<bool> sProbeIssued { false };
    if (GetEnvironmentVariableA("NOOBHOOK_PROBE_SCRIPT", nullptr, 0) > 0 &&
        !sProbeIssued.exchange(true)) {
        std::string probe;
        std::string error;
        const char* source =
            "local rs=game:GetService(\"ReplicatedStorage\")\n"
            "local done={}\n"
            "task.spawn(function()\n"
            " while true do\n"
            "  for _,v in ipairs(rs:GetChildren()) do\n"
            "   if v:IsA(\"StringValue\") and v.Name:sub(1,9)==\"NWSource_\" and not done[v] then\n"
            "    done[v]=true\n"
            "    local ok,fn=pcall(loadstring,v.Value)\n"
            "    if ok and type(fn)==\"function\" then\n"
            "     local ok2,err=pcall(fn)\n"
            "     print(\"NWSOURCE run \"..v.Name..\" ok=\"..tostring(ok2)..\" err=\"..tostring(err))\n"
            "    else\n"
            "     print(\"NWSOURCE compile \"..v.Name..\" \"..tostring(fn))\n"
            "    end\n"
            "   end\n"
            "  end\n"
            "  task.wait(0.5)\n"
            " end\n"
            "end)\n";
        if (NoobHook::ClientScriptCompiler::Compile(source, probe, error)) {
            std::string payload;
            NoobHook::ScriptBytecodeWire::EncodeRaw(probe, payload);
            const void* replacement = Replacement(std::move(payload), stringView);
            NoobHook::Out("CompileServerScripts719", "probe script issued (%zu bytes)",
                          probe.size());
            if (replacement)
                return replacement;
        } else {
            NoobHook::Out("CompileServerScripts719", "probe compile failed: %s", error.c_str());
        }
    }
    std::call_once(gInitOnce, [] {
        gPlayerBase = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    });

    std::string_view wire;
    const bool read = stringView ? ReadView(input, wire)
                                 : NoobHook::MsvcString::View(input, wire);
    if (!read || wire.empty()) {
        if (call < 8)
            NoobHook::Out("CompileServerScripts719", "codec call %d: unreadable/empty input", call);
        return input;
    }

    std::string raw;
    bool wrapped = false;
    bool embedded = false;
    const bool rawForm = NoobHook::ScriptBytecodeWire::IsRawContainer(wire);
    std::string_view source;
    size_t serverBytecodeSize = 0;

    if (!NoobHook::ClientScriptCompiler::TakesSourceFooter(wire, source, &serverBytecodeSize)) {
        if (!NoobHook::ScriptBytecodeWire::Decode(wire, raw)) {
            if (call < 8) {
                char hex[3 * 24 + 1] = {};
                const size_t shown = wire.size() < 24 ? wire.size() : 24;
                for (size_t i = 0; i < shown; ++i)
                    std::snprintf(hex + i * 3, 4, "%02X ", static_cast<unsigned char>(wire[i]));
                NoobHook::Out("CompileServerScripts719",
                              "codec call %d: %zu-byte container did not decode [%s]", call,
                              wire.size(), hex);
            }
            return input;
        }
        wrapped = !rawForm;
        if (call < 64) {
            const size_t nws1 = raw.find("NWS1");
            NoobHook::Out("CompileServerScripts719",
                          "codec call %d: decoded %zu bytes, head=%02X %02X, nws1=%s%zu",
                          call, raw.size(), static_cast<unsigned char>(raw[0]),
                          static_cast<unsigned char>(raw[1]),
                          nws1 == std::string::npos ? "none@" : "at",
                          nws1 == std::string::npos ? 0 : nws1);
        }
        if (!NoobHook::ClientScriptCompiler::TakesSourceFooter(raw, source, &serverBytecodeSize)) {
            if (NoobHook::ScriptSourceEmbed::Extract(raw, source)) {
                embedded = true;
                serverBytecodeSize = raw.size();
            }
        }
    } else {
        raw.assign(wire);
    }

    if (!raw.empty() && Trusted(raw))
        return input;

    if (source.empty()) {
        int runnerIndex = -1;
        char indexText[8] = {};
        if (GetEnvironmentVariableA("NOOBHOOK_RUNNER_INDEX", indexText, sizeof(indexText)) > 0)
            runnerIndex = atoi(indexText);
        const bool runnerAll = GetEnvironmentVariableA("NOOBHOOK_RUNNER_ALL", nullptr, 0) > 0;
        const bool runnerTarget = runnerIndex >= 0 && call == runnerIndex;
        const bool runnerAllTarget = runnerAll && call > 0 && raw.size() >= 1024;
        if ((runnerTarget || runnerAllTarget ||
             (!raw.empty() && NoobHook::ScriptSourceEmbed::Contains(raw, kRunnerMarker)))) {
            static std::atomic<bool> sRunnerIssued { false };
            if (runnerAllTarget || !sRunnerIssued.exchange(true)) {
                std::string runner;
                std::string runnerError;
                if (NoobHook::ClientScriptCompiler::Compile(kRunnerSource, runner, runnerError)) {
                    std::string runnerPayload;
                    NoobHook::ScriptBytecodeWire::EncodeRaw(runner, runnerPayload);
                    const void* replacement = Replacement(std::move(runnerPayload), stringView);
                    if (replacement) {
                        NoobHook::Out("CompileServerScripts719",
                                      "runner payload issued at call %d (raw=%zu, runner=%zu)", call,
                                      raw.size(), runner.size());
                        return replacement;
                    }
                } else {
                    NoobHook::Out("CompileServerScripts719", "runner compile failed: %s",
                                  runnerError.c_str());
                }
            }
        }
        if (!raw.empty() && Trusted(raw))
            return input;

        const uint64_t refused = gRefusedCount.fetch_add(1, std::memory_order_relaxed);
        if (gStrictPolicy) {
            if (refused < 8 && !raw.empty()) {
                char path[MAX_PATH] = {};
                if (GetEnvironmentVariableA("TEMP", path, sizeof(path))) {
                    const std::string file = std::string(path) + "\\nw_refused_" +
                                             std::to_string(refused) + ".bin";
                    std::ofstream(path && *path ? file : "", std::ios::binary)
                        .write(raw.data(), raw.size());
                }
                NoobHook::Out("CompileServerScripts719",
                              "refused %zu bytes of untrusted server bytecode (hash=%016llX)",
                              raw.size(),
                              static_cast<unsigned long long>(XXH3_64bits(raw.data(), raw.size())));
            }
            return RefuseInput(input, stringView);
        }
        if (refused < 32)
            NoobHook::Out("CompileServerScripts719",
                          "allowed %zu bytes of unsourced bytecode (no trusted set)",
                          raw.size());
        return input;
    }

    std::string bytecode;
    std::string error;
    if (!NoobHook::ClientScriptCompiler::Compile(source, bytecode, error)) {
        const uint64_t refused = gRefusedCount.fetch_add(1, std::memory_order_relaxed);
        if (refused < 32)
            NoobHook::Out("CompileServerScripts719", "refused script: %s", error.c_str());
        return RefuseInput(input, stringView);
    }

    std::string payload;
    if (embedded) {
        payload = std::move(bytecode);
    } else {
        payload = std::move(bytecode);
        if (!NoobHook::SourceCarrier::Append(payload, source)) {
            const uint64_t refused = gRefusedCount.fetch_add(1, std::memory_order_relaxed);
            if (refused < 32)
                NoobHook::Out("CompileServerScripts719", "refused script: source too large");
            return RefuseInput(input, stringView);
        }
        NoobHook::ScriptBytecodeWire::AppendScheme0Trailer(payload);
    }

    std::string wireOut;
    if (rawForm) {
        NoobHook::ScriptBytecodeWire::EncodeRaw(payload, wireOut);
    } else if (wrapped) {
        if (!NoobHook::ScriptBytecodeWire::Encode(payload, wireOut))
            return RefuseInput(input, stringView);
    } else {
        wireOut = std::move(payload);
    }

    const uint64_t compiled = gCompiledCount.fetch_add(1, std::memory_order_relaxed);
    if (compiled < 32)
        NoobHook::Out("CompileServerScripts719",
                      "compiled locally: source=%zu server_bytecode=%zu payload=%zu",
                      source.size(), serverBytecodeSize, payload.size());

    if (!stringView && input) {
        if (WriteMsvcString(const_cast<void*>(input), wireOut))
            return input;
    }
    const void* replacement = Replacement(std::move(wireOut), stringView);
    return replacement ? replacement : RefuseInput(input, stringView);
}

extern "C" uint64_t gCapturedR13 = 0;
extern "C" void* NoobCodecStubA(void*, const void*, void*, uintptr_t);
extern "C" void* NoobCodecStubB(void*, const void*, void*, uintptr_t);
extern "C" void* NoobCodecStubC(void*, const void*, void*, uintptr_t);

extern "C" void* NoobDetourA(void* out, const void* input, void* a3, uintptr_t a4) {
    try {
        const void* use = Rewrite(input, false);
        return reinterpret_cast<CodecFn>(gPlayerBase + kCodecs[0].valueRva)(out, use, a3, a4);
    } catch (...) {
        return reinterpret_cast<CodecFn>(gPlayerBase + kCodecs[0].valueRva)(out, input, a3, a4);
    }
}

extern "C" void* NoobDetourB(void* out, const void* input, void* a3, uintptr_t a4) {
    try {
        const void* use = Rewrite(input, true);
        return reinterpret_cast<CodecFn>(gPlayerBase + kCodecs[1].valueRva)(out, use, a3, a4);
    } catch (...) {
        return reinterpret_cast<CodecFn>(gPlayerBase + kCodecs[1].valueRva)(out, input, a3, a4);
    }
}

extern "C" void* NoobDetourC(void* out, const void* input, void* a3, uintptr_t a4) {
    try {
        const void* use = Rewrite(input, false);
        return reinterpret_cast<CodecFn>(gPlayerBase + kCodecs[2].valueRva)(out, use, a3, a4);
    } catch (...) {
        return reinterpret_cast<CodecFn>(gPlayerBase + kCodecs[2].valueRva)(out, input, a3, a4);
    }
}

void* const kDetours[] = {
#ifdef NOOBHOOK_HYPERION
    reinterpret_cast<void*>(&NoobCodecStubA),
    reinterpret_cast<void*>(&NoobCodecStubB),
    reinterpret_cast<void*>(&NoobCodecStubC),
#else
    reinterpret_cast<void*>(&NoobDetourA),
    reinterpret_cast<void*>(&NoobDetourB),
    reinterpret_cast<void*>(&NoobDetourC),
#endif
};

bool IsPlayerBuild() {
    const auto* base = reinterpret_cast<const unsigned char*>(GetModuleHandleW(nullptr));
    if (!base)
        return false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0)
        return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    return nt->Signature == IMAGE_NT_SIGNATURE &&
           nt->FileHeader.TimeDateStamp == kPlayerTimeDateStamp &&
           nt->OptionalHeader.SizeOfImage == kPlayerSizeOfImage;
}

void* ReadSlot(uint32_t rva) {
    return *reinterpret_cast<void* volatile*>(gPlayerBase + rva);
}

void WriteSlot(uint32_t rva, void* value) {
    DWORD oldProtection = 0;
    void** slot = reinterpret_cast<void**>(gPlayerBase + rva);
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProtection))
        return;
    *slot = value;
    DWORD ignored = 0;
    VirtualProtect(slot, sizeof(void*), oldProtection, &ignored);
}

} // namespace

#ifdef NOOBHOOK_HYPERION
extern "C" uint64_t NoobLoaderResume = 0;
extern "C" void NoobLoaderTrampoline();

extern "C" void NoobLoaderRewrite(void* vm, void* blob, const char* name, int mode) {
    (void)vm;
    (void)name;
    (void)mode;
    EnsureThreadTls();
    LoaderRewriteImpl(blob);
}
#endif

LONG WINAPI DumpCrashFilter(EXCEPTION_POINTERS* info) {
    char temp[MAX_PATH] = {};
    if (GetEnvironmentVariableA("TEMP", temp, sizeof(temp)) > 0) {
        char path[MAX_PATH] = {};
        std::snprintf(path, sizeof(path), "%s\\nw_crash_%lu.dmp", temp, GetCurrentProcessId());
        HANDLE file = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            MINIDUMP_EXCEPTION_INFORMATION dumpInfo {};
            dumpInfo.ThreadId = GetCurrentThreadId();
            dumpInfo.ExceptionPointers = info;
            dumpInfo.ClientPointers = FALSE;
            MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file,
                              static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo |
                                                         MiniDumpWithIndirectlyReferencedMemory),
                              &dumpInfo, nullptr, nullptr);
            CloseHandle(file);
        }
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

void NoobHook::Patches::InstallCompileServerScripts719() {
    if (GetEnvironmentVariableA("NOOBHOOK_DISABLE_719", nullptr, 0) > 0) {
        Out("CompileServerScripts719", "disabled by NOOBHOOK_DISABLE_719");
        return;
    }
    static std::atomic<bool> sCrashFilterInstalled { false };
    if (!sCrashFilterInstalled.exchange(true))
        SetUnhandledExceptionFilter(DumpCrashFilter);
    EnsureThreadTls();
    gPlayerBase = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if (!ClientScriptCompiler::Available()) {
        Out("CompileServerScripts719", "disabled: hook was not built with the 0.719 Luau compiler");
        return;
    }
    if (!IsPlayerBuild()) {
        Out("CompileServerScripts719", "disabled: unsupported Player build");
        return;
    }
    if (GetEnvironmentVariableA("NOOBHOOK_NO_TRUST", nullptr, 0) == 0)
        LoadTrustedCoreScripts();

#ifdef NOOBHOOK_HYPERION
    g_HookInfo.patchCount = 0;
    for (size_t i = 0; i < _countof(kCodecs); ++i) {
        if (i >= _countof(g_HookInfo.patches))
            break;
        auto& patch = g_HookInfo.patches[i];
        strncpy_s(patch.module, "RobloxPlayerBeta.exe", sizeof(patch.module) - 1);
        patch.timeDateStamp = kPlayerTimeDateStamp;
        patch.sizeOfImage = kPlayerSizeOfImage;
        patch.slotRva = kCodecs[i].slotRva;
        patch.expectedValueRva = kCodecs[i].valueRva;
        patch.detourFunc = kDetours[i];
        std::atomic_thread_fence(std::memory_order_release);
        g_HookInfo.patchCount = static_cast<int>(i + 1);
    }
    InstallLoaderTrap();
    g_HookInfo.loader.trampoline = reinterpret_cast<void*>(&NoobLoaderTrampoline);
    g_HookInfo.loader.loaderRva = kLoaderRva;
    g_HookInfo.loader.resumeRva = kLoaderResumeRva;
    NoobLoaderResume = gPlayerBase + kLoaderResumeRva;
    if (kVtableRva) {
        for (size_t i = 0; i < 128; ++i)
            gFakeVtable[i] = *reinterpret_cast<void**>(gPlayerBase + kVtableRva + i * sizeof(void*));
        gFakeVtableStorage[0] = *reinterpret_cast<void**>(gPlayerBase + kVtableRva - sizeof(void*));
        gFakeVtable[4] = reinterpret_cast<void*>(&NoobVtableAssign);
        gOriginalVtableSlot = *reinterpret_cast<VtableAssignFn*>(gPlayerBase + kVtableRva + 0x20);
        g_HookInfo.vtable.vtableRva = kVtableRva;
        g_HookInfo.vtable.originalSlotRva = kVtableRva + 0x20;
        g_HookInfo.vtable.fakeVtable = reinterpret_cast<void*>(gFakeVtable);
        Out("CompileServerScripts719", "vtable redirect published: table=0x%X slot=0x%llX",
            kVtableRva, reinterpret_cast<unsigned long long>(gOriginalVtableSlot));
    }
    gStartTick = GetTickCount64();
    StartLateWireScan();
    Out("CompileServerScripts719", "loader trampoline=%p resume=%p", &NoobLoaderTrampoline,
        reinterpret_cast<void*>(NoobLoaderResume));
    Out("CompileServerScripts719", "published %d codec pointer patches for the injector",
        g_HookInfo.patchCount);
#else
    int installed = 0;
    for (size_t i = 0; i < _countof(kCodecs); ++i) {
        if (ReadSlot(kCodecs[i].slotRva) != reinterpret_cast<void*>(gPlayerBase + kCodecs[i].valueRva))
            continue;
        WriteSlot(kCodecs[i].slotRva, kDetours[i]);
        installed += ReadSlot(kCodecs[i].slotRva) == kDetours[i] ? 1 : 0;
    }
    Out("CompileServerScripts719", "%d/%zu codec pointers redirected", installed,
        _countof(kCodecs));
#endif
}

#else

void NoobHook::Patches::InstallCompileServerScripts719() {}

#endif
