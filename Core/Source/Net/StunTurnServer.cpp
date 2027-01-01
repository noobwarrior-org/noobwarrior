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
// File: StunTurnServer.cpp
// Started by: Hattozo
// Started on: 12/31/2026
// Description: Reusable libjuice-backed STUN/TURN server shared by voice chat and master tunnels.
#include <NoobWarrior/Net/StunTurnServer.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/Log.h>

#ifdef NOOBWARRIOR_VOICE_TURN_RELAY
#include <juice/juice.h>
#endif

#include <string_view>

using namespace NoobWarrior;

namespace {
using Clock = std::chrono::steady_clock;

#ifdef NOOBWARRIOR_VOICE_TURN_RELAY
void DefaultTurnLogHandler(juice_log_level_t level, const char *message) {
    if (message == nullptr || level > JUICE_LOG_LEVEL_WARN)
        return;
    Out("StunTurnServer", "libjuice[{}]: {}", static_cast<int>(level), message);
}
#endif
} // namespace

bool StunTurnServer::Start(const Config &cfg) {
#ifdef NOOBWARRIOR_VOICE_TURN_RELAY
    if (IsRunning() || cfg.AdvertisedHost.empty() || cfg.RelayPortBegin > cfg.RelayPortEnd ||
        cfg.MaxAllocations < 1 || cfg.MaxPeers < 1) {
        return false;
    }

    // libjuice runs in STUN-only mode when started with zero credentials, so always seed one
    // initial credential (random unless the legacy LAN-only voice fallback is explicitly enabled).
    const bool useLegacyLanCreds = cfg.AllowLegacyLanCreds && cfg.BindHost == cfg.AdvertisedHost;
    const std::string bootstrapSecret = AuthUtil::RandomHex(32);
    if (bootstrapSecret.empty())
        return false;

    juice_server_credentials_t initialCreds {};
    initialCreds.username = useLegacyLanCreds ? "local-turn" : "bootstrap";
    initialCreds.password = useLegacyLanCreds ? "local-pass" : bootstrapSecret.c_str();
    initialCreds.allocations_quota = 8;

    juice_server_config_t serverConfig {};
    serverConfig.credentials = &initialCreds;
    serverConfig.credentials_count = 1;
    serverConfig.max_allocations = cfg.MaxAllocations;
    serverConfig.max_peers = cfg.MaxPeers;
    serverConfig.bind_address = cfg.BindHost.empty() ? nullptr : cfg.BindHost.c_str();
    serverConfig.external_address = cfg.AdvertisedHost.c_str();
    serverConfig.port = cfg.Port;
    serverConfig.relay_port_range_begin = cfg.RelayPortBegin;
    serverConfig.relay_port_range_end = cfg.RelayPortEnd;
    serverConfig.realm = cfg.Realm.c_str();

    if (cfg.InstallDefaultLogger) {
        juice_set_log_handler(&DefaultTurnLogHandler);
        juice_set_log_level(JUICE_LOG_LEVEL_WARN);
    }

    juice_server_t *server = juice_server_create(&serverConfig);
    if (!server)
        return false;

    mServer = server;
    mPort = juice_server_get_port(server);
    mEndpoint = cfg.AdvertisedHost + ":" + std::to_string(mPort);
#endif
    return IsRunning();
}

void StunTurnServer::Stop() {
#ifdef NOOBWARRIOR_VOICE_TURN_RELAY
    if (mServer != nullptr)
        juice_server_destroy(mServer);
#endif
    mServer = nullptr;
    mCredentialExpiries.clear();
    mEndpoint.clear();
    mPort = 0;
}

StunTurnServer::Stats StunTurnServer::GetStats() {
    const auto now = Clock::now();
    std::erase_if(mCredentialExpiries, [now](const Clock::time_point expiry) { return expiry <= now; });
    return Stats {
        .Running = IsRunning(),
        .Port = mPort,
        .ActiveCredentials = mCredentialExpiries.size(),
    };
}

std::optional<StunTurnServer::TurnCredentials> StunTurnServer::IssueCredentials(int ttlSeconds,
                                                                                int allocationsQuota) {
#ifdef NOOBWARRIOR_VOICE_TURN_RELAY
    if (!IsRunning() || ttlSeconds < 1 || ttlSeconds > 86400 || allocationsQuota < 1 ||
        GetStats().ActiveCredentials >= 4096) {
        return std::nullopt;
    }

    TurnCredentials credentials {
        .Username = "nw-" + AuthUtil::RandomHex(8),
        .Password = AuthUtil::RandomHex(32),
        .TtlSeconds = ttlSeconds,
        .IceUris = {
            "stun:" + mEndpoint,
            "turn:" + mEndpoint + "?transport=udp",
        },
    };
    if (credentials.Username.size() != 19 || credentials.Password.empty())
        return std::nullopt;

    juice_server_credentials_t juiceCreds {};
    juiceCreds.username = credentials.Username.c_str();
    juiceCreds.password = credentials.Password.c_str();
    juiceCreds.allocations_quota = allocationsQuota;

    const unsigned long lifetimeMs = static_cast<unsigned long>(ttlSeconds) * 1000UL;
    if (juice_server_add_credentials(mServer, &juiceCreds, lifetimeMs) != JUICE_ERR_SUCCESS)
        return std::nullopt;

    mCredentialExpiries.push_back(Clock::now() + std::chrono::seconds(ttlSeconds));
    return credentials;
#else
    return std::nullopt;
#endif
}
