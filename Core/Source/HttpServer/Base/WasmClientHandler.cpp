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
// File: WasmClientHandler.cpp
// Started by: Hattozo
// Started on: 12/8/2026
// Description: Serves installed Roblox WASM WebClient assets, worker stub, settings, and proxy.
#include <cpr/cpr.h>

#include <NoobWarrior/HttpServer/Base/WasmClientHandler.h>
#include <NoobWarrior/HttpServer/Base/HttpServer.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Log.h>

#include <event2/buffer.h>
#include <event2/http.h>
#include <nlohmann/json.hpp>
#include <openssl/rand.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string_view>
#include <thread>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

using namespace NoobWarrior;

namespace {
constexpr time_t kProxySessionTtlSecs = 6 * 3600;

const char *MimeTypeForPath(const std::filesystem::path &p) {
    std::string ext = p.extension().string();
    for (char &c : ext)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext == ".wasm") return "application/wasm";
    if (ext == ".js" || ext == ".mjs") return "text/javascript; charset=utf-8";
    if (ext == ".json") return "application/json; charset=utf-8";
    if (ext == ".txt" || ext == ".lua" || ext == ".luau") return "text/plain; charset=utf-8";
    if (ext == ".css") return "text/css; charset=utf-8";
    if (ext == ".html" || ext == ".htm") return "text/html; charset=utf-8";
    if (ext == ".xml") return "text/xml; charset=utf-8";
    if (ext == ".png") return "image/png";
    if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
    if (ext == ".gif") return "image/gif";
    if (ext == ".webp") return "image/webp";
    if (ext == ".svg") return "image/svg+xml";
    if (ext == ".ico") return "image/x-icon";
    if (ext == ".ttf") return "font/ttf";
    if (ext == ".otf") return "font/otf";
    if (ext == ".woff") return "font/woff";
    if (ext == ".woff2") return "font/woff2";
    if (ext == ".ogg") return "audio/ogg";
    if (ext == ".mp3") return "audio/mpeg";
    if (ext == ".wav") return "audio/wav";
    return "application/octet-stream";
}

void AddIsolationHeaders(evhttp_request *req) {
    evkeyvalq *headers = evhttp_request_get_output_headers(req);
    evhttp_add_header(headers, "Cross-Origin-Opener-Policy", "same-origin");
    evhttp_add_header(headers, "Cross-Origin-Embedder-Policy", "require-corp");
    evhttp_add_header(headers, "Cross-Origin-Resource-Policy", "same-origin");
}

std::string UrlDecodePath(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '%' && i + 2 < input.size()
            && std::isxdigit(static_cast<unsigned char>(input[i + 1]))
            && std::isxdigit(static_cast<unsigned char>(input[i + 2]))) {
            auto hexVal = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                return c - 'A' + 10;
            };
            out.push_back(static_cast<char>((hexVal(input[i + 1]) << 4) | hexVal(input[i + 2])));
            i += 2;
        } else {
            out.push_back(input[i]);
        }
    }
    return out;
}

std::string GenerateRandomHex(size_t numBytes) {
    std::vector<unsigned char> buf(numBytes);
    RAND_bytes(buf.data(), static_cast<int>(buf.size()));
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(numBytes * 2);
    for (unsigned char b : buf) {
        out.push_back(kHex[b >> 4]);
        out.push_back(kHex[b & 0x0F]);
    }
    return out;
}

bool ReadUleb128(const uint8_t *data, size_t len, size_t &pos, uint32_t &out) {
    uint32_t v = 0;
    unsigned shift = 0;
    while (pos < len && shift < 35) {
        const uint8_t b = data[pos++];
        v |= static_cast<uint32_t>(b & 0x7Fu) << shift;
        if ((b & 0x80u) == 0) {
            out = v;
            return true;
        }
        shift += 7;
    }
    return false;
}

std::vector<uint8_t> EncodeUleb128(uint32_t v) {
    std::vector<uint8_t> out;
    do {
        uint8_t b = static_cast<uint8_t>(v & 0x7Fu);
        v >>= 7;
        if (v != 0) b |= 0x80u;
        out.push_back(b);
    } while (v != 0);
    return out;
}

