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
// File: TunnelTest.cpp
// Started by: Hattozo
// Started on: 12/31/2026
// Description: Unit and loopback integration tests for StunTurnServer and PeerTunnel.
#include <cpr/cpr.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <NoobWarrior/HttpServer/Base/Handler.h>
#include <NoobWarrior/HttpServer/Base/HttpServer.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/Net/PeerTunnel.h>
#include <NoobWarrior/Net/StunTurnServer.h>
#include <NoobWarrior/Net/TunnelRelayHub.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>

#include "../Core/Source/Net/TunnelBridge.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <future>
#include <string>
#include <thread>
#include <vector>

using namespace NoobWarrior;

namespace {
using namespace std::chrono_literals;

struct LoopbackUdpSocket {
    evutil_socket_t Fd { -1 };
    sockaddr_in Address {};

    LoopbackUdpSocket() {
        Fd = socket(AF_INET, SOCK_DGRAM, 0);
        Address.sin_family = AF_INET;
        Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        evutil_make_socket_nonblocking(Fd);
        bind(Fd, reinterpret_cast<sockaddr *>(&Address), sizeof(Address));
        ev_socklen_t len = sizeof(Address);
        getsockname(Fd, reinterpret_cast<sockaddr *>(&Address), &len);
    }

    ~LoopbackUdpSocket() {
        if (Fd != -1)
            evutil_closesocket(Fd);
    }

    uint16_t Port() const {
        return ntohs(Address.sin_port);
    }
};

template <typename Predicate>
bool PumpUntil(Core *core, Predicate predicate, std::chrono::milliseconds timeout = 15000ms) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate())
            return true;
        core->ProcessEvents(false);
        std::this_thread::sleep_for(1ms);
    }
    return predicate();
}

std::future<long> AsyncEmulatorGet(uint16_t port, std::string path) {
    return std::async(std::launch::async, [port, path = std::move(path)]() {
        return cpr::Get(
            cpr::Url {"https://127.0.0.1:" + std::to_string(port) + "/emu/v1/" + path},
            cpr::VerifySsl {false},
            cpr::Timeout {5000}
        ).status_code;
    });
}
uint16_t EnsureEmulatorHttpsPort(Core *core, ServerEmulator *emu) {
    static uint16_t sBoundHttpsPort = 0;
    if (sBoundHttpsPort != 0)
        return sBoundHttpsPort;

    const uint16_t configured = core->GetRegistry()
        ->GetKeyValue<uint16_t>("emu.https_port").value_or(53640);
    if (emu->StartSecure(configured) >= 0) {
        sBoundHttpsPort = configured;
        return sBoundHttpsPort;
    }
    for (uint16_t fallback = 53641; fallback < 53660; ++fallback) {
        if (emu->StartSecure(fallback) >= 0) {
            sBoundHttpsPort = fallback;
            return sBoundHttpsPort;
        }
    }
    return configured;
}
} // namespace

