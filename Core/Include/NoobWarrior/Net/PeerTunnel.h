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
// File: PeerTunnel.h
// Started by: Hattozo
// Started on: 12/31/2026
// Description: ICE/WebRTC and WebSocket-relay peer tunnel host and client for NAT-traversed rooms.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace NoobWarrior {
class ServerEmulator;

enum class TunnelTransport {
    P2P,
    Turn,
    WebSocket,
};

struct RoomInfo {
    std::string RoomId;
    std::string JoinCode;
    std::string ShareCode;
    std::string InviteUrl;
    std::string Visibility;
    std::string PlaceName;
    int64_t PlaceId { 0 };
    uint16_t LocalTcpPort { 0 };
    uint16_t LocalUdpPort { 0 };
};

struct HostedPlace {
    std::string Name;
    std::string PlaceName;
    std::string Version;
    int64_t PlaceId { 0 };
    uint16_t GamePort { 0 };
    int MaxPlayers { 32 };
};

struct TunnelPeerInfo {
    std::string JoinerIdentity;
    TunnelTransport Transport { TunnelTransport::P2P };
    bool Relayed { false };
    int RttMs { 0 };
    size_t BytesIn { 0 };
    size_t BytesOut { 0 };
};

using TunnelCallback = std::function<void(std::string error, RoomInfo room)>;

class PeerTunnelHost {
public:
    explicit PeerTunnelHost(ServerEmulator *emulator);
    ~PeerTunnelHost();

    void StartRoom(std::string masterUrl, std::string sessionToken, std::string visibility,
                   HostedPlace place, TunnelCallback callback);
    void StopRoom();

    std::optional<RoomInfo> GetRoomInfo() const;
    std::vector<TunnelPeerInfo> GetConnectedPeers() const;
    bool GetVoiceCredentials(nlohmann::json &credentials) const;

private:
    struct Impl;
    std::shared_ptr<Impl> mImpl;
};

class PeerTunnelClient {
public:
    explicit PeerTunnelClient(ServerEmulator *emulator);
    ~PeerTunnelClient();

    void Connect(std::string masterUrl, std::string sessionToken, std::string roomIdOrCode,
                 std::function<void(std::string)> onStatus, TunnelCallback onDone,
                 bool relayOnly = false, bool wsRelayOnly = false);
    void Disconnect();

    std::optional<uint16_t> UdpPort(uint16_t tcpPort = 0) const;

private:
    struct Impl;
    std::shared_ptr<Impl> mImpl;
};

void RewriteTunnelAddress(nlohmann::json &joinScript, uint16_t localUdpPort);
} // namespace NoobWarrior
