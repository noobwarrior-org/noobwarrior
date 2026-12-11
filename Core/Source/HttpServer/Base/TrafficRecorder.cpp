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
// File: TrafficRecorder.cpp
// Started by: Hattozo
// Started on: 12/11/2026
// Description: Central recorder for HTTP requests that pass through HttpServer.
#include <NoobWarrior/HttpServer/Base/TrafficRecorder.h>

#include <event2/buffer.h>
#include <event2/event.h>
#include <event2/http.h>
#include <event2/keyvalq_struct.h>

#include <zlib.h>
#include <zstd.h>

#include <algorithm>
#include <cctype>
#include <chrono>

using namespace NoobWarrior;

static std::string MethodName(evhttp_cmd_type method) {
    switch (method) {
    case EVHTTP_REQ_POST:    return "POST";
    case EVHTTP_REQ_HEAD:    return "HEAD";
    case EVHTTP_REQ_PUT:     return "PUT";
    case EVHTTP_REQ_DELETE:  return "DELETE";
    case EVHTTP_REQ_OPTIONS: return "OPTIONS";
    case EVHTTP_REQ_PATCH:   return "PATCH";
    case EVHTTP_REQ_GET:
    default:                 return "GET";
    }
}

static void CopyHeaders(evkeyvalq *headers, std::vector<std::pair<std::string, std::string>> &out) {
    if (headers == nullptr)
        return;
    for (evkeyval *header = headers->tqh_first; header != nullptr; header = header->next.tqe_next) {
        out.emplace_back(header->key != nullptr ? header->key : "",
                         header->value != nullptr ? header->value : "");
    }
}

TrafficRecorder::TrafficRecorder(size_t capacity) : mCapacity(std::max<size_t>(capacity, 1)) {

}