TEST(StunTurnServer, Credentials) {
    StunTurnServer server;
    StunTurnServer::Config config;
    config.BindHost = "127.0.0.1";
    config.AdvertisedHost = "127.0.0.1";
    config.Port = 0;
    ASSERT_TRUE(server.Start(config));
    ASSERT_GT(server.GetStats().Port, 0);

    // Send a minimal RFC 5389 STUN Binding Request with magic cookie 0x2112A442.
    evutil_socket_t fd = socket(AF_INET, SOCK_DGRAM, 0);
    ASSERT_NE(fd, -1);
    evutil_make_socket_nonblocking(fd);

    sockaddr_in dest {};
    dest.sin_family = AF_INET;
    dest.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    dest.sin_port = htons(server.GetStats().Port);

    const unsigned char request[20] = {0x00, 0x01, 0x00, 0x00, 0x21, 0x12, 0xa4, 0x42, 1, 2, 3};
    ASSERT_EQ(sendto(fd, reinterpret_cast<const char *>(request), sizeof(request), 0,
                     reinterpret_cast<sockaddr *>(&dest), sizeof(dest)),
              static_cast<int>(sizeof(request)));

    char reply[512] {};
    int replyLen = -1;
    for (int i = 0; i < 100 && replyLen < 0; ++i) {
        std::this_thread::sleep_for(10ms);
        replyLen = recv(fd, reply, sizeof(reply), 0);
    }
    evutil_closesocket(fd);

    ASSERT_GE(replyLen, 20);
    EXPECT_EQ(reply[0], 0x01);
    EXPECT_EQ(reply[1], 0x01);
    EXPECT_EQ(std::memcmp(reply + 4, request + 4, 16), 0);

    const auto credA = server.IssueCredentials(60);
    const auto credB = server.IssueCredentials(60);
    ASSERT_TRUE(credA.has_value() && credB.has_value());
    EXPECT_NE(credA->Password, credB->Password);
    EXPECT_EQ(credA->IceUris.size(), 2u);
    EXPECT_EQ(server.GetStats().ActiveCredentials, 2u);

    server.Stop();
    EXPECT_FALSE(server.IssueCredentials(60).has_value());

    // Verify wildcard IPv4 bind ("0.0.0.0") with ephemeral port also answers STUN on loopback.
    StunTurnServer wildcardServer;
    ASSERT_TRUE(wildcardServer.Start({
        .BindHost = "0.0.0.0",
        .AdvertisedHost = "127.0.0.1",
        .Port = 0,
        .RelayPortBegin = 51100,
        .RelayPortEnd = 51110,
    }));
    EXPECT_NE(wildcardServer.GetStats().Port, 0);
    const auto wildCred = wildcardServer.IssueCredentials(60);
    ASSERT_TRUE(wildCred.has_value());
    EXPECT_EQ(wildCred->IceUris.back(),
              "turn:127.0.0.1:" + std::to_string(wildcardServer.GetStats().Port) + "?transport=udp");
    wildcardServer.Stop();
}

TEST(Tunnel, Rewrite) {
    nlohmann::json script = {
        {"MachineAddress", "example.org"},
        {"ServerPort", 1234},
        {"UserId", 123},
    };
    RewriteTunnelAddress(script, 5678);
    EXPECT_EQ(script["MachineAddress"], "127.0.0.1");
    EXPECT_EQ(script["ServerPort"], 5678);
    EXPECT_EQ(script["ServerConnections"][0]["Address"], "127.0.0.1");
    EXPECT_EQ(script["ServerConnections"][0]["Port"], 5678);
    EXPECT_EQ(script["UserId"], 123);
}

