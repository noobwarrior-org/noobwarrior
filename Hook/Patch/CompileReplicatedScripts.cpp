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
// File: CompileReplicatedScripts.cpp
// Started by: Hattozo
// Started on: 11/30/2026
// Description: Player 0.463/0.574: compiles replicated script source locally and refuses server bytecode.
#include "Patches.h"
#include "MsvcString.h"
#include "../SourceCarrier.h"
#include "../LuauCompile/LuauCompile.h"

#include <MinHook.h>

#define XXH_INLINE_ALL
#include <xxhash.h>
#include <zstd.h>

#include <atomic>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>

#if defined(_M_IX86)
namespace {

enum class Era { P463, P574 };

struct FakeMsvcString {
    const char* data;
    char padding[16 - sizeof(char*)];
    size_t size;
    size_t capacity;
};
static_assert(sizeof(FakeMsvcString) == NoobHook::MsvcString::kObjectSize);

constexpr char kCoreScriptMagic[8] = { 0x52, 0x7A, 0x10, 0x4A, 0x5B, 0x32, 0x09, static_cast<char>(0xE0) };

Era gEra = Era::P463;
std::once_flag gInitOnce;
NoobLuauCompileFn gCompile = nullptr;
NoobLuauFreeFn gFree = nullptr;
std::unordered_set<uint64_t> gTrusted;

using Load463Fn = int (__cdecl*)(void* L, const void* blob, const char* chunkname);
Load463Fn gOrigLoad463 = nullptr;
void* gOrigLoad574 = nullptr;

uint32_t ReadU32(const char* p) {
    uint32_t v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

bool Rsb1Decode(std::string_view wire, std::string& raw) {
    if (wire.size() <= 8)
        return false;
    uint8_t key[4];
    for (int i = 0; i < 4; ++i)
        key[i] = static_cast<uint8_t>((static_cast<uint8_t>(wire[i]) ^ "RSB1"[i]) - i * 41);

    std::string plain(wire);
    for (size_t i = 0; i < plain.size(); ++i)
        plain[i] = static_cast<char>(plain[i] ^ static_cast<uint8_t>(key[i & 3] + i * 41));

    uint32_t expected;
    std::memcpy(&expected, key, sizeof(expected));
    if (XXH32(plain.data(), plain.size(), 42) != expected)
        return false;

    const uint32_t rawSize = ReadU32(plain.data() + 4);
    if (rawSize == 0) {
        raw.assign(plain, 8);
        return true;
    }
    if (rawSize > 256u * 1024u * 1024u)
        return false;
    raw.resize(rawSize);
    const size_t got = ZSTD_decompress(raw.data(), raw.size(), plain.data() + 8, plain.size() - 8);
    return !ZSTD_isError(got) && got == rawSize;
}

std::string Rsb1Encode(std::string_view raw) {
    std::string plain("RSB1", 4);
    if (gEra == Era::P463) {
        const uint32_t rawSize = static_cast<uint32_t>(raw.size());
        plain.append(reinterpret_cast<const char*>(&rawSize), sizeof(rawSize));
        const size_t bound = ZSTD_compressBound(raw.size());
        plain.resize(8 + bound);
        const size_t n = ZSTD_compress(plain.data() + 8, bound, raw.data(), raw.size(), 1);
        if (ZSTD_isError(n))
            return std::string();
        plain.resize(8 + n);
    } else {
        plain.append(4, '\0');
        plain.append(raw);
    }

    const uint32_t hash = XXH32(plain.data(), plain.size(), 42);
    uint8_t key[4];
    std::memcpy(key, &hash, sizeof(key));
    for (size_t i = 0; i < plain.size(); ++i)
        plain[i] = static_cast<char>(plain[i] ^ static_cast<uint8_t>(key[i & 3] + i * 41));
    return plain;
}

bool Lz4Block(const char* src, size_t srcSize, std::string& out, size_t outSize) {
    out.clear();
    out.reserve(outSize);
    size_t i = 0;
    while (i < srcSize) {
        const uint8_t token = static_cast<uint8_t>(src[i++]);
        size_t literal = token >> 4;
        if (literal == 15) {
            uint8_t b;
            do {
                if (i >= srcSize) return false;
                b = static_cast<uint8_t>(src[i++]);
                literal += b;
            } while (b == 255);
        }
        if (literal > srcSize - i) return false;
        out.append(src + i, literal);
        i += literal;
        if (i >= srcSize) break;
        if (srcSize - i < 2) return false;
        const size_t offset = static_cast<uint8_t>(src[i]) | (static_cast<uint8_t>(src[i + 1]) << 8);
        i += 2;
        size_t match = token & 15;
        if (match == 15) {
            uint8_t b;
            do {
                if (i >= srcSize) return false;
                b = static_cast<uint8_t>(src[i++]);
                match += b;
            } while (b == 255);
        }
        match += 4;
        if (offset == 0 || offset > out.size() || out.size() + match > outSize) return false;
        const size_t start = out.size() - offset;
        for (size_t k = 0; k < match; ++k)
            out.push_back(out[start + k]);
    }
    return out.size() == outSize;
}

void TrustValue(std::string_view value) {
    std::string raw;
    if (value.size() > sizeof(kCoreScriptMagic) &&
        std::memcmp(value.data(), kCoreScriptMagic, sizeof(kCoreScriptMagic)) == 0)
        raw.assign(value.substr(sizeof(kCoreScriptMagic)));
    else if (!Rsb1Decode(value, raw))
        return;
    if (!raw.empty() && raw[0] != '\0')
        gTrusted.insert(XXH3_64bits(raw.data(), raw.size()));
}

void TrustPropChunk(const std::string& body) {
    if (body.size() < 9)
        return;
    const uint32_t nameLength = ReadU32(body.data() + 4);
    if (nameLength > body.size() - 9)
        return;
    const uint8_t type = static_cast<uint8_t>(body[8 + nameLength]);
    if (type != 1 && type != 29)
        return;
    size_t q = 9 + nameLength;
    while (body.size() - q >= 4) {
        const uint32_t length = ReadU32(body.data() + q);
        q += 4;
        if (length > body.size() - q)
            return;
        TrustValue(std::string_view(body.data() + q, length));
        q += length;
    }
}

bool TrustCoreScripts(const std::wstring& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return false;
    const std::string data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (data.size() < 32 || data.compare(0, 8, "<roblox!") != 0)
        return false;

    size_t p = 32;
    std::string body;
    while (data.size() - p >= 16) {
        const std::string_view name(data.data() + p, 4);
        const uint32_t compressed = ReadU32(data.data() + p + 4);
        const uint32_t uncompressed = ReadU32(data.data() + p + 8);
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
        } else if (compressed >= 4 && ReadU32(chunk) == 0xFD2FB528u) {
            body.resize(uncompressed);
            const size_t got = ZSTD_decompress(body.data(), body.size(), chunk, compressed);
            if (ZSTD_isError(got) || got != uncompressed)
                return false;
        } else if (!Lz4Block(chunk, compressed, body, uncompressed)) {
            return false;
        }
        TrustPropChunk(body);
    }
    return true;
}

std::wstring Directory(HMODULE module) {
    wchar_t path[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(module, path, MAX_PATH);
    std::wstring dir(path, n);
    const size_t slash = dir.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : dir.substr(0, slash + 1);
}

void Initialize() {
    const std::wstring exeDir = Directory(nullptr);
    bool loaded = false;
    for (const wchar_t* relative : { L"content\\models\\DataModelPatch\\DataModelPatch.rbxm",
                                     L"ExtraContent\\models\\DataModelPatch\\DataModelPatch.rbxm" }) {
        if (TrustCoreScripts(exeDir + relative)) {
            loaded = true;
            break;
        }
    }
    NoobHook::Out("CompileReplicatedScripts", "Trusted %zu local CoreScript bytecode blobs%s",
                  gTrusted.size(), loaded ? "" : " (DataModelPatch.rbxm unreadable)");

    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&Initialize), &self);
    const std::wstring sidecar = Directory(self) +
        (gEra == Era::P463 ? L"noobhook_x86_luau_0463.dll" : L"noobhook_x86_luau_0574.dll");
    HMODULE compiler = LoadLibraryW(sidecar.c_str());
    if (compiler) {
        gCompile = reinterpret_cast<NoobLuauCompileFn>(GetProcAddress(compiler, "NoobLuauCompile"));
        gFree = reinterpret_cast<NoobLuauFreeFn>(GetProcAddress(compiler, "NoobLuauFree"));
    }
    NoobHook::Out("CompileReplicatedScripts", "Compiler %ls: %s", sidecar.c_str(),
                  gCompile && gFree ? "loaded" : "MISSING (replicated scripts will be refused)");
}