// Like AndroidRuntime/Source/Patches.cpp, Studio 0.749's LocalRcc compiles server Luau scripts
// with an NWS1 source rider instead of Roblox's scheme-1 signature. Patch WebClient.wasm's
// bytecode signature verifier into a cached copy so blobs ending with "NWS1" are accepted
// while leaving the user's installed WebClient.wasm untouched.
std::filesystem::path GetOrBuildPatchedWasm(Core *core, const std::filesystem::path &origPath) {
    if (core == nullptr)
        return origPath;

    static std::mutex sPatchMutex;
    std::lock_guard lock(sPatchMutex);

    std::error_code ec;
    const uint64_t origSize = std::filesystem::file_size(origPath, ec);
    if (ec || origSize < 64)
        return origPath;
    const auto mtime = std::filesystem::last_write_time(origPath, ec);
    if (ec)
        return origPath;

    const auto mtimeNs = std::chrono::duration_cast<std::chrono::nanoseconds>(mtime.time_since_epoch()).count();
    const std::string stamp = origPath.generic_string() + "|" + std::to_string(origSize) + "|"
        + std::to_string(static_cast<long long>(mtimeNs)) + "|v1";

    const std::filesystem::path cacheDir = core->GetUserDataDir() / NW_PATH_CACHE;
    const std::filesystem::path cachedWasm = cacheDir / "WebClient.nws1.wasm";
    const std::filesystem::path cachedMeta = cacheDir / "WebClient.nws1.meta";

    {
        std::ifstream metaIn(cachedMeta, std::ios::binary);
        std::string existingStamp;
        if (metaIn.is_open() && std::getline(metaIn, existingStamp) && existingStamp == stamp
            && std::filesystem::is_regular_file(cachedWasm, ec) && !ec) {
            return cachedWasm;
        }
    }

    std::ifstream in(origPath, std::ios::binary);
    if (!in.is_open())
        return origPath;
    std::vector<uint8_t> buf(static_cast<size_t>(origSize));
    if (!in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(origSize)))
        return origPath;
    in.close();

    if (buf.size() < 8 || std::memcmp(buf.data(), "\0asm", 4) != 0)
        return origPath;

    // Locate the Code section (id = 10).
    size_t pos = 8;
    size_t codeSecHdrPos = 0, codeSecSizeLen = 0, codeSecStart = 0, codeSecEnd = 0;
    uint32_t codeSecSize = 0;
    bool foundCode = false;
    while (pos < buf.size()) {
        const uint8_t secId = buf[pos++];
        const size_t szStart = pos;
        uint32_t sz = 0;
        if (!ReadUleb128(buf.data(), buf.size(), pos, sz))
            return origPath;
        if (pos + sz > buf.size())
            return origPath;
        if (secId == 10) {
            codeSecHdrPos = szStart;
            codeSecSizeLen = pos - szStart;
            codeSecSize = sz;
            codeSecStart = pos;
            codeSecEnd = pos + sz;
            foundCode = true;
            break;
        }
        pos += sz;
    }
    if (!foundCode)
        return origPath;

    // Unique prologue of WebClient 0.749's VerifyBytecode(a, b, blob, size, e) -> i32.
    static constexpr uint8_t kVerifyPrologue[] = {
        0x04, 0x01, 0x7b, 0x1b, 0x7f, 0x04, 0x7e, 0x01, 0x69, 0x02, 0x69,
        0x23, 0x00, 0x41, 0x80, 0x02, 0x6b, 0x22, 0x06, 0x24, 0x00,
        0x20, 0x06, 0x20, 0x04, 0x36, 0x02, 0x8c, 0x01,
        0x20, 0x06, 0x20, 0x01, 0x36, 0x02, 0x80, 0x01,
        0x20, 0x06, 0x20, 0x02, 0x36, 0x02, 0x84, 0x01,
        0x20, 0x06, 0x20, 0x03, 0x36, 0x02, 0x88, 0x01,
    };

    auto searchBegin = buf.begin() + static_cast<std::ptrdiff_t>(codeSecStart);
    auto searchEnd = buf.begin() + static_cast<std::ptrdiff_t>(codeSecEnd);
    auto hit1 = std::search(searchBegin, searchEnd, std::begin(kVerifyPrologue), std::end(kVerifyPrologue));
    if (hit1 == searchEnd) {
        core->Out("WasmClientHandler", "VerifyBytecode prologue not found in WebClient.wasm; serving unpatched");
        return origPath;
    }
    auto hit2 = std::search(hit1 + 1, searchEnd, std::begin(kVerifyPrologue), std::end(kVerifyPrologue));
    if (hit2 != searchEnd) {
        core->Out("WasmClientHandler", "VerifyBytecode prologue matched multiple times; serving unpatched");
        return origPath;
    }
    const size_t matchOff = static_cast<size_t>(hit1 - buf.begin());

    // Walk function bodies in the Code section to find the exact ULEB128 body size prefix.
    size_t q = codeSecStart;
    uint32_t funcCount = 0;
    if (!ReadUleb128(buf.data(), codeSecEnd, q, funcCount))
        return origPath;

    size_t funcSizePos = 0, funcSizeLen = 0, bodyStart = 0;
    uint32_t funcSize = 0;
    bool foundFunc = false;
    for (uint32_t i = 0; i < funcCount; ++i) {
        const size_t sPos = q;
        uint32_t bsz = 0;
        if (!ReadUleb128(buf.data(), codeSecEnd, q, bsz))
            return origPath;
        const size_t bs = q;
        if (bs + bsz > codeSecEnd)
            return origPath;
        if (bs == matchOff) {
            funcSizePos = sPos;
            funcSizeLen = bs - sPos;
            funcSize = bsz;
            bodyStart = bs;
            foundFunc = true;
            break;
        }
        q = bs + bsz;
    }
    if (!foundFunc)
        return origPath;

    // Skip the locals declaration header at the start of the function body.
    size_t lq = bodyStart;
    uint32_t nLocGroups = 0;
    if (!ReadUleb128(buf.data(), bodyStart + funcSize, lq, nLocGroups))
        return origPath;
    for (uint32_t j = 0; j < nLocGroups; ++j) {
        uint32_t cnt = 0;
        if (!ReadUleb128(buf.data(), bodyStart + funcSize, lq, cnt) || lq >= bodyStart + funcSize)
            return origPath;
        ++lq; // valtype byte
    }
    const size_t insertPos = lq;

    // Pure WASM guard: if (blob != 0 && size >= 8 && *(uint32_t*)(blob + size - 4) == "NWS1") return 0;
    static constexpr uint8_t kNws1Guard[] = {
        0x20, 0x02,                   // local.get 2 (blob)
        0x41, 0x00,                   // i32.const 0
        0x47,                         // i32.ne
        0x20, 0x03,                   // local.get 3 (size)
        0x41, 0x08,                   // i32.const 8
        0x4f,                         // i32.ge_u
        0x71,                         // i32.and
        0x04, 0x40,                   // if
          0x20, 0x02,                 //   local.get 2
          0x20, 0x03,                 //   local.get 3
          0x6a,                       //   i32.add
          0x41, 0x04,                 //   i32.const 4
          0x6b,                       //   i32.sub
          0x28, 0x00, 0x00,           //   i32.load align=0 offset=0
          0x41, 0xce, 0xae, 0xcd, 0x8a, 0x03, // i32.const 0x3153574e ("NWS1")
          0x46,                       //   i32.eq
          0x04, 0x40,                 //   if
            0x41, 0x00,               //     i32.const 0
            0x0f,                     //     return
          0x0b,                       //   end
        0x0b,                         // end
    };

    const uint32_t patchLen = static_cast<uint32_t>(sizeof(kNws1Guard));
    const std::vector<uint8_t> newFuncSizeBytes = EncodeUleb128(funcSize + patchLen);
    const int64_t sizeDelta = static_cast<int64_t>(patchLen)
        + static_cast<int64_t>(newFuncSizeBytes.size()) - static_cast<int64_t>(funcSizeLen);
    const std::vector<uint8_t> newCodeSecSizeBytes =
        EncodeUleb128(static_cast<uint32_t>(static_cast<int64_t>(codeSecSize) + sizeDelta));

    std::filesystem::create_directories(cacheDir, ec);
    const std::filesystem::path tmpWasm = cacheDir / "WebClient.nws1.wasm.tmp";
    std::ofstream out(tmpWasm, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return origPath;

    auto writeSlice = [&](size_t start, size_t end) {
        if (end > start)
            out.write(reinterpret_cast<const char*>(buf.data() + start), static_cast<std::streamsize>(end - start));
    };
    writeSlice(0, codeSecHdrPos);
    out.write(reinterpret_cast<const char*>(newCodeSecSizeBytes.data()), static_cast<std::streamsize>(newCodeSecSizeBytes.size()));
    writeSlice(codeSecHdrPos + codeSecSizeLen, funcSizePos);
    out.write(reinterpret_cast<const char*>(newFuncSizeBytes.data()), static_cast<std::streamsize>(newFuncSizeBytes.size()));
    writeSlice(funcSizePos + funcSizeLen, insertPos);
    out.write(reinterpret_cast<const char*>(kNws1Guard), static_cast<std::streamsize>(sizeof(kNws1Guard)));
    writeSlice(insertPos, buf.size());
    out.close();
    if (!out) {
        std::filesystem::remove(tmpWasm, ec);
        return origPath;
    }

    std::filesystem::rename(tmpWasm, cachedWasm, ec);
    if (ec) {
        std::filesystem::remove(tmpWasm, ec);
        return origPath;
    }

    std::ofstream metaOut(cachedMeta, std::ios::binary | std::ios::trunc);
    if (metaOut.is_open()) {
        metaOut << stamp << '\n';
        metaOut.close();
    }

    core->Out("WasmClientHandler", "Patched cached WebClient.wasm to accept NWS1 source-carrying server bytecode");
    return cachedWasm;
}