TEST(Tunnel, LoopbackBridge) {
    Core *core = Core::GetSingleton();
    if (core == nullptr)
        GTEST_SKIP() << "Requires Core.Init to initialize ServerEmulator.";

    ServerEmulator *emu = core->GetServerEmulator();
    ASSERT_NE(emu, nullptr);
    const uint16_t emuHttpsPort = EnsureEmulatorHttpsPort(core, emu);

    LoopbackUdpSocket mockGameServer;
    LoopbackUdpSocket mockPlayerA;
    LoopbackUdpSocket mockPlayerB;

    StunTurnServer localRelay;
    StunTurnServer::Config relayConfig;
    relayConfig.BindHost = "127.0.0.1";
    relayConfig.AdvertisedHost = "127.0.0.1";
    relayConfig.Port = 0;
    ASSERT_TRUE(localRelay.Start(relayConfig));

    auto issueIce = [&]() {
        const auto creds = localRelay.IssueCredentials(60, 8);
        EXPECT_TRUE(creds.has_value());
        return nlohmann::json::array({
            {{"urls", creds->IceUris[0]}},
            {{"urls", creds->IceUris[1]}, {"username", creds->Username}, {"credential", creds->Password}},
        });
    };

    auto pairBridge = [&](std::unique_ptr<TunnelBridge> &hostOut, std::unique_ptr<TunnelBridge> &clientOut) {
        clientOut = std::make_unique<TunnelBridge>(emu, issueIce(), 0, 0);
        hostOut = std::make_unique<TunnelBridge>(emu, issueIce(), emuHttpsPort, mockGameServer.Port());

        std::string offerSdp;
        ASSERT_TRUE(PumpUntil(core, [&]() {
            offerSdp = clientOut->LocalDescriptionIfReady();
            return !offerSdp.empty();
        }));
        hostOut->SetRemoteDescription(offerSdp);

        std::string answerSdp;
        ASSERT_TRUE(PumpUntil(core, [&]() {
            answerSdp = hostOut->LocalDescriptionIfReady();
            return !answerSdp.empty();
        }));
        clientOut->SetRemoteDescription(answerSdp);

        ASSERT_TRUE(PumpUntil(core, [&]() { return hostOut->IsOpen() && clientOut->IsOpen(); }));
        ASSERT_NE(clientOut->LocalTcpPort(), 0);
        ASSERT_NE(clientOut->LocalUdpPort(), 0);
    };

    std::unique_ptr<TunnelBridge> hostBridgeA, clientBridgeA;
    pairBridge(hostBridgeA, clientBridgeA);

    // 1. Verify loopback security boundary + concurrent multiplexed HTTP streams through emu-http.
    auto tunneledConsole = AsyncEmulatorGet(clientBridgeA->LocalTcpPort(), "server-console");
    auto tunneledRccPlace = AsyncEmulatorGet(clientBridgeA->LocalTcpPort(), "rcc-place");
    auto tunneledProcessPing = AsyncEmulatorGet(clientBridgeA->LocalTcpPort(), "process-ping");
    auto tunneledServers1 = AsyncEmulatorGet(clientBridgeA->LocalTcpPort(), "running-game-servers");
    auto tunneledServers2 = AsyncEmulatorGet(clientBridgeA->LocalTcpPort(), "running-game-servers");
    auto directConsole = AsyncEmulatorGet(emuHttpsPort, "server-console");
    auto directRccPlace = AsyncEmulatorGet(emuHttpsPort, "rcc-place");

    for (auto *future : {&tunneledConsole, &tunneledRccPlace, &tunneledProcessPing,
                         &tunneledServers1, &tunneledServers2, &directConsole, &directRccPlace}) {
        ASSERT_TRUE(PumpUntil(core, [&]() { return future->wait_for(0ms) == std::future_status::ready; }));
    }

    EXPECT_EQ(tunneledConsole.get(), 404);
    EXPECT_EQ(tunneledRccPlace.get(), 404);
    EXPECT_EQ(tunneledProcessPing.get(), 404);
    EXPECT_EQ(tunneledServers1.get(), 200);
    EXPECT_EQ(tunneledServers2.get(), 200);
    EXPECT_EQ(directConsole.get(), 405);
    EXPECT_EQ(directRccPlace.get(), 400);

    // 2. Verify bidirectional UDP forwarding over game-udp.
    sockaddr_in destA = mockPlayerA.Address;
    destA.sin_port = htons(clientBridgeA->LocalUdpPort());
    ASSERT_EQ(sendto(mockPlayerA.Fd, "ping", 4, 0, reinterpret_cast<sockaddr *>(&destA), sizeof(destA)), 4);

    char recvBuf[16] {};
    sockaddr_in fromA {};
    ev_socklen_t fromALen = sizeof(fromA);
    ASSERT_TRUE(PumpUntil(core, [&]() {
        return recvfrom(mockGameServer.Fd, recvBuf, sizeof(recvBuf), 0,
                        reinterpret_cast<sockaddr *>(&fromA), &fromALen) == 4;
    }));
    EXPECT_EQ(std::string(recvBuf, 4), "ping");

    ASSERT_EQ(sendto(mockGameServer.Fd, "pong", 4, 0, reinterpret_cast<sockaddr *>(&fromA), fromALen), 4);
    ASSERT_TRUE(PumpUntil(core, [&]() { return recv(mockPlayerA.Fd, recvBuf, sizeof(recvBuf), 0) == 4; }));
    EXPECT_EQ(std::string(recvBuf, 4), "pong");

    // 3. Pair a second peer and verify distinct host UDP source ports so RCCService separates players.
    std::unique_ptr<TunnelBridge> hostBridgeB, clientBridgeB;
    pairBridge(hostBridgeB, clientBridgeB);

    sockaddr_in destB = mockPlayerB.Address;
    destB.sin_port = htons(clientBridgeB->LocalUdpPort());
    ASSERT_EQ(sendto(mockPlayerB.Fd, "peer", 4, 0, reinterpret_cast<sockaddr *>(&destB), sizeof(destB)), 4);

    sockaddr_in fromB {};
    ev_socklen_t fromBLen = sizeof(fromB);
    ASSERT_TRUE(PumpUntil(core, [&]() {
        return recvfrom(mockGameServer.Fd, recvBuf, sizeof(recvBuf), 0,
                        reinterpret_cast<sockaddr *>(&fromB), &fromBLen) == 4;
    }));
    EXPECT_EQ(std::string(recvBuf, 4), "peer");
    EXPECT_NE(fromA.sin_port, fromB.sin_port);
}

