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
// File: TunnelBridge.h
// Started by: Hattozo
// Started on: 12/31/2026
// Description: Event-driven peer bridge supporting ICE/WebRTC DataChannels and WebSocket relay transport.
#pragma once

#include <NoobWarrior/Net/PeerTunnel.h>

#include <functional>
#include <memory>
#include <string>

namespace NoobWarrior {
class TunnelBridge {
public:
    // ICE/WebRTC mode:
    // targetHttpsPort > 0 configures the host side (forwards emu-http to 127.0.0.1:targetHttpsPort
    // and game-udp to 127.0.0.1:gamePort). targetHttpsPort == 0 configures the client side.
    TunnelBridge(ServerEmulator *emulator, const nlohmann::json &iceServers,
                 uint16_t targetHttpsPort, uint16_t gamePort,
                 bool relayOnly = false, std::function<void()> onStateChanged = {});

    // WebSocket relay mode:
    // Connects both peers through a master server's /v1/tunnel/relay WebSocket when ICE/UDP is blocked.
    TunnelBridge(ServerEmulator *emulator, const std::string &wsRelayUrl,
                 uint16_t targetHttpsPort, uint16_t gamePort,
                 std::function<void()> onStateChanged = {});

    ~TunnelBridge();

    void SetRemoteDescription(const std::string &sdp);
    std::string LocalDescriptionIfReady() const;

    bool IsOpen() const;
    bool IsFailed() const;
    std::string FailureReason() const;

    uint16_t LocalTcpPort() const;
    uint16_t LocalUdpPort() const;

    void SweepIdleStreams();
    TunnelPeerInfo GetInfo() const;

    void SetIdentity(std::string identity);
    const std::string &GetIdentity() const;

private:
    struct Impl;
    std::shared_ptr<Impl> mImpl;
};
} // namespace NoobWarrior