void DumpPair(const char* chunkname, std::string_view server, std::string_view source, std::string_view local) {
    char dir[MAX_PATH] = {};
    if (!GetEnvironmentVariableA("NOOBHOOK_DUMP_DIR", dir, sizeof(dir)))
        return;
    static std::atomic<int> counter { 0 };
    const int n = counter.fetch_add(1);
    const std::string base = std::string(dir) + "\\" + std::to_string(n);
    std::ofstream(base + ".name.txt", std::ios::binary) << (chunkname ? chunkname : "?");
    std::ofstream(base + ".server.bin", std::ios::binary).write(server.data(), server.size());
    std::ofstream(base + ".local.bin", std::ios::binary).write(local.data(), local.size());
    std::ofstream(base + ".lua", std::ios::binary).write(source.data(), source.size());
}

std::string Refusal(const char* reason) {
    return Rsb1Encode(std::string("\0", 1) + reason);
}

bool Rewrite(const void* blob, const char* chunkname, std::string& replacement) {
    std::call_once(gInitOnce, Initialize);

    std::string_view wire;
    if (!NoobHook::MsvcString::View(blob, wire) || wire.empty())
        return false;

    std::string raw;
    if (!Rsb1Decode(wire, raw)) {
        replacement = Refusal("noobWarrior: refused undecodable script bytecode");
        return true;
    }

    std::string_view source;
    size_t serverBytecodeSize = 0;
    if (NoobHook::SourceCarrier::Extract(raw.data(), raw.size(), source, &serverBytecodeSize)) {
        char* bytecode = nullptr;
        size_t bytecodeSize = 0;
        const int status = gCompile ? gCompile(source.data(), source.size(), &bytecode, &bytecodeSize)
                                    : NOOB_LUAU_COMPILE_INTERNAL_ERROR;
        DumpPair(chunkname, std::string_view(raw.data(), serverBytecodeSize), source,
                 std::string_view(bytecode ? bytecode : "", bytecodeSize));
        if (status == NOOB_LUAU_COMPILE_INTERNAL_ERROR) {
            replacement = Refusal("noobWarrior: could not compile script source locally");
        } else {
            replacement = Rsb1Encode(std::string_view(bytecode, bytecodeSize));
        }
        NoobHook::Out("CompileReplicatedScripts", "Compiled %s locally (source %zu bytes, status %d)",
                      chunkname ? chunkname : "?", source.size(), status);
        if (bytecode)
            gFree(bytecode);
        if (replacement.empty())
            replacement = Refusal("noobWarrior: could not package locally compiled script");
        return true;
    }

    if (gTrusted.contains(XXH3_64bits(raw.data(), raw.size())))
        return false;

    NoobHook::Out("CompileReplicatedScripts", "Refused bytecode without source (%s, %zu bytes)",
                  chunkname ? chunkname : "?", raw.size());
    replacement = Refusal("noobWarrior: refused server bytecode that carries no source");
    return true;
}