struct AsyncReply {
    evhttp_request *Req {nullptr};
    evhttp_connection *Conn {nullptr};
    bool Connected {true};

    static std::shared_ptr<AsyncReply> Begin(evhttp_request *req) {
        auto state = std::make_shared<AsyncReply>();
        state->Req = req;
        state->Conn = evhttp_request_get_connection(req);
        if (state->Conn)
            evhttp_connection_set_closecb(state->Conn, &AsyncReply::OnClose, state.get());
        return state;
    }

    bool Claim() {
        if (!Connected)
            return false;
        if (Conn)
            evhttp_connection_set_closecb(Conn, nullptr, nullptr);
        return true;
    }

    static void OnClose(evhttp_connection *, void *arg) {
        auto *self = static_cast<AsyncReply*>(arg);
        self->Connected = false;
        self->Conn = nullptr;
    }
};

void SendFile(evhttp_request *req, const std::filesystem::path &path, const char *mimeType) {
    std::error_code ec;
    const uint64_t size = std::filesystem::file_size(path, ec);
    if (ec) {
        evhttp_send_error(req, HTTP_INTERNAL, "Stat failed");
        return;
    }

    // The play page keeps these files in IndexedDB and revalidates them with this tag. Browsers keep
    // no HTTP cache for a site whose certificate they had to be told to accept, which is the usual
    // case for an emulator, so without it every join downloaded the whole client again.
    const auto modified = std::filesystem::last_write_time(path, ec).time_since_epoch().count();
    const std::string etag = "\"" + std::to_string(size) + "-" + std::to_string(static_cast<long long>(modified)) + "\"";
    if (const char *ifNoneMatch = evhttp_find_header(evhttp_request_get_input_headers(req), "If-None-Match");
        ifNoneMatch != nullptr && std::string_view(ifNoneMatch).find(etag) != std::string_view::npos) {
        AddIsolationHeaders(req);
        evhttp_add_header(evhttp_request_get_output_headers(req), "ETag", etag.c_str());
        evhttp_send_reply(req, 304, "Not Modified", nullptr);
        return;
    }

#ifdef _WIN32
    int fd = _wopen(path.c_str(), _O_RDONLY | _O_BINARY);
#else
    int fd = open(path.c_str(), O_RDONLY);
#endif
    if (fd < 0) {
        evhttp_send_error(req, HTTP_NOTFOUND, "Not Found");
        return;
    }

    evbuffer *body = evbuffer_new();
    if (evbuffer_add_file(body, fd, 0, static_cast<ev_off_t>(size)) != 0) {
        evbuffer_free(body);
        evhttp_send_error(req, HTTP_INTERNAL, "Read failed");
        return;
    }

    AddIsolationHeaders(req);
    evkeyvalq *headers = evhttp_request_get_output_headers(req);
    evhttp_add_header(headers, "Content-Type", mimeType);
    evhttp_add_header(headers, "Cache-Control", "public, max-age=3600");
    evhttp_add_header(headers, "ETag", etag.c_str());
    evhttp_send_reply(req, HTTP_OK, "OK", body);
    evbuffer_free(body);
}