TEST(Tunnel, WebSocketRelay) {
    Core *core = Core::GetSingleton();
    if (core == nullptr)
        GTEST_SKIP() << "Requires Core.Init to initialize ServerEmulator.";

    ServerEmulator *emu = core->GetServerEmulator();
    ASSERT_NE(emu, nullptr);
    const uint16_t emuHttpsPort = EnsureEmulatorHttpsPort(core, emu);

    class RelayEndpointHandler : public Handler {
    public:
        void OnRequest(evhttp_request *req, void *) override {
            evkeyvalq query {};
            if (Handler::ParseQuery(evhttp_request_get_uri(req), &query) != 0) {
                evhttp_send_error(req, HTTP_BADREQUEST, "Bad query");
                return;
            }
            ScopedHeaders guard(&query);
            const char *token = evhttp_find_header(&query, "token");
            const char *role = evhttp_find_header(&query, "role");
            if (token == nullptr || role == nullptr) {
                evhttp_send_error(req, HTTP_BADREQUEST, "Missing params");
                return;
            }
            const auto res = mCore->GetTunnelRelayHub()->Open(req, token, std::string(role) == "host", 8);
            if (res != TunnelRelayHub::OpenResult::Opened && res != TunnelRelayHub::OpenResult::NotWebSocket)
                evhttp_send_error(req, HTTP_FORBIDDEN, "Relay refused");
        }
    };

    HttpServer relayServer(core, "TestRelayHttp");
    RelayEndpointHandler relayHandler;
    relayServer.SetRequestHandler("/relay", &relayHandler);
    const uint16_t relayPort = 43123;
    ASSERT_EQ(relayServer.Start(relayPort), 1);

    LoopbackUdpSocket mockGameServer;
    LoopbackUdpSocket mockPlayer;

    const std::string baseUrl = "ws://127.0.0.1:" + std::to_string(relayPort) + "/relay?token=test-relay-token";
    auto hostBridge = std::make_unique<TunnelBridge>(emu, baseUrl + "&role=host", emuHttpsPort, mockGameServer.Port());
    auto clientBridge = std::make_unique<TunnelBridge>(emu, baseUrl + "&role=joiner", 0, 0);

    ASSERT_TRUE(PumpUntil(core, [&]() { return hostBridge->IsOpen() && clientBridge->IsOpen(); }));
    ASSERT_NE(clientBridge->LocalTcpPort(), 0);
    ASSERT_NE(clientBridge->LocalUdpPort(), 0);

    EXPECT_EQ(hostBridge->GetInfo().Transport, TunnelTransport::WebSocket);
    EXPECT_TRUE(hostBridge->GetInfo().Relayed);
    EXPECT_EQ(core->GetTunnelRelayHub()->GetStats().ActivePairs, 1u);

    // Verify loopback security boundary and concurrent HTTPS streams over the WebSocket relay.
    auto tunneledConsole = AsyncEmulatorGet(clientBridge->LocalTcpPort(), "server-console");
    auto tunneledRccPlace = AsyncEmulatorGet(clientBridge->LocalTcpPort(), "rcc-place");
    auto tunneledProcessPing = AsyncEmulatorGet(clientBridge->LocalTcpPort(), "process-ping");
    auto tunneledServers1 = AsyncEmulatorGet(clientBridge->LocalTcpPort(), "running-game-servers");
    auto tunneledServers2 = AsyncEmulatorGet(clientBridge->LocalTcpPort(), "running-game-servers");

    for (auto *future : {&tunneledConsole, &tunneledRccPlace, &tunneledProcessPing,
                         &tunneledServers1, &tunneledServers2}) {
        ASSERT_TRUE(PumpUntil(core, [&]() { return future->wait_for(0ms) == std::future_status::ready; }));
    }

    EXPECT_EQ(tunneledConsole.get(), 404);
    EXPECT_EQ(tunneledRccPlace.get(), 404);
    EXPECT_EQ(tunneledProcessPing.get(), 404);
    EXPECT_EQ(tunneledServers1.get(), 200);
    EXPECT_EQ(tunneledServers2.get(), 200);

    // Verify bidirectional UDP forwarding over the WebSocket relay.
    sockaddr_in dest = mockPlayer.Address;
    dest.sin_port = htons(clientBridge->LocalUdpPort());
    ASSERT_EQ(sendto(mockPlayer.Fd, "wspg", 4, 0, reinterpret_cast<sockaddr *>(&dest), sizeof(dest)), 4);

    char recvBuf[16] {};
    sockaddr_in fromHost {};
    ev_socklen_t fromHostLen = sizeof(fromHost);
    ASSERT_TRUE(PumpUntil(core, [&]() {
        return recvfrom(mockGameServer.Fd, recvBuf, sizeof(recvBuf), 0,
                        reinterpret_cast<sockaddr *>(&fromHost), &fromHostLen) == 4;
    }));
    EXPECT_EQ(std::string(recvBuf, 4), "wspg");

    ASSERT_EQ(sendto(mockGameServer.Fd, "wsok", 4, 0, reinterpret_cast<sockaddr *>(&fromHost), fromHostLen), 4);
    ASSERT_TRUE(PumpUntil(core, [&]() { return recv(mockPlayer.Fd, recvBuf, sizeof(recvBuf), 0) == 4; }));
    EXPECT_EQ(std::string(recvBuf, 4), "wsok");

    clientBridge.reset();
    hostBridge.reset();
    EXPECT_TRUE(PumpUntil(core, [&]() { return core->GetTunnelRelayHub()->GetStats().ActivePairs == 0u; }));
    relayServer.Stop();
}

