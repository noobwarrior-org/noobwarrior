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
// File: PeerTunnelClient.cpp
// Started by: Hattozo
// Started on: 12/31/2026
// Description: Joiner-side room resolution, ICE handshake, automatic WebSocket relay fallback, and loopback bridge.
#include <NoobWarrior/Net/PeerTunnel.h>

#include <nlohmann/json.hpp>

#ifdef NOOBWARRIOR_VOICE_TURN_RELAY
#include "TunnelBridge.h"
#include "TunnelHttp.h"

#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/NoobWarrior.h>

#include <event2/event.h>

#include <atomic>
#include <chrono>
#endif

using namespace NoobWarrior;

void NoobWarrior::RewriteTunnelAddress(nlohmann::json &joinScript, uint16_t localUdpPort) {
    joinScript["MachineAddress"] = "127.0.0.1";
    joinScript["ServerPort"] = localUdpPort;
    joinScript["ServerConnections"] = nlohmann::json::array({
        {{"Address", "127.0.0.1"}, {"Port", localUdpPort}},
    });
}

#ifdef NOOBWARRIOR_VOICE_TURN_RELAY
namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Json = nlohmann::json;

constexpr auto kGatherTimeout = 8s;
constexpr auto kIceConnectTimeout = 8s;
constexpr auto kHandshakeTimeout = 15s;
constexpr auto kSessionPollInterval = 250ms;

bool IsValidRoomLookup(const std::string &lookup) {
    return !lookup.empty() &&
           lookup.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") ==
               std::string::npos;
}
} // namespace

struct PeerTunnelClient::Impl : std::enable_shared_from_this<Impl> {
    ServerEmulator *mEmulator { nullptr };
    TunnelHttpQueue mHttp;
    event *mMaintenanceTimer { nullptr };

    bool mActive { false };
    bool mRelayOnly { false };
    bool mWsRelayOnly { false };
    bool mWsRelayAvailable { false };
    bool mUsingWsRelay { false };
    bool mOfferSent { false };
    bool mSessionPollInFlight { false };
    bool mConnected { false };

    std::string mMasterUrl;
    std::string mSessionToken;
    std::string mSessionId;
    RoomInfo mRoom;
    std::unique_ptr<TunnelBridge> mBridge;

    std::function<void(std::string)> mOnStatus;
    TunnelCallback mOnDone;
    Clock::time_point mDeadline;
    Clock::time_point mNextSessionPollAt;

    std::atomic<uint16_t> mLocalTcpPort { 0 };
    std::atomic<uint16_t> mLocalUdpPort { 0 };

    explicit Impl(ServerEmulator *emulator)
        : mEmulator(emulator),
          mHttp(emulator->GetCore()) {
        mMaintenanceTimer = event_new(
            emulator->GetCore()->GetEventBase(), -1, EV_PERSIST,
            [](evutil_socket_t, short, void *ctx) {
                auto self = static_cast<Impl *>(ctx)->shared_from_this();
                self->OnMaintenanceTick();
            },
            this);
    }

    ~Impl() {
        Disconnect();
        if (mMaintenanceTimer != nullptr) {
            event_free(mMaintenanceTimer);
            mMaintenanceTimer = nullptr;
        }
    }