constexpr const char *kWorkerStubJs = R"JS("use strict";
(function () {
    const params = new URLSearchParams(self.location.search);
    const src = params.get("src");
    const apiBase = (params.get("apiBase") || self.location.origin).replace(/\/+$/, "");
    let wtCertHashes = [];
    const initHash = params.get("wtCertHash");
    if (initHash) wtCertHashes = initHash.split(",").filter(Boolean);

    function b64ToBytes(b64) {
        const bin = atob(b64);
        const out = new Uint8Array(bin.length);
        for (let i = 0; i < bin.length; ++i) out[i] = bin.charCodeAt(i);
        return out;
    }

    function captureCertHashesFromJoinBody(text) {
        try {
            const j = JSON.parse(text);
            const cfgB64 = j && j.joinScript && j.joinScript.NetStackConfig;
            if (typeof cfgB64 === "string" && cfgB64.length > 0) {
                const cfg = JSON.parse(atob(cfgB64));
                if (Array.isArray(cfg.certHashes) && cfg.certHashes.length > 0) {
                    wtCertHashes = cfg.certHashes.filter(h => typeof h === "string" && h.length > 0);
                }
            }
        } catch (_) {}
    }

    function isRobloxHost(host) {
        if (!host) return false;
        host = host.toLowerCase();
        return host === "roblox.com"
            || host.endsWith(".roblox.com")
            || host === "rbxcdn.com"
            || host.endsWith(".rbxcdn.com")
            || host.endsWith(".robloxlabs.com");
    }

    function rewriteUrl(raw) {
        if (typeof raw !== "string") return raw;
        try {
            const u = new URL(raw, self.location.href);
            if (!isRobloxHost(u.hostname)) return raw;
            if (u.protocol === "ws:" || u.protocol === "wss:") {
                const wsProto = self.location.protocol === "https:" ? "wss:" : "ws:";
                const base = new URL(apiBase, self.location.href);
                const basePath = base.pathname.replace(/\/+$/, "");
                return wsProto + "//" + base.host + basePath + u.pathname + u.search;
            }
            return apiBase + u.pathname + u.search;
        } catch (_) {
            return raw;
        }
    }

    if (typeof self.WebTransport === "function") {
        const OrigWT = self.WebTransport;
        self.WebTransport = function (url, opts) {
            let nextOpts = opts ? Object.assign({}, opts) : {};
            const hasValidHashes = Array.isArray(nextOpts.serverCertificateHashes)
                && nextOpts.serverCertificateHashes.length > 0
                && nextOpts.serverCertificateHashes.every(h => h && h.value && h.value.byteLength === 32);
            if (!hasValidHashes && wtCertHashes.length > 0) {
                nextOpts.serverCertificateHashes = wtCertHashes.map(h => ({
                    algorithm: "sha-256",
                    value: b64ToBytes(h),
                }));
            }
            return Object.keys(nextOpts).length > 0 ? new OrigWT(url, nextOpts) : new OrigWT(url);
        };
        self.WebTransport.prototype = OrigWT.prototype;
    }

    if (typeof self.fetch === "function") {
        const origFetch = self.fetch.bind(self);
        self.fetch = function (input, init) {
            if (typeof input === "string" || input instanceof URL) {
                const origStr = String(input);
                const rewritten = rewriteUrl(origStr);
                if (rewritten !== origStr) {
                    const nextInit = Object.assign({}, init || {});
                    const hdrs = new Headers(nextInit.headers || {});
                    hdrs.set("X-NoobWarrior-Wasm", "1");
                    nextInit.headers = hdrs;
                    nextInit.credentials = "include";
                    return origFetch(rewritten, nextInit);
                }
            } else if (input instanceof Request) {
                const rewritten = rewriteUrl(input.url);
                if (rewritten !== input.url) {
                    const hdrs = new Headers(input.headers);
                    hdrs.set("X-NoobWarrior-Wasm", "1");
                    const cloned = new Request(rewritten, {
                        method: input.method,
                        headers: hdrs,
                        body: input.method !== "GET" && input.method !== "HEAD" ? input.body : undefined,
                        credentials: "include",
                    });
                    return origFetch(cloned, init);
                }
            }
            return origFetch(input, init);
        };
    }

    if (typeof self.XMLHttpRequest === "function") {
        const origOpen = self.XMLHttpRequest.prototype.open;
        const origSend = self.XMLHttpRequest.prototype.send;
        self.XMLHttpRequest.prototype.open = function (method, url, async, user, password) {
            const origStr = String(url);
            const rewritten = rewriteUrl(origStr);
            this.__nwRewritten = (rewritten !== origStr);
            this.__nwIsJoin = rewritten.includes("/join-game");
            return origOpen.call(this, method, rewritten, async !== undefined ? async : true, user, password);
        };
        self.XMLHttpRequest.prototype.send = function (body) {
            if (this.__nwRewritten) {
                try { this.setRequestHeader("X-NoobWarrior-Wasm", "1"); } catch (_) {}
                try { this.withCredentials = true; } catch (_) {}
            }
            if (this.__nwIsJoin) {
                this.addEventListener("load", () => {
                    try {
                        if (this.responseType === "arraybuffer" && this.response) {
                            captureCertHashesFromJoinBody(new TextDecoder().decode(new Uint8Array(this.response)));
                        } else if (typeof this.responseText === "string") {
                            captureCertHashesFromJoinBody(this.responseText);
                        }
                    } catch (_) {}
                });
            }
            return origSend.call(this, body);
        };
    }

    if (typeof self.WebSocket === "function") {
        const OrigWS = self.WebSocket;
        self.WebSocket = function (url, protocols) {
            const rewritten = rewriteUrl(String(url));
            return protocols !== undefined ? new OrigWS(rewritten, protocols) : new OrigWS(rewritten);
        };
        self.WebSocket.prototype = OrigWS.prototype;
        self.WebSocket.CONNECTING = OrigWS.CONNECTING;
        self.WebSocket.OPEN = OrigWS.OPEN;
        self.WebSocket.CLOSING = OrigWS.CLOSING;
        self.WebSocket.CLOSED = OrigWS.CLOSED;
    }

    if (!src) {
        throw new Error("[noobWarrior] wasm-client-stub.js missing src query parameter");
    }
    importScripts(src);
})();
)JS";
}

