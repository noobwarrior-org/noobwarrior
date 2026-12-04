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
// File: Sfu.h
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Engine-neutral WebRTC selective forwarding unit for Roblox voice.
#pragma once

#include <NoobWarrior/VoiceSfu/Sdp.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace NoobWarrior::VoiceSfu {
using ParticipantKey = uint64_t;

enum class ControlPath { Publish = 0, Subscribe = 1 };

struct PublisherInfo {
    ParticipantKey Key = 0;
    std::string SessionId;
    int64_t UserId = 0;
    int64_t ParticipantId = 0;
    int64_t FeedId = 0;
    uint32_t Ssrc = 0;
    int MuteState = 1;
};

struct SubscriptionTrack {
    ParticipantKey Source = 0;
    int64_t UserId = 0;
    int64_t FeedId = 0;
    uint32_t Ssrc = 0;
    std::string Mid;
};

struct SubscriptionOffer {
    ParticipantKey Target = 0;
    std::string SessionId;
    int64_t EventTag = 0;
    bool IsNewConnection = false;
    std::string Sdp;
    std::vector<SubscriptionTrack> AddedTracks;
    std::vector<SubscriptionTrack> RemovedTracks;
};

struct SubscriptionAnswered {
    ParticipantKey Target = 0;
    std::string SessionId;
    int64_t EventTag = 0;
    std::vector<PublisherInfo> Sources;
};

// Called on libdatachannel threads without the SFU lock. Returning false retries later.
class Signaling {
public:
    virtual ~Signaling() = default;
    virtual bool OnPublisherMediaStarted(const PublisherInfo &publisher) = 0;
    virtual void OnPublisherConnected(const PublisherInfo &) {}
    virtual bool OnNothingToSubscribe(const PublisherInfo &) { return true; }
    virtual bool SendSubscriptionOffer(const SubscriptionOffer &) { return false; }
    virtual bool OnSubscriptionAnswered(const SubscriptionAnswered &answered) = 0;
};

using LogSink = void (*)(const char *line);

struct Options {
    std::vector<std::string> IceServers;
    int GatheringTimeoutMs = 8000;
    size_t MaxTracksPerSubscription = 10;
    // Off: the client picks its feeds through AddSources/RemoveSources (0.574).
    bool AutomaticSubscriptions = true;
};

// Peers are retired, never freed, while callbacks may still be in flight. Never destroy an
// Sfu from a DLL destructor: closing peers there deadlocks on the loader lock.
class Sfu {
public:
    Sfu(Signaling &signaling, LogSink log, Options options = {});
    ~Sfu();
    Sfu(const Sfu &) = delete;
    Sfu &operator=(const Sfu &) = delete;

    // Blocks until ICE gathering completes.
    bool AcceptPublisher(PublisherInfo identity, const std::string &offer,
                         const std::function<bool(const std::string &answer)> &deliverAnswer);

    size_t AddRemoteCandidates(ControlPath path, ParticipantKey key, std::string_view sessionId,
                               const std::vector<Sdp::IceCandidate> &candidates);

    std::optional<SubscriptionOffer> AddSources(ParticipantKey target, const std::string &sessionId,
                                                const std::vector<ParticipantKey> &sources);
    std::optional<SubscriptionOffer> RemoveSources(ParticipantKey target, std::string_view sessionId,
                                                   const std::vector<ParticipantKey> &sources);

    // An empty sessionId or eventTag <= 0 matches anything.
    bool ApplySubscriptionAnswer(ParticipantKey key, std::string_view sessionId,
                                 int64_t eventTag, const std::string &answer);

    std::optional<PublisherInfo> UpdatePublisherMute(ParticipantKey key, std::string_view sessionId,
                                                     int muteState);

    void RemoveParticipant(ParticipantKey key);
    void EnsureSubscriptions();
    std::vector<PublisherInfo> Publishers() const;

private:
    struct Impl;
    Impl *mImpl;
};
}