    void Connect(std::string masterUrl, std::string sessionToken, std::string roomIdOrCode,
                 std::function<void(std::string)> onStatus, TunnelCallback onDone,
                 bool relayOnly, bool wsRelayOnly) {
        Disconnect();

        mMasterUrl = TunnelHttpQueue::StripTrailingSlashes(std::move(masterUrl));
        mSessionToken = std::move(sessionToken);
        mOnStatus = std::move(onStatus);
        mOnDone = std::move(onDone);
        mRelayOnly = relayOnly;
        mWsRelayOnly = wsRelayOnly;
        mActive = true;
        mDeadline = Clock::now() + kHandshakeTimeout;
        mNextSessionPollAt = Clock::now();

        if (mOnStatus)
            mOnStatus("Resolving room...");

        if (!IsValidRoomLookup(roomIdOrCode)) {
            Finish("Invalid room code.");
            return;
        }

        if (roomIdOrCode.size() == 12)
            mRoom.JoinCode = roomIdOrCode;

        if (mMaintenanceTimer != nullptr) {
            timeval interval {0, 250000};
            event_add(mMaintenanceTimer, &interval);
        }

        const std::string queryKey = mRoom.JoinCode.empty() ? "roomId=" : "code=";
        std::weak_ptr<Impl> weak = weak_from_this();
        mHttp.Enqueue(mMasterUrl + "/v1/tunnel/rooms/resolve?" + queryKey + roomIdOrCode,
                      mSessionToken, nullptr, [weak](Json result) {
                          if (auto self = weak.lock())
                              self->OnRoomResolved(std::move(result));
                      });
    }

    void Disconnect() {
        mHttp.CancelInFlight();
        const uint16_t oldTcpPort = mLocalTcpPort.exchange(0, std::memory_order_acq_rel);
        mLocalUdpPort.store(0, std::memory_order_release);
        if (oldTcpPort != 0)
            mEmulator->RemoveProxyLayer("127.0.0.1", oldTcpPort);

        mActive = false;
        mWsRelayAvailable = false;
        mUsingWsRelay = false;
        mOfferSent = false;
        mSessionPollInFlight = false;
        mConnected = false;
        mOnStatus = {};
        mOnDone = {};
        mRoom = {};
        mSessionId.clear();
        mSessionToken.clear();
        mBridge.reset();

        if (mMaintenanceTimer != nullptr)
            event_del(mMaintenanceTimer);
    }

    void Finish(std::string error = {}) {
        TunnelCallback callback = std::move(mOnDone);
        RoomInfo room = mRoom;
        if (!error.empty()) {
            if (!callback)
                mEmulator->GetCore()->Out("PeerTunnelClient", "{}", error);
            Disconnect();
        }
        if (callback)
            callback(std::move(error), std::move(room));
    }

    bool CanFallbackToWebSocket() const {
        return mWsRelayAvailable && !mUsingWsRelay && !mRelayOnly;
    }

    void StartWebSocketFallback() {
        mUsingWsRelay = true;
        mOfferSent = true;
        mSessionPollInFlight = false;
        mSessionId.clear();
        mBridge.reset();
        mDeadline = Clock::now() + kHandshakeTimeout;

        if (mOnStatus)
            mOnStatus("Direct connection blocked, switching to WebSocket relay...");

        const Json body = {
            {"RoomId", mRoom.RoomId},
            {"JoinCode", mRoom.JoinCode},
        };
        std::weak_ptr<Impl> weak = weak_from_this();
        mHttp.Enqueue(mMasterUrl + "/v1/tunnel/relay-request", mSessionToken, body, [weak](Json result) {
            if (auto self = weak.lock())
                self->OnRelayRequested(std::move(result));
        });
    }

    void OnRelayRequested(Json result) {
        if (!mActive)
            return;
        if (result.contains("Failure")) {
            Finish(TunnelHttpQueue::FormatHttpError(result["Failure"].get<int>()));
            return;
        }
        try {
            const std::string relayUrl = result.at("RelayUrl").get<std::string>();
            if (mOnStatus)
                mOnStatus("Connecting through WebSocket relay...");

            std::weak_ptr<Impl> weak = weak_from_this();
            mBridge = std::make_unique<TunnelBridge>(
                mEmulator, relayUrl, 0, 0,
                [weak]() {
                    if (auto self = weak.lock())
                        self->OnBridgeStateChanged();
                });
            mDeadline = Clock::now() + kHandshakeTimeout;
            OnBridgeStateChanged();
        } catch (const std::exception &e) {
            Finish(std::string("Malformed relay response: ") + e.what());
        }
    }

