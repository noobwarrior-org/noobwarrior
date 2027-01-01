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
// File: StunTurnServer.h
// Started by: Hattozo
// Started on: 12/31/2026
// Description: Reusable libjuice-backed STUN/TURN server shared by voice chat and master tunnels.
#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct juice_server;

namespace NoobWarrior {
class StunTurnServer {
public:
    struct Config {
        std::string BindHost;
        std::string AdvertisedHost;
        uint16_t Port { 3478 };
        uint16_t RelayPortBegin { 49160 };
        uint16_t RelayPortEnd { 49200 };
        int MaxAllocations { 64 };
        int MaxPeers { 64 };
        std::string Realm { "noobWarrior" };
        bool AllowLegacyLanCreds { false };
        bool InstallDefaultLogger { true };
    };

    struct TurnCredentials {
        std::string Username;
        std::string Password;
        int TtlSeconds { 0 };
        std::vector<std::string> IceUris;
    };

    struct Stats {
        bool Running { false };
        uint16_t Port { 0 };
        size_t ActiveCredentials { 0 };
    };

    StunTurnServer() = default;
    StunTurnServer(const StunTurnServer &) = delete;
    StunTurnServer &operator=(const StunTurnServer &) = delete;
    ~StunTurnServer() { Stop(); }

    bool Start(const Config &config);
    void Stop();

    bool IsRunning() const { return mServer != nullptr; }

    std::optional<TurnCredentials> IssueCredentials(int ttlSeconds, int allocationsQuota = 4);
    Stats GetStats();

private:
    juice_server *mServer { nullptr };
    std::string mEndpoint;
    uint16_t mPort { 0 };
    std::vector<std::chrono::steady_clock::time_point> mCredentialExpiries;
};
} // namespace NoobWarrior
