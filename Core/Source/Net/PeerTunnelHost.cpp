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
// File: PeerTunnelHost.cpp
// Started by: Hattozo
// Started on: 12/31/2026
// Description: Host-side room signaling, offer acceptance, and connected peer lifecycle.
#include <NoobWarrior/Net/PeerTunnel.h>

#ifdef NOOBWARRIOR_VOICE_TURN_RELAY
#include "TunnelBridge.h"
#include "TunnelHttp.h"

#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>

#include <event2/event.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <list>
#endif

using namespace NoobWarrior;

#ifdef NOOBWARRIOR_VOICE_TURN_RELAY
namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Json = nlohmann::json;

constexpr auto kGatherTimeout = 8s;
constexpr auto kConnectTimeout = 15s;
constexpr auto kHeartbeatTimeout = 30s;
constexpr auto kPollIntervalNormal = 750ms;
constexpr auto kPollIntervalFull = 1500ms;

std::string ExtractMasterAuthority(const std::string &url) {
    const size_t schemePos = url.find("://");
    if (schemePos == std::string::npos)
        return {};
    std::string scheme = url.substr(0, schemePos);
    std::transform(scheme.begin(), scheme.end(), scheme.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const size_t hostStart = schemePos + 3;
    const size_t hostEnd = url.find_first_of("/?#", hostStart);
    std::string authority = url.substr(hostStart, hostEnd == std::string::npos ? std::string::npos : hostEnd - hostStart);
    if (const size_t at = authority.rfind('@'); at != std::string::npos)
        authority.erase(0, at + 1);
    std::transform(authority.begin(), authority.end(), authority.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (scheme == "https" && authority.ends_with(":443"))
        authority.resize(authority.size() - 4);
    else if (scheme == "http" && authority.ends_with(":80"))
        authority.resize(authority.size() - 3);
    return authority;
}
} // namespace

struct PeerTunnelHost::Impl : std::enable_shared_from_this<Impl> {
    struct PeerEntry {
        std::unique_ptr<TunnelBridge> Bridge;
        std::string SessionId;
        Clock::time_point Deadline;
        bool AnswerSent { false };
        bool Connected { false };
    };

    ServerEmulator *mEmulator { nullptr };
    TunnelHttpQueue mHttp;
    event *mMaintenanceTimer { nullptr };

    bool mActive { false };
    bool mPollInFlight { false };
    HostedPlace mPlace;
    RoomInfo mRoom;
    std::string mMasterUrl;
    std::string mSessionToken;
    std::string mHostSecret;
    Json mIceServers;
    Clock::time_point mIceIssuedAt;
    TunnelCallback mStartCallback;

    Clock::time_point mNextPollAt;
    Clock::time_point mLastHeartbeatAt;
    std::list<PeerEntry> mPeers;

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
        Stop();
        if (mMaintenanceTimer != nullptr) {
            event_free(mMaintenanceTimer);
            mMaintenanceTimer = nullptr;
        }
    }

    void Start(std::string masterUrl, std::string sessionToken, std::string visibility,
               HostedPlace place, TunnelCallback callback) {
        Stop();

        mMasterUrl = TunnelHttpQueue::StripTrailingSlashes(std::move(masterUrl));
        mSessionToken = std::move(sessionToken);
        mPlace = std::move(place);
        mStartCallback = std::move(callback);

        mRoom = {};
        mRoom.Visibility = std::move(visibility);
        mRoom.PlaceId = mPlace.PlaceId;
        mRoom.PlaceName = mPlace.PlaceName;
        mRoom.LocalUdpPort = mPlace.GamePort;

        mActive = true;
        mPollInFlight = false;
        mLastHeartbeatAt = Clock::now();
        mNextPollAt = mLastHeartbeatAt;

        if (mMaintenanceTimer != nullptr) {
            timeval interval {0, 250000}; // 250ms coarse maintenance tick (not in the data path).
            event_add(mMaintenanceTimer, &interval);
        }

        const Json body = {
            {"InstanceId", mEmulator->GetInstanceId()},
            {"Name", mPlace.Name},
            {"PlaceId", mPlace.PlaceId},
            {"PlaceName", mPlace.PlaceName},
            {"Version", mPlace.Version},
            {"MaxPlayers", mPlace.MaxPlayers},
            {"Visibility", mRoom.Visibility},
        };
        std::weak_ptr<Impl> weak = weak_from_this();
        mHttp.Enqueue(mMasterUrl + "/v1/tunnel/rooms/create", mSessionToken, body, [weak](Json result) {
            if (auto self = weak.lock())
                self->OnRoomCreated(std::move(result));
        });
    }

    void Stop() {
        const bool hadOpenRoom = !mHostSecret.empty() && !mMasterUrl.empty();
        if (hadOpenRoom) {
            TunnelHttpQueue::PostDetached(
                mMasterUrl + "/v1/tunnel/rooms/close",
                mSessionToken,
                Json {{"RoomId", mRoom.RoomId}, {"HostSecret", mHostSecret}});
        }

        mHttp.CancelInFlight();
        mActive = false;
        mPollInFlight = false;
        mStartCallback = {};
        mRoom = {};
        mHostSecret.clear();
        mSessionToken.clear();
        mIceServers.clear();
        mPeers.clear();

        if (mMaintenanceTimer != nullptr)
            event_del(mMaintenanceTimer);
    }

    void CompleteStart(std::string error = {}) {
        TunnelCallback callback = std::move(mStartCallback);
        RoomInfo room = mRoom;
        if (!error.empty()) {
            if (!callback)
                mEmulator->GetCore()->Out("PeerTunnelHost", "{}", error);
            Stop();
        }
        if (callback)
            callback(std::move(error), std::move(room));
    }

    void OnRoomCreated(Json result) {
        if (!mActive)
            return;
        if (result.contains("Failure")) {
            CompleteStart(TunnelHttpQueue::FormatHttpError(result["Failure"].get<int>()));
            return;
        }
        try {
            mRoom.RoomId = result.at("RoomId").get<std::string>();
            mRoom.JoinCode = result.at("JoinCode").get<std::string>();
            const std::string authority = ExtractMasterAuthority(mMasterUrl);
            mRoom.ShareCode = authority.empty() ? mRoom.JoinCode : (mRoom.JoinCode + "@" + authority);
            mRoom.InviteUrl = mMasterUrl + "/room/" + mRoom.JoinCode;
            mHostSecret = result.at("HostSecret").get<std::string>();
            mIceServers = result.at("IceServers");
            mIceIssuedAt = Clock::now();
            mLastHeartbeatAt = mIceIssuedAt;
            CompleteStart();
        } catch (const std::exception &e) {
            CompleteStart(std::string("Malformed room response: ") + e.what());
        }
    }

    void SendAnswer(const std::string &sessionId, Json payload) {
        payload["HostSecret"] = mHostSecret;
        payload["SessionId"] = sessionId;
        mHttp.Enqueue(mMasterUrl + "/v1/tunnel/answer", mSessionToken, std::move(payload), {});
    }

    void PollMaster() {
        mPollInFlight = true;
        size_t playerCount = mPeers.size();
        for (const RunningInstance &instance : mEmulator->GetRunningGameServers()) {
            if (instance.Port == mPlace.GamePort && instance.PlayerIds.has_value())
                playerCount = instance.PlayerIds->size();
        }

        const Json body = {
            {"RoomId", mRoom.RoomId},
            {"HostSecret", mHostSecret},
            {"Players", playerCount},
        };
        std::weak_ptr<Impl> weak = weak_from_this();
        mHttp.Enqueue(mMasterUrl + "/v1/tunnel/host-poll", mSessionToken, body,
                      [weak, playerCount](Json result) {
                          if (auto self = weak.lock())
                              self->OnHostPollReply(std::move(result), playerCount);
                      });
    }

    void OnHostPollReply(Json result, size_t playerCount) {
        if (!mActive)
            return;
        mPollInFlight = false;
        const bool isFull = static_cast<int>(playerCount) >= mPlace.MaxPlayers;
        mNextPollAt = Clock::now() + (isFull ? kPollIntervalFull : kPollIntervalNormal);

        if (result.contains("Failure")) {
            const int status = result["Failure"].get<int>();
            if (status == 403 || status == 404)
                CompleteStart("Room closed by master server.");
            return;
        }

        mLastHeartbeatAt = Clock::now();
        if (result.contains("IceServers") && result["IceServers"].is_array()) {
            mIceServers = result["IceServers"];
            mIceIssuedAt = mLastHeartbeatAt;
        }

        const size_t peerLimit = static_cast<size_t>(std::clamp(mPlace.MaxPlayers, 1, 32));
        const uint16_t emuHttpsPort = mEmulator->GetCore()->GetRegistry()
            ->GetKeyValue<uint16_t>("emu.https_port").value_or(53640);

        if (result.contains("Offers") && result["Offers"].is_array()) {
            for (const auto &offer : result["Offers"]) {
                if (!offer.is_object() || !offer.contains("SessionId") || !offer["SessionId"].is_string())
                    continue;
                const std::string sessionId = offer["SessionId"].get<std::string>();
                if (mPeers.size() >= peerLimit || static_cast<int>(playerCount) >= mPlace.MaxPlayers) {
                    SendAnswer(sessionId, Json {{"Error", "Room full"}});
                    continue;
                }
                try {
                    const Json &ice = offer.contains("IceServers") ? offer.at("IceServers") : mIceServers;
                    std::weak_ptr<Impl> weak = weak_from_this();
                    auto bridge = std::make_unique<TunnelBridge>(
                        mEmulator, ice, emuHttpsPort, mPlace.GamePort,
                        offer.value("RelayOnly", false),
                        [weak]() {
                            if (auto self = weak.lock())
                                self->UpdatePeers();
                        });
                    bridge->SetIdentity(offer.value("JoinerIdentity", std::string {}));
                    bridge->SetRemoteDescription(offer.at("OfferSdp").get<std::string>());
                    mPeers.push_back(PeerEntry {
                        .Bridge = std::move(bridge),
                        .SessionId = sessionId,
                        .Deadline = Clock::now() + kGatherTimeout,
                    });
                } catch (...) {
                    SendAnswer(sessionId, Json {{"Error", "Invalid offer"}});
                }
            }
        }

        if (result.contains("RelayRequests") && result["RelayRequests"].is_array()) {
            for (const auto &relay : result["RelayRequests"]) {
                if (!relay.is_object() || !relay.contains("RelayUrl") || !relay["RelayUrl"].is_string())
                    continue;
                if (mPeers.size() >= peerLimit || static_cast<int>(playerCount) >= mPlace.MaxPlayers)
                    continue;
                try {
                    std::weak_ptr<Impl> weak = weak_from_this();
                    auto bridge = std::make_unique<TunnelBridge>(
                        mEmulator, relay["RelayUrl"].get<std::string>(), emuHttpsPort, mPlace.GamePort,
                        [weak]() {
                            if (auto self = weak.lock())
                                self->UpdatePeers();
                        });
                    bridge->SetIdentity(relay.value("JoinerIdentity", std::string {}));
                    mPeers.push_back(PeerEntry {
                        .Bridge = std::move(bridge),
                        .SessionId = relay.value("RelayToken", std::string {}),
                        .Deadline = Clock::now() + kConnectTimeout,
                        .AnswerSent = true,
                    });
                } catch (...) {
                    continue;
                }
            }
        }
    }

    void UpdatePeers() {
        if (!mActive)
            return;
        const auto now = Clock::now();
        for (auto it = mPeers.begin(); it != mPeers.end();) {
            PeerEntry &peer = *it;
            if (peer.Bridge->IsFailed()) {
                if (!peer.AnswerSent)
                    SendAnswer(peer.SessionId, Json {{"Error", "Connection failed"}});
                it = mPeers.erase(it);
                continue;
            }
            if (!peer.AnswerSent) {
                const std::string sdp = peer.Bridge->LocalDescriptionIfReady();
                if (!sdp.empty()) {
                    SendAnswer(peer.SessionId, Json {{"AnswerSdp", sdp}});
                    peer.AnswerSent = true;
                    peer.Deadline = now + kConnectTimeout;
                }
            }
            if (peer.Bridge->IsOpen()) {
                peer.Connected = true;
            } else if (now > peer.Deadline) {
                if (!peer.AnswerSent)
                    SendAnswer(peer.SessionId, Json {{"Error", "Connection timed out"}});
                it = mPeers.erase(it);
                continue;
            }
            ++it;
        }
    }

    void OnMaintenanceTick() {
        if (!mActive)
            return;
        const auto now = Clock::now();
        if (now - mLastHeartbeatAt > kHeartbeatTimeout) {
            CompleteStart("Master heartbeat timed out.");
            return;
        }
        if (!mHostSecret.empty() && !mPollInFlight && now >= mNextPollAt)
            PollMaster();

        UpdatePeers();
        for (PeerEntry &peer : mPeers)
            peer.Bridge->SweepIdleStreams();
    }
};