    void OnRoomResolved(Json result) {
        if (!mActive)
            return;
        if (result.contains("Failure")) {
            Finish(TunnelHttpQueue::FormatHttpError(result["Failure"].get<int>()));
            return;
        }
        try {
            mRoom.RoomId = result.at("RoomId").get<std::string>();
            mRoom.PlaceId = result.at("PlaceId").get<int64_t>();
            mRoom.PlaceName = result.value("PlaceName", std::string {});
            mRoom.Visibility = result.value("Visibility", std::string {});
            mWsRelayAvailable = result.value("WsRelayEnabled", false);

            if (mWsRelayOnly) {
                if (!mWsRelayAvailable) {
                    Finish("WebSocket relay is disabled on this master server.");
                    return;
                }
                StartWebSocketFallback();
                return;
            }

            if (mOnStatus)
                mOnStatus("Hole punching...");

            std::weak_ptr<Impl> weak = weak_from_this();
            mBridge = std::make_unique<TunnelBridge>(
                mEmulator, result.at("IceServers"), 0, 0, mRelayOnly,
                [weak]() {
                    if (auto self = weak.lock())
                        self->OnBridgeStateChanged();
                });
            mDeadline = Clock::now() + kGatherTimeout;
            OnBridgeStateChanged();
        } catch (const std::exception &e) {
            Finish(std::string("Malformed room resolve response: ") + e.what());
        }
    }

    void OnBridgeStateChanged() {
        if (!mActive || !mBridge)
            return;

        if (mBridge->IsFailed()) {
            if (!mConnected && CanFallbackToWebSocket()) {
                StartWebSocketFallback();
                return;
            }
            Finish(mBridge->FailureReason().empty() ? "Peer disconnected." : mBridge->FailureReason());
            return;
        }

        if (!mUsingWsRelay && !mOfferSent) {
            const std::string offerSdp = mBridge->LocalDescriptionIfReady();
            if (!offerSdp.empty()) {
                mOfferSent = true;
                mSessionPollInFlight = true;
                mDeadline = Clock::now() + kHandshakeTimeout;

                const Json body = {
                    {"RoomId", mRoom.RoomId},
                    {"JoinCode", mRoom.JoinCode},
                    {"OfferSdp", offerSdp},
                    {"RelayOnly", mRelayOnly},
                };
                std::weak_ptr<Impl> weak = weak_from_this();
                mHttp.Enqueue(mMasterUrl + "/v1/tunnel/offer", mSessionToken, body, [weak](Json result) {
                    if (auto self = weak.lock())
                        self->OnOfferAccepted(std::move(result));
                });
            }
            return;
        }

        if (!mConnected && mBridge->IsOpen()) {
            mConnected = true;
            mRoom.LocalTcpPort = mBridge->LocalTcpPort();
            mRoom.LocalUdpPort = mBridge->LocalUdpPort();
            mLocalTcpPort.store(mRoom.LocalTcpPort, std::memory_order_release);
            mLocalUdpPort.store(mRoom.LocalUdpPort, std::memory_order_release);

            if (mMaintenanceTimer != nullptr) {
                event_del(mMaintenanceTimer);
                timeval interval {1, 0};
                event_add(mMaintenanceTimer, &interval);
            }
            Finish();
        }
    }

    void OnOfferAccepted(Json result) {
        if (!mActive)
            return;
        mSessionPollInFlight = false;
        if (result.contains("Failure")) {
            Finish(TunnelHttpQueue::FormatHttpError(result["Failure"].get<int>()));
            return;
        }
        try {
            mSessionId = result.at("SessionId").get<std::string>();
            mDeadline = Clock::now() + kHandshakeTimeout;
            mNextSessionPollAt = Clock::now();
            PollSession();
        } catch (const std::exception &e) {
            Finish(std::string("Malformed offer response: ") + e.what());
        }
    }