WasmClientHandler::WasmClientHandler(HttpServer *server) : mServer(server) {}

std::string WasmClientHandler::RegisterProxySession(const std::string &host, uint16_t port, const std::string &cookie) {
    const time_t now = std::time(nullptr);
    std::lock_guard lock(mSessionsMutex);
    for (auto it = mSessions.begin(); it != mSessions.end(); ) {
        if (now - it->second.CreatedAt > kProxySessionTtlSecs)
            it = mSessions.erase(it);
        else
            ++it;
    }
    std::string token = GenerateRandomHex(20);
    mSessions[token] = ProxySession{ host, port, cookie, now };
    return token;
}

void WasmClientHandler::OnRequest(evhttp_request *req, void *userdata) {
    if (userdata != nullptr && std::strcmp(static_cast<const char*>(userdata), "settings") == 0) {
        ServeWebClientSettings(req);
        return;
    }

    const char *rawUri = evhttp_request_get_uri(req);
    std::string uri = rawUri ? rawUri : "";
    std::string path = uri;
    std::string query;
    if (auto q = uri.find('?'); q != std::string::npos) {
        path = uri.substr(0, q);
        query = uri.substr(q + 1);
    }

    if (path == "/wasm-client-stub.js") {
        ServeWorkerStub(req);
        return;
    }

    static constexpr std::string_view kStaticPrefix = "/wasm-client/";
    if (path.rfind(kStaticPrefix, 0) == 0) {
        ServeStaticFile(req, path.substr(kStaticPrefix.size()));
        return;
    }

    static constexpr std::string_view kProxyPrefix = "/wasm-proxy/";
    if (path.rfind(kProxyPrefix, 0) == 0) {
        ServeProxyRequest(req, path.substr(kProxyPrefix.size()), query);
        return;
    }

    evhttp_send_error(req, HTTP_NOTFOUND, "Not Found");
}

