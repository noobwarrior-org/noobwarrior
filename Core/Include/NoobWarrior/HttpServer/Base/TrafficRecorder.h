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
// File: TrafficRecorder.h
// Started by: Hattozo
// Started on: 12/11/2026
// Description: Central recorder for HTTP requests that pass through HttpServer, used by the
//              live Traffic Inspector. Bodies are capped so large binary replies cannot flood memory.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

struct evbuffer;
struct evbuffer_cb_info;
struct evhttp_request;

namespace NoobWarrior {

struct TrafficEntry {
    uint64_t Id { 0 };
    int64_t TimestampMs { 0 };        // wall-clock ms since epoch
    int64_t StartSteadyNs { 0 };      // steady_clock for latency calc
    double DurationMs { -1.0 };       // < 0 while in-flight

    std::string Method;               // GET, POST, ...
    std::string Host;                 // Host header
    std::string Uri;                  // full URI including query string
    std::string Path;                 // normalized path without query
    std::string PeerIp;
    uint16_t PeerPort { 0 };
    bool IsHttps { false };

    std::string MatchedRoute;         // e.g. "/v1/asset", "/lua/route", "<unhandled>"
    std::string HandlerKind;          // "cpp", "lua", "signal", "head", "unhandled"
    std::string Note;                 // optional annotation (e.g. "EmuDb hit", "Upstream 404", "Enricher queued")

    std::vector<std::pair<std::string, std::string>> RequestHeaders;
    std::string RequestBody;          // capped at 64 KiB
    bool RequestBodyTruncated { false };

    int StatusCode { 0 };             // 0 while pending/aborted
    std::string StatusReason;
    std::vector<std::pair<std::string, std::string>> ResponseHeaders;
    std::string ResponseBody;         // populated when available (Lua routes / annotated replies), capped at 64 KiB
    bool ResponseBodyTruncated { false };

    bool Completed { false };
    bool Aborted { false };
};

class TrafficRecorder {
public:
    static constexpr size_t kDefaultCapacity = 1000;
    static constexpr size_t kMaxBodyBytes = 64 * 1024;
    static constexpr size_t kMaxDecompressedBytes = 256 * 1024;

    explicit TrafficRecorder(size_t capacity = kDefaultCapacity);

    // Attempts to decompress gzip, deflate, or zstd payloads (using Content-Encoding or magic bytes).
    // Returns true if decompression succeeded and writes the result to *out (capped at kMaxDecompressedBytes).
    static bool DecompressBody(std::string_view body, std::string_view contentEncoding,
                               std::string *out, std::string *detectedEncoding = nullptr,
                               bool *outputTruncated = nullptr);

    void SetEnabled(bool enabled);
    bool IsEnabled() const;

    // Called at request arrival. Returns 0 if disabled.
    uint64_t BeginRequest(evhttp_request *req, const std::string &peerIp, uint16_t peerPort,
                          const std::string &path, bool isHttps = false);

    // Called once RootHandler determines which route/handler matched.
    void SetRouteMatch(evhttp_request *req, const std::string &matchedRoute, const std::string &handlerKind);

    // Optional: handlers can attach a short diagnostic note or response body preview.
    void SetNote(evhttp_request *req, const std::string &note);
    void SetResponseBody(evhttp_request *req, std::string_view body);
    void MarkAborted(evhttp_request *req, const std::string &reason = "Client disconnected");

    // Libevent callback registered via evhttp_request_set_on_complete_cb(req, &OnRequestComplete, this).
    static void OnRequestComplete(evhttp_request *req, void *arg);
    static void OnOutputBufferChanged(evbuffer *buffer, const evbuffer_cb_info *info, void *arg);

    void Clear();

    // libevent has been torn down; the request pointers in mInFlight are about to be freed.
    void ResetInFlight();

    // Thread-safe snapshot for UI polling.
    // Revision increments whenever an entry is added or updated.
    uint64_t GetRevision() const;
    std::vector<TrafficEntry> Snapshot() const;

private:
    struct InFlightEntry {
        uint64_t Id { 0 };
        evbuffer *OutputBuffer { nullptr };
    };

    void CompleteRequest(evhttp_request *req);
    void AppendOutputChunk(evbuffer *buffer, const evbuffer_cb_info *info);
    void PruneStaleInFlightLocked();
    TrafficEntry *FindEntryLocked(uint64_t id);
    uint64_t RequestIdLocked(evhttp_request *req) const;

    mutable std::mutex mMutex;
    std::atomic<bool> mEnabled { false };
    size_t mCapacity;
    uint64_t mNextId { 1 };
    uint64_t mRevision { 0 };
    std::deque<TrafficEntry> mEntries;
    std::unordered_map<evhttp_request*, InFlightEntry> mInFlight;
    std::unordered_map<evbuffer*, uint64_t> mOutputBuffers;
};

} // namespace NoobWarrior