namespace {
std::string ToLowerAscii(std::string_view sv) {
    std::string out(sv);
    for (char &c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool InflateZlib(std::string_view input, int windowBits, std::string *out, bool *truncated) {
    z_stream strm {};
    if (inflateInit2(&strm, windowBits) != Z_OK)
        return false;

    strm.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(input.data()));
    strm.avail_in = static_cast<uInt>(input.size());

    out->clear();
    if (truncated != nullptr)
        *truncated = false;

    char chunk[16384];
    int ret = Z_OK;
    while (ret == Z_OK) {
        strm.next_out = reinterpret_cast<Bytef *>(chunk);
        strm.avail_out = sizeof(chunk);
        ret = inflate(&strm, Z_NO_FLUSH);
        if (ret != Z_OK && ret != Z_STREAM_END) {
            inflateEnd(&strm);
            out->clear();
            return false;
        }
        const size_t produced = sizeof(chunk) - strm.avail_out;
        if (produced > 0) {
            if (out->size() + produced > TrafficRecorder::kMaxDecompressedBytes) {
                const size_t take = TrafficRecorder::kMaxDecompressedBytes - out->size();
                out->append(chunk, take);
                if (truncated != nullptr)
                    *truncated = true;
                inflateEnd(&strm);
                return true;
            }
            out->append(chunk, produced);
        }
    }

    inflateEnd(&strm);
    return ret == Z_STREAM_END && !out->empty();
}

bool DecompressZstd(std::string_view input, std::string *out, bool *truncated) {
    ZSTD_DStream *dstream = ZSTD_createDStream();
    if (dstream == nullptr)
        return false;

    const size_t initRes = ZSTD_initDStream(dstream);
    if (ZSTD_isError(initRes)) {
        ZSTD_freeDStream(dstream);
        return false;
    }

    ZSTD_inBuffer inBuf { input.data(), input.size(), 0 };
    out->clear();
    if (truncated != nullptr)
        *truncated = false;

    char chunk[16384];
    size_t lastRet = 0;
    while (inBuf.pos < inBuf.size) {
        ZSTD_outBuffer outBuf { chunk, sizeof(chunk), 0 };
        lastRet = ZSTD_decompressStream(dstream, &outBuf, &inBuf);
        if (ZSTD_isError(lastRet)) {
            ZSTD_freeDStream(dstream);
            out->clear();
            return false;
        }
        if (outBuf.pos > 0) {
            if (out->size() + outBuf.pos > TrafficRecorder::kMaxDecompressedBytes) {
                const size_t take = TrafficRecorder::kMaxDecompressedBytes - out->size();
                out->append(chunk, take);
                if (truncated != nullptr)
                    *truncated = true;
                ZSTD_freeDStream(dstream);
                return true;
            }
            out->append(chunk, outBuf.pos);
        }
        if (lastRet == 0)
            break;
    }

    ZSTD_freeDStream(dstream);
    return !out->empty();
}
} // namespace

bool TrafficRecorder::DecompressBody(std::string_view body, std::string_view contentEncoding,
                                     std::string *out, std::string *detectedEncoding,
                                     bool *outputTruncated) {
    if (body.size() < 2 || out == nullptr)
        return false;

    const std::string enc = ToLowerAscii(contentEncoding);
    const unsigned char b0 = static_cast<unsigned char>(body[0]);
    const unsigned char b1 = static_cast<unsigned char>(body[1]);
    const bool gzipMagic = (b0 == 0x1F && b1 == 0x8B);
    const bool zstdMagic = (body.size() >= 4 && b0 == 0x28 && b1 == 0xB5 &&
                            static_cast<unsigned char>(body[2]) == 0x2F &&
                            static_cast<unsigned char>(body[3]) == 0xFD);

    if (enc.find("zstd") != std::string::npos || zstdMagic) {
        if (DecompressZstd(body, out, outputTruncated)) {
            if (detectedEncoding != nullptr)
                *detectedEncoding = "zstd";
            return true;
        }
    }

    if (enc.find("gzip") != std::string::npos || gzipMagic) {
        if (InflateZlib(body, 16 + MAX_WBITS, out, outputTruncated)) {
            if (detectedEncoding != nullptr)
                *detectedEncoding = "gzip";
            return true;
        }
    }

    if (enc.find("deflate") != std::string::npos) {
        if (InflateZlib(body, MAX_WBITS, out, outputTruncated) ||
            InflateZlib(body, -MAX_WBITS, out, outputTruncated)) {
            if (detectedEncoding != nullptr)
                *detectedEncoding = "deflate";
            return true;
        }
    }

    return false;
}

void TrafficRecorder::SetEnabled(bool enabled) {
    mEnabled.store(enabled);
}

bool TrafficRecorder::IsEnabled() const {
    return mEnabled.load();
}

uint64_t TrafficRecorder::BeginRequest(evhttp_request *req, const std::string &peerIp, uint16_t peerPort,
                                       const std::string &path, bool isHttps) {
    if (!mEnabled.load() || req == nullptr)
        return 0;

    TrafficEntry entry;
    entry.TimestampMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    entry.StartSteadyNs = std::chrono::steady_clock::now().time_since_epoch().count();
    entry.Method = MethodName(evhttp_request_get_command(req));
    entry.Path = path;
    entry.PeerIp = peerIp;
    entry.PeerPort = peerPort;
    entry.IsHttps = isHttps;

    if (const char *uri = evhttp_request_get_uri(req); uri != nullptr)
        entry.Uri = uri;
    if (evkeyvalq *headers = evhttp_request_get_input_headers(req); headers != nullptr) {
        if (const char *host = evhttp_find_header(headers, "Host"); host != nullptr)
            entry.Host = host;
        CopyHeaders(headers, entry.RequestHeaders);
    }

    // Copy, never remove: downstream handlers still need the request body.
    if (evbuffer *input = evhttp_request_get_input_buffer(req); input != nullptr) {
        const size_t length = evbuffer_get_length(input);
        const size_t copyLength = std::min(length, kMaxBodyBytes);
        entry.RequestBody.resize(copyLength);
        if (copyLength > 0 && entry.RequestBody.data() != nullptr)
            evbuffer_copyout(input, entry.RequestBody.data(), copyLength);
        entry.RequestBodyTruncated = length > kMaxBodyBytes;
    }

    evbuffer *outBuf = evhttp_request_get_output_buffer(req);

    std::lock_guard<std::mutex> lock(mMutex);
    entry.Id = mNextId++;
    mInFlight[req] = { entry.Id, outBuf };
    if (outBuf != nullptr) {
        mOutputBuffers[outBuf] = entry.Id;
        evbuffer_add_cb(outBuf, &TrafficRecorder::OnOutputBufferChanged, this);
    }
    mEntries.push_back(std::move(entry));
    PruneStaleInFlightLocked();
    ++mRevision;
    return mEntries.back().Id;
}

void TrafficRecorder::SetRouteMatch(evhttp_request *req, const std::string &matchedRoute,
                                    const std::string &handlerKind) {
    if (!mEnabled.load())
        return;
    std::lock_guard<std::mutex> lock(mMutex);
    TrafficEntry *entry = FindEntryLocked(RequestIdLocked(req));
    if (entry == nullptr)
        return;
    if (entry->MatchedRoute == matchedRoute && entry->HandlerKind == handlerKind)
        return;
    entry->MatchedRoute = matchedRoute;
    entry->HandlerKind = handlerKind;
    ++mRevision;
}

void TrafficRecorder::SetNote(evhttp_request *req, const std::string &note) {
    if (!mEnabled.load() || note.empty())
        return;
    std::lock_guard<std::mutex> lock(mMutex);
    TrafficEntry *entry = FindEntryLocked(RequestIdLocked(req));
    if (entry == nullptr)
        return;
    if (entry->Note == note)
        return;
    if (!entry->Note.empty()) {
        if (entry->Note.find(note) != std::string::npos)
            return;
        entry->Note += " | ";
    }
    entry->Note += note;
    ++mRevision;
}

void TrafficRecorder::SetResponseBody(evhttp_request *req, std::string_view body) {
    if (!mEnabled.load())
        return;
    std::lock_guard<std::mutex> lock(mMutex);
    TrafficEntry *entry = FindEntryLocked(RequestIdLocked(req));
    if (entry == nullptr)
        return;
    const size_t copyLength = std::min(body.size(), kMaxBodyBytes);
    if (copyLength > 0 && body.data() != nullptr)
        entry->ResponseBody.assign(body.data(), copyLength);
    else
        entry->ResponseBody.clear();
    entry->ResponseBodyTruncated = body.size() > kMaxBodyBytes;
    ++mRevision;
}

void TrafficRecorder::MarkAborted(evhttp_request *req, const std::string &reason) {
    if (req == nullptr)
        return;
    std::lock_guard<std::mutex> lock(mMutex);
    auto inFlight = mInFlight.find(req);
    if (inFlight == mInFlight.end())
        return;
    const uint64_t id = inFlight->second.Id;
    if (inFlight->second.OutputBuffer != nullptr)
        mOutputBuffers.erase(inFlight->second.OutputBuffer);
    mInFlight.erase(inFlight);

    TrafficEntry *entry = FindEntryLocked(id);
    if (entry == nullptr)
        return;

    const int64_t now = std::chrono::steady_clock::now().time_since_epoch().count();
    entry->DurationMs = static_cast<double>(now - entry->StartSteadyNs) / 1'000'000.0;
    entry->Completed = true;
    entry->Aborted = true;
    if (!reason.empty() && entry->Note.find(reason) == std::string::npos) {
        if (!entry->Note.empty())
            entry->Note += " | ";
        entry->Note += reason;
    }
    ++mRevision;
}

void TrafficRecorder::OnRequestComplete(evhttp_request *req, void *arg) {
    if (arg == nullptr)
        return;
    static_cast<TrafficRecorder*>(arg)->CompleteRequest(req);
}

void TrafficRecorder::OnOutputBufferChanged(evbuffer *buffer, const evbuffer_cb_info *info, void *arg) {
    if (arg == nullptr || buffer == nullptr || info == nullptr || info->n_added == 0)
        return;
    static_cast<TrafficRecorder*>(arg)->AppendOutputChunk(buffer, info);
}

void TrafficRecorder::AppendOutputChunk(evbuffer *buffer, const evbuffer_cb_info *info) {
    std::lock_guard<std::mutex> lock(mMutex);
    auto it = mOutputBuffers.find(buffer);
    if (it == mOutputBuffers.end())
        return;

    TrafficEntry *entry = FindEntryLocked(it->second);
    if (entry == nullptr)
        return;

    if (entry->ResponseBody.size() >= kMaxBodyBytes) {
        if (!entry->ResponseBodyTruncated) {
            entry->ResponseBodyTruncated = true;
            ++mRevision;
        }
        return;
    }

    const size_t bufLen = evbuffer_get_length(buffer);
    const size_t added = info->n_added;
    const size_t startOffset = bufLen >= added ? bufLen - added : 0;
    const size_t remaining = kMaxBodyBytes - entry->ResponseBody.size();
    const size_t toCopy = std::min(added, remaining);

    if (toCopy > 0) {
        evbuffer_ptr ptr;
        if (evbuffer_ptr_set(buffer, &ptr, startOffset, EVBUFFER_PTR_SET) == 0) {
            const size_t oldSize = entry->ResponseBody.size();
            entry->ResponseBody.resize(oldSize + toCopy);
            const ev_ssize_t copied = evbuffer_copyout_from(buffer, &ptr, entry->ResponseBody.data() + oldSize, toCopy);
            if (copied >= 0)
                entry->ResponseBody.resize(oldSize + static_cast<size_t>(copied));
            else
                entry->ResponseBody.resize(oldSize);
        }
    }
    if (added > remaining)
        entry->ResponseBodyTruncated = true;
    ++mRevision;
}

void TrafficRecorder::CompleteRequest(evhttp_request *req) {
    std::lock_guard<std::mutex> lock(mMutex);
    auto inFlight = mInFlight.find(req);
    if (inFlight == mInFlight.end())
        return;
    const uint64_t id = inFlight->second.Id;
    if (inFlight->second.OutputBuffer != nullptr)
        mOutputBuffers.erase(inFlight->second.OutputBuffer);
    mInFlight.erase(inFlight);

    TrafficEntry *entry = FindEntryLocked(id);
    if (entry == nullptr)
        return;

    entry->StatusCode = evhttp_request_get_response_code(req);
    if (const char *reason = evhttp_request_get_response_code_line(req); reason != nullptr)
        entry->StatusReason = reason;
    if (evkeyvalq *headers = evhttp_request_get_output_headers(req); headers != nullptr)
        CopyHeaders(headers, entry->ResponseHeaders);

    const int64_t now = std::chrono::steady_clock::now().time_since_epoch().count();
    entry->DurationMs = static_cast<double>(now - entry->StartSteadyNs) / 1'000'000.0;
    entry->Completed = true;
    ++mRevision;
}

void TrafficRecorder::Clear() {
    std::lock_guard<std::mutex> lock(mMutex);
    mEntries.clear();
    mInFlight.clear();
    mOutputBuffers.clear();
    ++mRevision;
}

void TrafficRecorder::ResetInFlight() {
    std::lock_guard<std::mutex> lock(mMutex);
    mInFlight.clear();
    mOutputBuffers.clear();
}

uint64_t TrafficRecorder::GetRevision() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return mRevision;
}