void WasmClientHandler::ServeWorkerStub(evhttp_request *req) {
    AddIsolationHeaders(req);
    evkeyvalq *headers = evhttp_request_get_output_headers(req);
    evhttp_add_header(headers, "Content-Type", "text/javascript; charset=utf-8");
    evhttp_add_header(headers, "Cache-Control", "no-cache");
    evbuffer *buf = evbuffer_new();
    evbuffer_add(buf, kWorkerStubJs, std::strlen(kWorkerStubJs));
    evhttp_send_reply(req, HTTP_OK, "OK", buf);
    evbuffer_free(buf);
}

void WasmClientHandler::ServeStaticFile(evhttp_request *req, const std::string &relPath) {
    auto wasmDirOpt = mCore->GetWasmClientDir();
    if (!wasmDirOpt.has_value()) {
        evhttp_send_error(req, HTTP_NOTFOUND, "WASM client is not installed");
        return;
    }

    const std::string decoded = UrlDecodePath(relPath);
    if (decoded.empty() || decoded.find("..") != std::string::npos || decoded.find('\0') != std::string::npos) {
        evhttp_send_error(req, HTTP_BADREQUEST, "Invalid path");
        return;
    }

    std::error_code ec;
    const std::filesystem::path root = std::filesystem::weakly_canonical(*wasmDirOpt, ec);
    const std::filesystem::path target = std::filesystem::weakly_canonical(root / decoded, ec);
    if (ec) {
        evhttp_send_error(req, HTTP_NOTFOUND, "Not Found");
        return;
    }

    // Ensure resolved target stays inside root.
    auto rootStr = root.generic_string();
    auto targetStr = target.generic_string();
    if (targetStr.size() <= rootStr.size() || targetStr.compare(0, rootStr.size(), rootStr) != 0
        || targetStr[rootStr.size()] != '/') {
        evhttp_send_error(req, HTTP_BADREQUEST, "Forbidden path");
        return;
    }

    if (!std::filesystem::is_regular_file(target, ec) || ec) {
        evhttp_send_error(req, HTTP_NOTFOUND, "Not Found");
        return;
    }

    if (target.filename() != "WebClient.wasm") {
        SendFile(req, target, MimeTypeForPath(target));
        return;
    }

    auto state = AsyncReply::Begin(req);
    Core *core = mCore;
    std::thread([core, state, target]() {
        std::filesystem::path servePath = GetOrBuildPatchedWasm(core, target);
        core->RunOnEventLoop([state, servePath = std::move(servePath)]() {
            if (state->Claim())
                SendFile(state->Req, servePath, "application/wasm");
        });
    }).detach();
}

