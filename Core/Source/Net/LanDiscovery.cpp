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
// File: LanDiscovery.cpp
// Started by: Hattozo
// Started on: 12/31/2026
// Description: Three-second LAN beacons and expiry running on the Core event loop.
#include <NoobWarrior/Net/LanDiscovery.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/Registry.h>

#include <event2/event.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <map>

using namespace NoobWarrior;

namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

constexpr const char *kProtocolId = "noobWarrior-LAN-1";
constexpr size_t kMaxBeaconBytes = 1400;
constexpr size_t kMaxSeenHosts = 256;
constexpr size_t kMaxAdvertisedPlaces = 32;
} // namespace

struct LanDiscovery::State {
    Core *Owner { nullptr };
    evutil_socket_t Socket { -1 };
    event *Timer { nullptr };
    std::map<std::string, std::pair<Entry, Clock::time_point>> Seen;
    sockaddr_in BroadcastDest {};

    ~State() {
        if (Timer != nullptr)
            event_free(Timer);
        if (Socket != -1)
            evutil_closesocket(Socket);
    }

    void DrainIncoming(ServerEmulator *emu, Clock::time_point now) {
        for (int i = 0; i < 64; ++i) {
            char buffer[kMaxBeaconBytes];
            sockaddr_in from {};
            ev_socklen_t fromLen = sizeof(from);
            const int bytesRead = recvfrom(Socket, buffer, sizeof(buffer), 0,
                                           reinterpret_cast<sockaddr *>(&from), &fromLen);
            if (bytesRead <= 0)
                break;

            const auto json = nlohmann::json::parse(buffer, buffer + bytesRead, nullptr, false);
            if (!json.is_object() || json.value("Protocol", std::string{}) != kProtocolId)
                continue;

            const std::string instanceId = json.value("InstanceId", std::string{});
            if (instanceId.empty() || instanceId.size() > 128 || instanceId == emu->GetInstanceId())
                continue;

            const int port = json.value("Port", 0);
            if (port < 1 || port > 65535)
                continue;

            if (!json.contains("Name") || !json["Name"].is_string() ||
                !json.contains("Places") || !json["Places"].is_array()) {
                continue;
            }

            char ipText[INET_ADDRSTRLEN] {};
            if (!evutil_inet_ntop(AF_INET, &from.sin_addr, ipText, sizeof(ipText)))
                continue;

            Entry entry;
            entry.InstanceId = instanceId;
            entry.Name = json["Name"].get<std::string>();
            entry.Address = ipText;
            entry.Port = static_cast<uint16_t>(port);
            for (const auto &place : json["Places"]) {
                if (place.is_number_integer() && entry.Places.size() < kMaxAdvertisedPlaces)
                    entry.Places.push_back(place.get<int64_t>());
            }

            if (Seen.size() < kMaxSeenHosts || Seen.contains(entry.InstanceId))
                Seen[entry.InstanceId] = {std::move(entry), now};
        }
    }

    void BroadcastBeacon(ServerEmulator *emu) {
        Registry *reg = Owner->GetRegistry();
        if (reg == nullptr)
            return;

        // Tunneled invite rooms are never announced to nearby LAN machines.
        if (emu->GetPeerTunnelHost()->GetRoomInfo().has_value() ||
            reg->GetKeyValue<std::string>("emu.hosting.connectivity").value_or("auto") != "direct") {
            return;
        }

        std::vector<int64_t> places;
        for (const RunningInstance &server : emu->GetRunningGameServers()) {
            if (server.PlaceId.has_value() && places.size() < kMaxAdvertisedPlaces)
                places.push_back(*server.PlaceId);
        }
        if (places.empty())
            return;

        const nlohmann::json beacon = {
            {"Protocol", kProtocolId},
            {"InstanceId", emu->GetInstanceId()},
            {"Name", reg->GetKeyValue<std::string>("emu.branding.title").value_or("noobWarrior")},
            {"Port", reg->GetKeyValue<int>("emu.https_port").value_or(53640)},
            {"Places", places},
        };
        const std::string payload = beacon.dump();
        if (payload.size() <= kMaxBeaconBytes) {
            sendto(Socket, payload.data(), static_cast<int>(payload.size()), 0,
                   reinterpret_cast<sockaddr *>(&BroadcastDest), sizeof(BroadcastDest));
        }
    }

    void Tick() {
        ServerEmulator *emu = Owner->GetServerEmulator();
        if (emu == nullptr)
            return;

        const auto now = Clock::now();
        std::erase_if(Seen, [now](const auto &item) { return now - item.second.second > 10s; });

        DrainIncoming(emu, now);
        BroadcastBeacon(emu);
    }
};

LanDiscovery::LanDiscovery(Core *core) : mState(std::make_unique<State>()) {
    State &state = *mState;
    state.Owner = core;

    state.Socket = socket(AF_INET, SOCK_DGRAM, 0);
    if (state.Socket == -1 || evutil_make_socket_nonblocking(state.Socket) != 0)
        return;

    evutil_make_listen_socket_reuseable(state.Socket);
    const int broadcastEnabled = 1;
    setsockopt(state.Socket, SOL_SOCKET, SO_BROADCAST,
               reinterpret_cast<const char *>(&broadcastEnabled), sizeof(broadcastEnabled));

    sockaddr_in bindAddr {};
    bindAddr.sin_family = AF_INET;
    bindAddr.sin_port = htons(kBeaconPort);
    if (bind(state.Socket, reinterpret_cast<sockaddr *>(&bindAddr), sizeof(bindAddr)) != 0)
        return;

    state.BroadcastDest.sin_family = AF_INET;
    state.BroadcastDest.sin_port = htons(kBeaconPort);
    state.BroadcastDest.sin_addr.s_addr = htonl(INADDR_BROADCAST);

    state.Timer = event_new(
        core->GetEventBase(), -1, EV_PERSIST,
        [](evutil_socket_t, short, void *ctx) { static_cast<State *>(ctx)->Tick(); },
        &state);
    if (state.Timer != nullptr) {
        timeval interval {3, 0};
        event_add(state.Timer, &interval);
    }
}

LanDiscovery::~LanDiscovery() = default;

std::vector<LanDiscovery::Entry> LanDiscovery::Servers() const {
    std::vector<Entry> entries;
    entries.reserve(mState->Seen.size());
    for (const auto &[instanceId, item] : mState->Seen)
        entries.push_back(item.first);
    return entries;
}
