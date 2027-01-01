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
// File: TunnelRelayHub.cpp
// Started by: Hattozo
// Started on: 12/31/2026
// Description: Binary WebSocket relay pairing host and joiner tunnel bridges. See TunnelRelayHub.h.
#include <NoobWarrior/Net/TunnelRelayHub.h>
#include <NoobWarrior/NoobWarrior.h>

#include <event2/buffer.h>
#include <event2/bufferevent.h>
#include <event2/event.h>
#include <event2/http.h>
#include <event2/ws.h>

#include <algorithm>
#include <vector>

using namespace NoobWarrior;

namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

constexpr uint8_t kTagReady = 0x00;
constexpr uint8_t kTagGameUdp = 0x02;
constexpr auto kUnpairedTimeout = 20s;
} // namespace

struct TunnelRelayHub::Endpoint {
    TunnelRelayHub *Owner { nullptr };
    std::string Token;
    bool IsHost { false };
    evws_connection *Connection { nullptr };
};

struct TunnelRelayHub::Pair {
    std::unique_ptr<Endpoint> Host;
    std::unique_ptr<Endpoint> Joiner;
    Clock::time_point CreatedAt { Clock::now() };
    bool Paired { false };
};

namespace {
void HandleWsMessage(evws_connection *, int frameType, const unsigned char *data, size_t len, void *ctx) {
    auto *endpoint = static_cast<TunnelRelayHub::Endpoint *>(ctx);
    if (endpoint != nullptr && endpoint->Owner != nullptr)
        endpoint->Owner->OnMessage(endpoint, frameType, data, len);
}

void HandleWsClose(evws_connection *, void *ctx) {
    auto *endpoint = static_cast<TunnelRelayHub::Endpoint *>(ctx);
    if (endpoint != nullptr && endpoint->Owner != nullptr) {
        endpoint->Connection = nullptr;
        endpoint->Owner->OnClose(endpoint);
    }
}

void DetachAndFree(std::unique_ptr<TunnelRelayHub::Endpoint> &endpoint) {
    if (!endpoint)
        return;
    if (endpoint->Connection != nullptr) {
        evws_connection_set_closecb(endpoint->Connection, nullptr, nullptr);
        evws_connection_free(endpoint->Connection);
        endpoint->Connection = nullptr;
    }
    endpoint.reset();
}
} // namespace

TunnelRelayHub::TunnelRelayHub(Core *core) : mCore(core) {
    if (mCore != nullptr && mCore->GetEventBase() != nullptr) {
        mSweepTimer = event_new(
            mCore->GetEventBase(), -1, EV_PERSIST,
            [](evutil_socket_t, short, void *ctx) { static_cast<TunnelRelayHub *>(ctx)->SweepStale(); },
            this);
        if (mSweepTimer != nullptr) {
            timeval interval {5, 0};
            event_add(mSweepTimer, &interval);
        }
    }
}

TunnelRelayHub::~TunnelRelayHub() {
    if (mSweepTimer != nullptr) {
        event_free(mSweepTimer);
        mSweepTimer = nullptr;
    }
    for (auto &[token, pair] : mPairs) {
        DetachAndFree(pair->Host);
        DetachAndFree(pair->Joiner);
    }
    mPairs.clear();
}

TunnelRelayHub::OpenResult TunnelRelayHub::Open(evhttp_request *req, const std::string &token,
                                                bool isHost, size_t maxPairs) {
    SweepStale();
    const size_t limit = std::clamp<size_t>(maxPairs, 1, kHardMaxPairs);

    auto it = mPairs.find(token);
    if (it == mPairs.end()) {
        if (mPairs.size() >= limit)
            return OpenResult::TooMany;
    } else {
        const auto &existingSlot = isHost ? it->second->Host : it->second->Joiner;
        if (existingSlot != nullptr)
            return OpenResult::DuplicateRole;
    }

    auto endpoint = std::make_unique<Endpoint>();
    endpoint->Owner = this;
    endpoint->Token = token;
    endpoint->IsHost = isHost;
    Endpoint *raw = endpoint.get();

    raw->Connection = evws_new_session(req, HandleWsMessage, raw, 0);
    if (raw->Connection == nullptr)
        return OpenResult::NotWebSocket;
    evws_connection_set_closecb(raw->Connection, HandleWsClose, raw);

    if (it == mPairs.end()) {
        auto pair = std::make_unique<Pair>();
        if (isHost)
            pair->Host = std::move(endpoint);
        else
            pair->Joiner = std::move(endpoint);
        mPairs.emplace(token, std::move(pair));
        return OpenResult::Opened;
    }

    Pair &pair = *it->second;
    if (isHost)
        pair.Host = std::move(endpoint);
    else
        pair.Joiner = std::move(endpoint);

    if (pair.Host && pair.Joiner && !pair.Paired) {
        pair.Paired = true;
        const char readyFrame[1] = {static_cast<char>(kTagReady)};
        if (pair.Host->Connection != nullptr)
            evws_send_binary(pair.Host->Connection, readyFrame, sizeof(readyFrame));
        if (pair.Joiner->Connection != nullptr)
            evws_send_binary(pair.Joiner->Connection, readyFrame, sizeof(readyFrame));
    }

    return OpenResult::Opened;
}

void TunnelRelayHub::OnMessage(Endpoint *sender, int frameType, const unsigned char *data, size_t len) {
    auto it = mPairs.find(sender->Token);
    if (it == mPairs.end())
        return;

    if (frameType != WS_BINARY_FRAME || len == 0 || len > kMaxFrameBytes) {
        ClosePair(sender->Token);
        return;
    }

    Pair &pair = *it->second;
    Endpoint *peer = sender->IsHost ? pair.Joiner.get() : pair.Host.get();
    if (peer == nullptr || peer->Connection == nullptr)
        return;

    bufferevent *peerBev = evws_connection_get_bufferevent(peer->Connection);
    const size_t queued = peerBev != nullptr ? evbuffer_get_length(bufferevent_get_output(peerBev)) : 0;

    // Drop unreliable UDP frames first when the peer falls behind; close only if reliable traffic stalls.
    if (data[0] == kTagGameUdp && queued >= kSoftQueueLimit)
        return;
    if (queued >= kHardQueueLimit) {
        ClosePair(sender->Token);
        return;
    }

    evws_send_binary(peer->Connection, reinterpret_cast<const char *>(data), len);
}

void TunnelRelayHub::OnClose(Endpoint *endpoint) {
    const std::string token = endpoint->Token;
    ClosePair(token);
}

void TunnelRelayHub::Close(const std::string &token) {
    ClosePair(token);
}

void TunnelRelayHub::ClosePair(const std::string &token) {
    auto it = mPairs.find(token);
    if (it == mPairs.end())
        return;
    auto pair = std::move(it->second);
    mPairs.erase(it);
    DetachAndFree(pair->Host);
    DetachAndFree(pair->Joiner);
}

void TunnelRelayHub::SweepStale() {
    const auto now = Clock::now();
    std::vector<std::string> expired;
    for (const auto &[token, pair] : mPairs) {
        if (!pair->Paired && now - pair->CreatedAt > kUnpairedTimeout)
            expired.push_back(token);
    }
    for (const std::string &token : expired)
        ClosePair(token);
}

TunnelRelayHub::Stats TunnelRelayHub::GetStats() const {
    Stats stats {};
    for (const auto &[token, pair] : mPairs) {
        if (pair->Paired)
            ++stats.ActivePairs;
        else
            ++stats.WaitingSockets;
    }
    return stats;
}