TEST(Tunnel, LiveMaster) {
    const char *masterUrl = std::getenv("NW_TEST_MASTER");
    if (masterUrl == nullptr)
        GTEST_SKIP() << "Set NW_TEST_MASTER to an isolated anonymous test master.";

    Core *core = Core::GetSingleton();
    ASSERT_NE(core, nullptr);
    ServerEmulator *emu = core->GetServerEmulator();
    const uint16_t emuHttpsPort = core->GetRegistry()
        ->GetKeyValue<uint16_t>("emu.https_port").value_or(53640);

    LoopbackUdpSocket mockGameServer;
    LoopbackUdpSocket mockPlayer;

    PeerTunnelHost &host = *emu->GetPeerTunnelHost();
    PeerTunnelClient &client = *emu->GetPeerTunnelClient();
    RoomInfo hostedRoom;
    RoomInfo joinedRoom;
    bool completed = false;
    std::string error;

    host.StartRoom(masterUrl, "", "private",
                   HostedPlace {"test", "test", "463", 42, mockGameServer.Port()},
                   [&](std::string err, RoomInfo info) {
                       error = std::move(err);
                       hostedRoom = std::move(info);
                       completed = true;
                   });
    ASSERT_TRUE(PumpUntil(core, [&]() { return completed; }, 30000ms));
    ASSERT_TRUE(error.empty()) << error;

    completed = false;
    const bool relayOnly = std::getenv("NW_TEST_RELAY") != nullptr;
    client.Connect(masterUrl, "", hostedRoom.JoinCode, {},
                   [&](std::string err, RoomInfo info) {
                       error = std::move(err);
                       joinedRoom = std::move(info);
                       completed = true;
                   },
                   relayOnly);
    ASSERT_TRUE(PumpUntil(core, [&]() { return completed; }, 30000ms));
    ASSERT_TRUE(error.empty()) << error;
    ASSERT_NE(joinedRoom.LocalUdpPort, 0);

    if (relayOnly) {
        ASSERT_FALSE(host.GetConnectedPeers().empty());
        EXPECT_TRUE(host.GetConnectedPeers().front().Relayed);

        nlohmann::json voiceCreds;
        ASSERT_TRUE(host.GetVoiceCredentials(voiceCreds));
        EXPECT_GT(voiceCreds.at("ttl").get<int>(), 0);

        auto localVoice = AsyncEmulatorGet(emuHttpsPort, "voice/turn-auth");
        auto remoteVoice = AsyncEmulatorGet(joinedRoom.LocalTcpPort, "voice/turn-auth");
        ASSERT_TRUE(PumpUntil(core, [&]() {
            return localVoice.wait_for(0ms) == std::future_status::ready &&
                   remoteVoice.wait_for(0ms) == std::future_status::ready;
        }));
        EXPECT_EQ(localVoice.get(), 200);
        EXPECT_EQ(remoteVoice.get(), 403);
    }

    // Verify both modern (/v1/join-game) and legacy (/Game/Join.ashx) join scripts rewrite addresses.
    const uint16_t playerUdpPort = joinedRoom.LocalUdpPort;
    emu->PushProxyLayer("127.0.0.1", joinedRoom.LocalTcpPort, "");
    emu->RegisterInstance({
        .Pid = 2147483646,
        .Side = EngineSide::Server,
        .Version = "0.463.0.0",
        .Ip = "192.0.2.1",
        .Port = mockGameServer.Port(),
        .PlaceId = 42,
    });

    Registry *registry = core->GetRegistry();
    const bool originalAuth = registry->GetKeyValue<bool>("emu.auth.enabled").value_or(false);
    const bool originalGuests = registry->GetKeyValue<bool>("emu.auth.allow_guests").value_or(false);
    registry->SetKeyValue<bool>("emu.auth.allow_guests", true);

    for (bool auth : {false, true}) {
        registry->SetKeyValue<bool>("emu.auth.enabled", auth);
        for (bool legacy : {false, true}) {
            auto joinRequest = std::async(std::launch::async, [=]() {
                const std::string base = "https://127.0.0.1:" + std::to_string(emuHttpsPort);
                if (legacy) {
                    return cpr::Get(
                        cpr::Url {base + "/Game/Join.ashx?placeId=42&ip=192.0.2.1&port=1234"},
                        cpr::VerifySsl {false},
                        cpr::Timeout {5000}
                    ).text;
                }
                return cpr::Post(
                    cpr::Url {base + "/v1/join-game"},
                    cpr::Body {R"({"placeId":42})"},
                    cpr::VerifySsl {false},
                    cpr::Timeout {5000}
                ).text;
            });
            EXPECT_TRUE(PumpUntil(core, [&]() { return joinRequest.wait_for(0ms) == std::future_status::ready; }));
            const std::string text = joinRequest.get();
            const size_t jsonStart = text.find('{');
            if (jsonStart == std::string::npos) {
                ADD_FAILURE() << "No join script JSON returned";
                continue;
            }
            const nlohmann::json parsed = nlohmann::json::parse(text.substr(jsonStart), nullptr, false);
            if (!parsed.is_object() || (!legacy && !parsed.contains("joinScript"))) {
                ADD_FAILURE() << "Invalid join response";
                continue;
            }
            const nlohmann::json &script = legacy ? parsed : parsed.at("joinScript");
            EXPECT_EQ(script["MachineAddress"], "127.0.0.1");
            EXPECT_EQ(script["ServerPort"], playerUdpPort);
            EXPECT_EQ(script["ServerConnections"][0]["Port"], playerUdpPort);
            if (auth)
                EXPECT_NE(script["ClientTicket"], "1");
        }
    }

    registry->SetKeyValue<bool>("emu.auth.enabled", originalAuth);
    registry->SetKeyValue<bool>("emu.auth.allow_guests", originalGuests);
    emu->UnregisterInstance(2147483646);
    emu->ClearProxyLayers();
    host.StopRoom();

    EXPECT_FALSE(client.UdpPort().has_value());
    EXPECT_FALSE(host.GetRoomInfo().has_value());
}