    void PollSession() {
        if (!mActive || mConnected || mUsingWsRelay || mSessionPollInFlight || mSessionId.empty())
            return;
        mSessionPollInFlight = true;
        std::weak_ptr<Impl> weak = weak_from_this();
        mHttp.Enqueue(mMasterUrl + "/v1/tunnel/session?sessionId=" + mSessionId,
                      mSessionToken, nullptr, [weak](Json result) {
                          if (auto self = weak.lock())
                              self->OnSessionReply(std::move(result));
                      });
    }

    void OnSessionReply(Json result) {
        if (!mActive || mUsingWsRelay)
            return;
        mSessionPollInFlight = false;
        mNextSessionPollAt = Clock::now() + kSessionPollInterval;

        if (result.contains("Failure")) {
            Finish(TunnelHttpQueue::FormatHttpError(result["Failure"].get<int>()));
            return;
        }
        if (result.contains("Error") && result["Error"].is_string() && !result["Error"].get<std::string>().empty()) {
            Finish(result["Error"].get<std::string>());
            return;
        }
        if (result.value("State", std::string {}) != "answered")
            return;

        if (mOnStatus)
            mOnStatus("Connecting to host...");

        mSessionId.clear();
        try {
            mBridge->SetRemoteDescription(result.at("AnswerSdp").get<std::string>());
            mDeadline = Clock::now() + (CanFallbackToWebSocket() ? kIceConnectTimeout : kHandshakeTimeout);
            OnBridgeStateChanged();
        } catch (const std::exception &e) {
            if (CanFallbackToWebSocket()) {
                StartWebSocketFallback();
                return;
            }
            Finish(std::string("Invalid answer from host: ") + e.what());
        }
    }

    void OnMaintenanceTick() {
        if (!mActive)
            return;
        if (!mConnected) {
            if (Clock::now() > mDeadline) {
                if (mBridge && CanFallbackToWebSocket()) {
                    StartWebSocketFallback();
                    return;
                }
                Finish("Room connection timed out.");
                return;
            }
            if (!mUsingWsRelay && !mSessionId.empty() && !mSessionPollInFlight && Clock::now() >= mNextSessionPollAt)
                PollSession();
            OnBridgeStateChanged();
        } else if (mBridge) {
            mBridge->SweepIdleStreams();
        }
    }
};

PeerTunnelClient::PeerTunnelClient(ServerEmulator *emulator)
    : mImpl(std::make_shared<Impl>(emulator)) {}

PeerTunnelClient::~PeerTunnelClient() {
    Disconnect();
}

void PeerTunnelClient::Connect(std::string masterUrl, std::string sessionToken, std::string roomIdOrCode,
                               std::function<void(std::string)> onStatus, TunnelCallback onDone,
                               bool relayOnly, bool wsRelayOnly) {
    mImpl->Connect(std::move(masterUrl), std::move(sessionToken), std::move(roomIdOrCode),
                   std::move(onStatus), std::move(onDone), relayOnly, wsRelayOnly);
}

void PeerTunnelClient::Disconnect() {
    if (mImpl)
        mImpl->Disconnect();
}

std::optional<uint16_t> PeerTunnelClient::UdpPort(uint16_t tcpPort) const {
    if (!mImpl)
        return std::nullopt;
    const uint16_t udpPort = mImpl->mLocalUdpPort.load(std::memory_order_acquire);
    const uint16_t boundTcpPort = mImpl->mLocalTcpPort.load(std::memory_order_acquire);
    if (udpPort == 0 || (tcpPort != 0 && tcpPort != boundTcpPort))
        return std::nullopt;
    return udpPort;
}
#else
struct PeerTunnelClient::Impl {};

PeerTunnelClient::PeerTunnelClient(ServerEmulator *) {}
PeerTunnelClient::~PeerTunnelClient() = default;

void PeerTunnelClient::Connect(std::string, std::string, std::string,
                               std::function<void(std::string)>, TunnelCallback done, bool, bool) {
    if (done)
        done("ICE support is unavailable in this build.", {});
}

void PeerTunnelClient::Disconnect() {}

std::optional<uint16_t> PeerTunnelClient::UdpPort(uint16_t) const { return std::nullopt; }
#endif