FakeMsvcString MakeString(const std::string& bytes) {
    FakeMsvcString s {};
    s.data = bytes.data();
    s.size = bytes.size();
    s.capacity = bytes.size() < 16 ? 16 : bytes.size();
    return s;
}

int __cdecl Load463Hook(void* L, const void* blob, const char* chunkname) {
    std::string replacement;
    if (!Rewrite(blob, chunkname, replacement))
        return gOrigLoad463(L, blob, chunkname);
    FakeMsvcString s = MakeString(replacement);
    return gOrigLoad463(L, &s, chunkname);
}

__declspec(naked) int __cdecl CallOrigLoad574(void* L, const void* blob, const char* chunkname, int env) {
    __asm {
        mov ecx, [esp + 4]
        mov edx, [esp + 8]
        push dword ptr [esp + 16]
        push dword ptr [esp + 16]
        call dword ptr [gOrigLoad574]
        add esp, 8
        ret
    }
}

int __cdecl Load574Impl(void* L, const void* blob, const char* chunkname, int env) {
    std::string replacement;
    if (!Rewrite(blob, chunkname, replacement))
        return CallOrigLoad574(L, blob, chunkname, env);
    FakeMsvcString s = MakeString(replacement);
    return CallOrigLoad574(L, &s, chunkname, env);
}