PeerTunnelHost::PeerTunnelHost(ServerEmulator *emulator)
    : mImpl(std::make_shared<Impl>(emulator)) {}

PeerTunnelHost::~PeerTunnelHost() {
    StopRoom();
}

void PeerTunnelHost::StartRoom(std::string masterUrl, std::string sessionToken, std::string visibility,
                               HostedPlace place, TunnelCallback callback) {
    mImpl->Start(std::move(masterUrl), std::move(sessionToken), std::move(visibility),
                 std::move(place), std::move(callback));
}

void PeerTunnelHost::StopRoom() {
    if (mImpl)
        mImpl->Stop();
}

std::optional<RoomInfo> PeerTunnelHost::GetRoomInfo() const {
    if (!mImpl || mImpl->mHostSecret.empty())
        return std::nullopt;
    return mImpl->mRoom;
}

std::vector<TunnelPeerInfo> PeerTunnelHost::GetConnectedPeers() const {
    std::vector<TunnelPeerInfo> result;
    if (!mImpl)
        return result;
    for (const auto &peer : mImpl->mPeers) {
        if (peer.Connected)
            result.push_back(peer.Bridge->GetInfo());
    }
    return result;
}

bool PeerTunnelHost::GetVoiceCredentials(Json &credentials) const {
    if (!mImpl || !mImpl->mIceServers.is_array())
        return false;
    const auto elapsedSecs = std::chrono::duration_cast<std::chrono::seconds>(
        Clock::now() - mImpl->mIceIssuedAt).count();

    std::string username;
    std::string password;
    int64_t bestTtl = 0;
    std::vector<std::string> udpUris;
    std::vector<std::string> otherUris;

    auto collectUri = [&](const std::string &uri) {
        // Keep strictly compatible with LocalRcc's VoiceCoreClient (flat "turn:" strings, max 4).
        if (!uri.starts_with("turn:") || uri.size() > 1024)
            return;
        auto &bucket = uri.find("transport=tcp") == std::string::npos ? udpUris : otherUris;
        if (std::find(bucket.begin(), bucket.end(), uri) == bucket.end())
            bucket.push_back(uri);
    };

    for (const auto &entry : mImpl->mIceServers) {
        if (!entry.is_object() || !entry.contains("credential") || !entry.contains("username") ||
            !entry.contains("urls") || !entry["username"].is_string() || !entry["credential"].is_string()) {
            continue;
        }
        const int64_t remaining = entry.value<int64_t>("ttl", 3600) - elapsedSecs;
        if (remaining < 60)
            continue;

        const std::string entryUser = entry["username"].get<std::string>();
        const std::string entryPass = entry["credential"].get<std::string>();
        if (entryUser.empty() || entryPass.empty())
            continue;

        if (!username.empty() && (username != entryUser || password != entryPass))
            continue;

        const size_t beforeCount = udpUris.size() + otherUris.size();
        const Json &urls = entry["urls"];
        if (urls.is_string()) {
            collectUri(urls.get<std::string>());
        } else if (urls.is_array()) {
            for (const Json &u : urls) {
                if (u.is_string())
                    collectUri(u.get<std::string>());
            }
        }
        if (udpUris.size() + otherUris.size() > beforeCount && username.empty()) {
            username = entryUser;
            password = entryPass;
            bestTtl = std::clamp<int64_t>(remaining, 60, 86400);
        }
    }

    Json uris = Json::array();
    for (const std::string &uri : udpUris) {
        if (uris.size() < 4)
            uris.push_back(uri);
    }
    for (const std::string &uri : otherUris) {
        if (uris.size() < 4)
            uris.push_back(uri);
    }
    if (username.empty() || password.empty() || uris.empty())
        return false;

    credentials = {
        {"username", std::move(username)},
        {"password", std::move(password)},
        {"uris", std::move(uris)},
        {"ttl", bestTtl},
    };
    return true;
}
#else
struct PeerTunnelHost::Impl {};

PeerTunnelHost::PeerTunnelHost(ServerEmulator *) {}
PeerTunnelHost::~PeerTunnelHost() = default;

void PeerTunnelHost::StartRoom(std::string, std::string, std::string, HostedPlace, TunnelCallback done) {
    if (done)
        done("ICE support is unavailable in this build.", {});
}

void PeerTunnelHost::StopRoom() {}

std::optional<RoomInfo> PeerTunnelHost::GetRoomInfo() const { return std::nullopt; }

std::vector<TunnelPeerInfo> PeerTunnelHost::GetConnectedPeers() const { return {}; }

bool PeerTunnelHost::GetVoiceCredentials(nlohmann::json &) const { return false; }
#endif