TEST(Tunnel, FederatedVoucherCache) {
    Core *core = Core::GetSingleton();
    if (core == nullptr)
        GTEST_SKIP() << "Requires Core.Init to initialize ServerEmulator.";

    ServerEmulator *emu = core->GetServerEmulator();
    ASSERT_NE(emu, nullptr);

    // Mock master /v1/join/verify-federated that strictly enforces single-use actionIds.
    class MockVerifyHandler : public Handler {
    public:
        std::atomic<int> Calls {0};
        std::set<std::string> UsedActions;
        bool ReplyLocal {true};

        void OnRequest(evhttp_request *req, void *) override {
            ++Calls;
            std::string body;
            if (evbuffer *buf = evhttp_request_get_input_buffer(req)) {
                body.resize(evbuffer_get_length(buf));
                if (!body.empty())
                    evbuffer_copyout(buf, body.data(), body.size());
            }
            const auto parsed = nlohmann::json::parse(body, nullptr, false);
            const std::string actionId = parsed.is_object() ? parsed.value("actionId", "") : "";
            const std::string identity = parsed.is_object() ? parsed.value("identity", "") : "";
            evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
            evbuffer *reply = evbuffer_new();
            if (actionId.empty() || !UsedActions.insert(actionId).second) {
                const std::string err = R"({"ok":false,"Error":"voucher already used"})";
                evbuffer_add(reply, err.data(), err.size());
                evhttp_send_reply(req, 401, nullptr, reply);
                evbuffer_free(reply);
                return;
            }
            const nlohmann::json ok = {
                {"ok", true},
                {"user", {
                    {"id", ReplyLocal ? "9001001" : "9001002"},
                    {"name", identity},
                    {"displayName", "tester"},
                    {"homeBaseUrl", "http://127.0.0.1:43124"},
                    {"isLocal", ReplyLocal},
                }},
            };
            const std::string text = ok.dump();
            evbuffer_add(reply, text.data(), text.size());
            evhttp_send_reply(req, 200, nullptr, reply);
            evbuffer_free(reply);
        }
    };

    HttpServer mockMaster(core, "MockVerifyMaster");
    MockVerifyHandler verifyHandler;
    mockMaster.SetRequestHandler("/v1/join/verify-federated", &verifyHandler);
    const uint16_t masterPort = 43124;
    ASSERT_EQ(mockMaster.Start(masterPort), 1);

    Registry *reg = core->GetRegistry();
    const std::string prevType = reg->GetKeyValue<std::string>("emu.auth.type").value_or("master");
    const std::string prevMaster = reg->GetKeyValue<std::string>("emu.auth.master").value_or("");
    const bool prevFed = reg->GetKeyValue<bool>("emu.auth.federated_login").value_or(true);
    reg->SetKeyValue<std::string>("emu.auth.type", "slave");
    reg->SetKeyValue<std::string>("emu.auth.master", "http://127.0.0.1:" + std::to_string(masterPort));
    reg->SetKeyValue<bool>("emu.auth.federated_login", true);

    auto makeVoucher = [](const std::string &identity, const std::string &actionId) {
        return "fedvoucher." + AuthUtil::Base64UrlEncode(identity) + "." + actionId + "." +
               AuthUtil::Base64UrlEncode("join\n" + identity + "\nexample\nnonce\n1700000000") + ".deadbeef";
    };

    auto resolveAsync = [&](const std::string &voucher) {
        auto fut = std::async(std::launch::async, [emu, voucher]() {
            return emu->ResolveFederatedVoucher(voucher);
        });
        EXPECT_TRUE(PumpUntil(core, [&]() { return fut.wait_for(0ms) == std::future_status::ready; }));
        return fut.get();
    };

    const std::string localVoucher = makeVoucher("alice@test.example", "action-local-1");
    auto first = resolveAsync(localVoucher);
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(first->id, 9001001);
    EXPECT_EQ(first->name, "alice@test.example");
    EXPECT_TRUE(first->isFederated);
    EXPECT_EQ(verifyHandler.Calls.load(), 1);

    // Second lookup with the same single-use voucher must hit the cache instead of re-posting.
    auto second = resolveAsync(localVoucher);
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(second->id, 9001001);
    EXPECT_EQ(second->name, "alice@test.example");
    EXPECT_EQ(verifyHandler.Calls.load(), 1);

    // Foreign voucher cached while federated_login is enabled must be denied once federated_login is turned off.
    verifyHandler.ReplyLocal = false;
    const std::string foreignVoucher = makeVoucher("bob@foreign.example", "action-foreign-1");
    auto foreignFirst = resolveAsync(foreignVoucher);
    ASSERT_TRUE(foreignFirst.has_value());
    EXPECT_EQ(foreignFirst->id, 9001002);
    EXPECT_EQ(verifyHandler.Calls.load(), 2);

    reg->SetKeyValue<bool>("emu.auth.federated_login", false);
    auto localStillAllowed = resolveAsync(localVoucher);
    EXPECT_TRUE(localStillAllowed.has_value());
    EXPECT_EQ(verifyHandler.Calls.load(), 2);

    auto foreignDenied = resolveAsync(foreignVoucher);
    EXPECT_FALSE(foreignDenied.has_value());

    reg->SetKeyValue<std::string>("emu.auth.type", prevType);
    reg->SetKeyValue<std::string>("emu.auth.master", prevMaster);
    reg->SetKeyValue<bool>("emu.auth.federated_login", prevFed);
    mockMaster.Stop();
}