std::vector<TrafficEntry> TrafficRecorder::Snapshot() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return std::vector<TrafficEntry>(mEntries.begin(), mEntries.end());
}

void TrafficRecorder::PruneStaleInFlightLocked() {
    if (mEntries.size() <= mCapacity)
        return;

    while (mEntries.size() > mCapacity)
        mEntries.pop_front();

    // Anything older than the oldest retained entry has been evicted. If its request never
    // completed (aborted connection, WebSocket upgrade) it would otherwise stay in the map.
    const uint64_t oldestRetained = mEntries.empty() ? mNextId : mEntries.front().Id;
    for (auto it = mInFlight.begin(); it != mInFlight.end();) {
        if (it->second.Id < oldestRetained) {
            if (it->second.OutputBuffer != nullptr)
                mOutputBuffers.erase(it->second.OutputBuffer);
            it = mInFlight.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = mOutputBuffers.begin(); it != mOutputBuffers.end();) {
        if (it->second < oldestRetained)
            it = mOutputBuffers.erase(it);
        else
            ++it;
    }
}

TrafficEntry *TrafficRecorder::FindEntryLocked(uint64_t id) {
    if (id == 0 || mEntries.empty())
        return nullptr;
    const uint64_t firstId = mEntries.front().Id;
    if (id < firstId)
        return nullptr;
    const uint64_t offset = id - firstId;
    if (offset >= mEntries.size())
        return nullptr;
    return &mEntries[static_cast<size_t>(offset)];
}

uint64_t TrafficRecorder::RequestIdLocked(evhttp_request *req) const {
    auto it = mInFlight.find(req);
    return it == mInFlight.end() ? 0 : it->second.Id;
}