__declspec(naked) void Load574Hook() {
    __asm {
        push dword ptr [esp + 8]
        push dword ptr [esp + 8]
        push edx
        push ecx
        call Load574Impl
        add esp, 16
        ret
    }
}

bool IsPlayer() {
    char path[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    const char* name = strrchr(path, '\\');
    return _stricmp(name ? name + 1 : path, "RobloxPlayerBeta.exe") == 0;
}

} // namespace

void NoobHook::Patches::InstallCompileReplicatedScripts() {
    if (!IsPlayer())
        return;

    auto load463 = hook::pattern(
        "55 8B EC 6A FF 68 ? ? ? ? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 ? ? ? ? 00 00 "
        "8B 4D 0C 53 56 57 8B 41 10");
    auto load574 = hook::pattern(
        "53 8B DC 83 EC 08 83 E4 F8 83 C4 04 55 8B 6B 04 89 6C 24 04 8B EC 6A FF 68 ? ? ? ? "
        "64 A1 00 00 00 00 50 64 89 25 00 00 00 00 51 53 81 EC B0 07 00 00 53 56 57 C7 45 FC "
        "00 00 00 00 8B F9 8B 42 10 89 65 F0 89 7D 88 85 C0 75 1E");

    void* target = nullptr;
    void* detour = nullptr;
    void** original = nullptr;
    if (load463.size() == 1 && load574.size() == 0) {
        gEra = Era::P463;
        target = load463.get_first<void>();
        detour = reinterpret_cast<void*>(&Load463Hook);
        original = reinterpret_cast<void**>(&gOrigLoad463);
    } else if (load574.size() == 1 && load463.size() == 0) {
        gEra = Era::P574;
        target = load574.get_first<void>();
        detour = reinterpret_cast<void*>(&Load574Hook);
        original = &gOrigLoad574;
    } else {
        Out("CompileReplicatedScripts", "Unsupported Player build (463=%zu, 574=%zu) -- "
            "server bytecode is NOT being checked", load463.size(), load574.size());
        return;
    }

    const MH_STATUS init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
        Out("CompileReplicatedScripts", "MH_Initialize failed: %d", static_cast<int>(init));
        return;
    }
    MH_STATUS st = MH_CreateHook(target, detour, original);
    if (st == MH_OK)
        st = MH_EnableHook(target);
    Out("CompileReplicatedScripts", "Player %s script loader @ %p hook: %s",
        gEra == Era::P463 ? "0.463" : "0.574", target, st == MH_OK ? "ok" : "FAILED");
}
#else
void NoobHook::Patches::InstallCompileReplicatedScripts() {}
#endif
