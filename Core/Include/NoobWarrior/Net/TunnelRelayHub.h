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
// File: TunnelRelayHub.h
// Started by: Hattozo
// Started on: 12/31/2026
// Description: Binary WebSocket relay pairing host and joiner tunnel bridges through HTTP/HTTPS proxies.
#pragma once

#include <chrono>
#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>

struct evhttp_request;
struct event;

namespace NoobWarrior {
class Core;

class TunnelRelayHub {
public:
    enum class OpenResult {
        Opened,
        // Not a valid WebSocket upgrade; libevent has already answered with 400.
        NotWebSocket,
        DuplicateRole,
        TooMany,
    };

    struct Stats {
        size_t ActivePairs { 0 };
        size_t WaitingSockets { 0 };
    };

    static constexpr size_t kHardMaxPairs = 256;
    static constexpr size_t kMaxFrameBytes = 65536 + 16;
    static constexpr size_t kSoftQueueLimit = 2 * 1024 * 1024;
    static constexpr size_t kHardQueueLimit = 4 * 1024 * 1024;

    explicit TunnelRelayHub(Core *core);
    ~TunnelRelayHub();

    // Upgrades req into a binary relay socket paired by token.
    // On Opened and NotWebSocket, libevent owns/has answered the request.
    OpenResult Open(evhttp_request *req, const std::string &token, bool isHost, size_t maxPairs = 32);

    void Close(const std::string &token);
    Stats GetStats() const;

    struct Endpoint;
    struct Pair;

    void OnMessage(Endpoint *sender, int frameType, const unsigned char *data, size_t len);
    void OnClose(Endpoint *endpoint);

private:
    void SweepStale();
    void ClosePair(const std::string &token);

    Core *mCore { nullptr };
    event *mSweepTimer { nullptr };
    std::unordered_map<std::string, std::unique_ptr<Pair>> mPairs;
};
} // namespace NoobWarrior