void WasmClientHandler::ServeWebClientSettings(evhttp_request *req) {
    nlohmann::json settings = { {"applicationSettings", nlohmann::json::object()} };
    if (auto wasmDirOpt = mCore->GetWasmClientDir(); wasmDirOpt.has_value()) {
        std::filesystem::path settingsPath = *wasmDirOpt / "client-settings" / "application-WebClientApp.json";
        std::ifstream in(settingsPath, std::ios::binary);
        if (in.is_open()) {
            nlohmann::json parsed = nlohmann::json::parse(in, nullptr, false);
            if (parsed.is_object() && parsed.contains("applicationSettings") && parsed["applicationSettings"].is_object())
                settings = std::move(parsed);
        }
    }

    nlohmann::json &flags = settings["applicationSettings"];
    flags["FFlagUseRbxTransportClient3"] = "True";
    flags["DFFlagDebugRbxTransportClientUseWt"] = "True";
    flags["DFFlagDebugRbxTransportUseTestKey"] = "True";
    flags["DFFlagRbxTransportAllowTokenlessConnection"] = "True";
    flags["DFFlagRbxTransportUseGameFqdn"] = "True";
    flags["DFFlagRbxTransportCertHashesInNetStackConfig2"] = "True";
    flags["FFlagRbxTransportConnectionFailureFallbackToRakNet"] = "False";
    flags["FFlagWebClientDeepLinkLaunchParams"] = "True";
    flags["FFlagWebClientRenderQueryParams"] = "True";
    // Match Android 0.749: keep packet IDs unshuffled so Studio 0.749's Replicator:SendMarker (0x84)
    // is not misrouted to the challenge parser, and use v1/v2 asset batch endpoints.
    flags["FFlagNetworkPerfTestClientAnalysis6"] = "False";
    flags["FFlagNetworkPerfTestClientAnalysis5"] = "False";
    flags["FFlagAssetProviderUseAssetDeliveryV3"] = "False";
    if (mCore != nullptr) {
        const std::string certHash = mCore->GetWebTransportCertHashBase64();
        if (!certHash.empty())
            flags["DFStringDebugRbxTransportWtCertHash"] = certHash;
    }

    const std::string body = settings.dump();
    evkeyvalq *headers = evhttp_request_get_output_headers(req);
    evhttp_add_header(headers, "Content-Type", "application/json");
    evhttp_add_header(headers, "Cross-Origin-Resource-Policy", "same-origin");
    evbuffer *reply = evbuffer_new();
    evbuffer_add(reply, body.data(), body.size());
    evhttp_send_reply(req, HTTP_OK, "OK", reply);
    evbuffer_free(reply);
}

void WasmClientHandler::ServeProxyRequest(evhttp_request *req, const std::string &rest, const std::string &query) {
    auto slash = rest.find('/');
    const std::string token = slash == std::string::npos ? rest : rest.substr(0, slash);
    const std::string targetPath = slash == std::string::npos ? "/" : rest.substr(slash);

    ProxySession session;
    {
        std::lock_guard lock(mSessionsMutex);
        auto it = mSessions.find(token);
        if (it == mSessions.end() || (std::time(nullptr) - it->second.CreatedAt > kProxySessionTtlSecs)) {
            if (it != mSessions.end()) mSessions.erase(it);
            evhttp_send_error(req, HTTP_FORBIDDEN, "Invalid or expired WASM proxy session");
            return;
        }
        session = it->second;
    }

    std::string method = "GET";
    switch (evhttp_request_get_command(req)) {
    case EVHTTP_REQ_POST:    method = "POST";    break;
    case EVHTTP_REQ_PUT:     method = "PUT";     break;
    case EVHTTP_REQ_DELETE:  method = "DELETE";  break;
    case EVHTTP_REQ_PATCH:   method = "PATCH";   break;
    case EVHTTP_REQ_OPTIONS: method = "OPTIONS"; break;
    default: break;
    }

    std::string reqBody;
    if (evbuffer *in = evhttp_request_get_input_buffer(req)) {
        size_t len = evbuffer_get_length(in);
        if (len > 0) {
            reqBody.resize(len);
            evbuffer_copyout(in, reqBody.data(), len);
        }
    }

    evkeyvalq *inHdrs = evhttp_request_get_input_headers(req);
    auto readHdr = [&](const char *k) -> std::string {
        const char *v = evhttp_find_header(inHdrs, k);
        return v ? std::string(v) : std::string();
    };
    const std::string contentType = readHdr("Content-Type");
    const std::string accept = readHdr("Accept");
    const std::string userAgent = readHdr("User-Agent");

    auto state = AsyncReply::Begin(req);

    const std::string fullTarget = targetPath + (query.empty() ? "" : ("?" + query));
    const std::string httpsUrl = "https://" + session.Host + ":" + std::to_string(session.Port) + fullTarget;
    const std::string httpUrl  = "http://"  + session.Host + ":" + std::to_string(session.Port) + fullTarget;

    Core *core = mCore;
    std::thread([core, state, session, method, reqBody, contentType, accept, userAgent, httpsUrl, httpUrl]() {
        cpr::Session cprSess;
        cprSess.SetVerifySsl(cpr::VerifySsl{false});
        cprSess.SetRedirect(cpr::Redirect{false});
        cprSess.SetTimeout(cpr::Timeout{30000});
        cprSess.SetConnectTimeout(cpr::ConnectTimeout{10000});

        cpr::Header hdrs;
        if (!contentType.empty()) hdrs["Content-Type"] = contentType;
        if (!accept.empty()) hdrs["Accept"] = accept;
        if (!userAgent.empty()) hdrs["User-Agent"] = userAgent;
        hdrs["X-NoobWarrior-Wasm"] = "1";
        if (!session.Cookie.empty())
            hdrs["Cookie"] = ".ROBLOSECURITY=" + session.Cookie;
        cprSess.SetHeader(hdrs);
        if (!reqBody.empty())
            cprSess.SetBody(cpr::Body{reqBody});

        auto doReq = [&](const std::string &url) -> cpr::Response {
            cprSess.SetUrl(cpr::Url{url});
            if (method == "POST")   return cprSess.Post();
            if (method == "PUT")    return cprSess.Put();
            if (method == "DELETE") return cprSess.Delete();
            if (method == "PATCH")  return cprSess.Patch();
            if (method == "OPTIONS") return cprSess.Options();
            return cprSess.Get();
        };

        cpr::Response resp = doReq(httpsUrl);
        if (resp.error.code != cpr::ErrorCode::OK && resp.status_code == 0) {
            resp = doReq(httpUrl);
        }

        int status = resp.status_code > 0 ? static_cast<int>(resp.status_code) : 502;
        std::string respBody = resp.status_code > 0 ? resp.text : ("Bad Gateway: " + resp.error.message);
        std::string respContentType = "application/octet-stream";
        if (auto it = resp.header.find("Content-Type"); it != resp.header.end())
            respContentType = it->second;
        else if (resp.status_code == 0)
            respContentType = "text/plain";

        core->RunOnEventLoop([state, status, respBody = std::move(respBody), respContentType = std::move(respContentType)]() {
            if (!state->Claim())
                return;
            evkeyvalq *outHdrs = evhttp_request_get_output_headers(state->Req);
            evhttp_add_header(outHdrs, "Content-Type", respContentType.c_str());
            evhttp_add_header(outHdrs, "Cross-Origin-Resource-Policy", "same-origin");
            evbuffer *buf = evbuffer_new();
            evbuffer_add(buf, respBody.data(), respBody.size());
            evhttp_send_reply(state->Req, status, nullptr, buf);
            evbuffer_free(buf);
        });
    }).detach();
}
