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
// File: VoiceChat719.cpp
// Description: VoiceChatService control plane for exact Studio 0.719.

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

#include <MinHook.h>
#include <nlohmann/json.hpp>
#include <NoobWarrior/VoiceSfu/Sfu.h>

#include "LocalRccShared.h"
#include "VoiceChat719.h"
#include "VoiceCoreClient.h"
#include "VoiceEngine719.h"
#include "VoiceRccGates.h"

using LocalRccShared::Log;
using LocalRccShared::ScanAny;
using VoiceEngine719::Event;
using VoiceEngine719::EventArguments;
namespace Sfu = NoobWarrior::VoiceSfu;

namespace {
using process_remote_event_fn = __int64 (*)(uint8_t *voiceChatService, void *eventDescriptor,
                                            void *arguments, uint64_t senderContext);

process_remote_event_fn gProcessRemoteEvent = nullptr;
process_remote_event_fn gOrigProcessRemoteEvent = nullptr;

constexpr ptrdiff_t kVoiceChatServiceControlPlaneOffset = 1128;

std::atomic<uint8_t *> gVoiceChatService {nullptr};

struct Participant {
    uint64_t SenderContext = 0;
    int64_t ParticipantId = 0;
    int64_t UserId = 0;
    std::string SessionId;
};

std::mutex gParticipantMutex;
std::vector<Participant> gParticipants;
int64_t gNextSessionOrdinal = 1;

Participant NewParticipantLocked(uint64_t senderContext, int64_t knownUserId) {
    Participant participant;
    participant.SenderContext = senderContext;
    participant.ParticipantId = gNextSessionOrdinal++;
    participant.UserId = knownUserId > 0 ? knownUserId : VoiceEngine719::ResolveUserId(senderContext);
    if (participant.UserId <= 0) {
        participant.UserId = participant.ParticipantId;
        Log("voice", "Falling back to local userId=%lld senderContext=0x%llx",
            static_cast<long long>(participant.UserId), static_cast<unsigned long long>(senderContext));
    }
    // Distinct sessions keep each Player's ICE from crossing over.
    char sessionId[16] {};
    std::snprintf(sessionId, sizeof(sessionId), "local-%08llx",
                  static_cast<unsigned long long>(participant.ParticipantId));
    participant.SessionId = participant.ParticipantId == 1 ? "local-session" : sessionId;
    return participant;
}

Participant GetOrCreateParticipant(uint64_t senderContext) {
    std::lock_guard lock(gParticipantMutex);
    for (const Participant &participant : gParticipants) {
        if (participant.SenderContext == senderContext)
            return participant;
    }
    Participant participant = NewParticipantLocked(senderContext, 0);
    gParticipants.push_back(participant);
    Log("voice", "Assigned participantId=%lld userId=%lld session=%s senderContext=0x%llx",
        static_cast<long long>(participant.ParticipantId), static_cast<long long>(participant.UserId),
        participant.SessionId.c_str(), static_cast<unsigned long long>(senderContext));
    return participant;
}

Participant RotateParticipant(uint64_t senderContext) {
    std::lock_guard lock(gParticipantMutex);
    auto existing = std::find_if(gParticipants.begin(), gParticipants.end(),
        [&](const Participant &participant) { return participant.SenderContext == senderContext; });
    const int64_t knownUserId = existing != gParticipants.end() ? existing->UserId : 0;
    Participant replacement = NewParticipantLocked(senderContext, knownUserId);
    if (replacement.ParticipantId == 1)
        replacement.SessionId = "local-00000001";
    if (existing != gParticipants.end())
        *existing = replacement;
    else
        gParticipants.push_back(replacement);
    Log("voice", "Rotated rejoin participantId=%lld userId=%lld session=%s senderContext=0x%llx",
        static_cast<long long>(replacement.ParticipantId), static_cast<long long>(replacement.UserId),
        replacement.SessionId.c_str(), static_cast<unsigned long long>(senderContext));
    return replacement;
}

bool SendSessionEvent(Event event, uint64_t senderContext, const std::string &sessionId) {
    EventArguments arguments;
    arguments.String(sessionId);
    return VoiceEngine719::Send(gVoiceChatService.load(), event, arguments, senderContext);
}

bool SendJoinedVoice(uint64_t senderContext, const Participant &participant, bool rejoining) {
    // JoinedVoice is (string channelName, int64 participantId, string sessionId, string channelId).
    EventArguments arguments;
    arguments.String("local-teamtest").Int64(participant.ParticipantId)
        .String(participant.SessionId).String("local-channel");
    return VoiceEngine719::Send(gVoiceChatService.load(),
                                rejoining ? Event::ReJoinedVoice : Event::JoinedVoice,
                                arguments, senderContext);
}

bool SendUserTurnAuth(uint64_t senderContext, const std::string &sessionId) {
    const std::optional<VoiceCoreClient::TurnCredentials> credentials =
        VoiceCoreClient::ResolveTurnCredentials();
    if (!credentials)
        return false;
    EventArguments arguments;
    arguments.String(sessionId).String(credentials->Username).String(credentials->Password)
        .Int(credentials->TtlSeconds).StringArray(credentials->Uris);
    return VoiceEngine719::Send(gVoiceChatService.load(), Event::UserTurnAuth, arguments, senderContext);
}

// The client UI reads this event, not the one-argument native relay.
bool SendPlayerMuteStatus(uint64_t recipient, const Sfu::PublisherInfo &publisher) {
    EventArguments arguments;
    arguments.Int64(publisher.UserId).Bool(publisher.MuteState != 0).String(publisher.SessionId);
    return VoiceEngine719::Send(gVoiceChatService.load(), Event::PlayerMuteStatusChanged,
                                arguments, recipient);
}

class Signaling719 final : public Sfu::Signaling {
public:
    bool OnPublisherMediaStarted(const Sfu::PublisherInfo &publisher) override {
        return SendSessionEvent(Event::PublishingHandshakeCompleted, publisher.Key, publisher.SessionId);
    }

    bool OnNothingToSubscribe(const Sfu::PublisherInfo &publisher) override {
        return SendSessionEvent(Event::SubscriptionInitialBatchEmpty, publisher.Key, publisher.SessionId);
    }

    bool SendSubscriptionOffer(const Sfu::SubscriptionOffer &offer) override {
        // Publisher mute travels separately; subscription mute is the receiver's own.
        nlohmann::json states = nlohmann::json::array();
        for (const Sfu::SubscriptionTrack &track : offer.AddedTracks) {
            states.push_back({
                {"userId", track.UserId},
                {"feed", {
                    {"feedId", track.FeedId},
                    {"isMuted", false},
                    {"tracks", nlohmann::json::array({{{"mid", track.Mid}, {"mediaType", "audio"}}})},
                }},
            });
        }
        EventArguments arguments;
        arguments.String(offer.Sdp).String(states.dump()).Bool(offer.IsNewConnection)
            .String(offer.SessionId).Int64(offer.EventTag);
        return VoiceEngine719::Send(gVoiceChatService.load(), Event::SubscriptionHandshakeInitiated,
                                    arguments, offer.Target);
    }

    bool OnSubscriptionAnswered(const Sfu::SubscriptionAnswered &answered) override {
        EventArguments arguments;
        arguments.String(answered.SessionId).Int64(answered.EventTag);
        if (!VoiceEngine719::Send(gVoiceChatService.load(), Event::SubscriptionHandshakeCompleted,
                                  arguments, answered.Target)) {
            return false;
        }
        // Mute events sent before the subscription existed were discarded by the client.
        for (const Sfu::PublisherInfo &source : answered.Sources)
            SendPlayerMuteStatus(answered.Target, source);
        Log("voice", "Replayed %zu publisher mute state(s) to session=%s", answered.Sources.size(),
            answered.SessionId.c_str());
        return true;
    }
};

Sfu::Sfu &GetSfu() {
    static Signaling719 *signaling = new Signaling719();
    static Sfu::Sfu *sfu = new Sfu::Sfu(*signaling, [](const char *line) { Log("voice", "%s", line); });
    return *sfu;
}

void HandlePublishingHandshakeInitiated(const VoiceEngine719::ArgumentReader &arguments,
                                        uint64_t senderContext) {
    // (string compressedOffer, MuteState muteState, string sessionId)
    std::string envelope;
    std::string sessionId;
    if (arguments.Count() != 3 || !arguments.String(0, envelope) || !arguments.String(2, sessionId)) {
        Log("voice", "Malformed PublishingHandshakeInitiated (args=%zu)", arguments.Count());
        return;
    }
    const std::optional<std::string> offer =
        VoiceEngine719::DecodeSdp(envelope, VoiceEngine719::SdpKind::PublishingOffer);
    if (!offer)
        return;

    const Participant participant = GetOrCreateParticipant(senderContext);
    Sfu::PublisherInfo identity;
    identity.Key = senderContext;
    identity.SessionId = sessionId;
    identity.UserId = participant.UserId;
    identity.ParticipantId = participant.ParticipantId;
    identity.FeedId = 0x100000000LL + participant.ParticipantId;
    identity.MuteState = arguments.Int32(1);

    GetSfu().AcceptPublisher(identity, *offer, [&](const std::string &answer) {
        const std::optional<std::string> encoded =
            VoiceEngine719::EncodeSdp(answer, VoiceEngine719::SdpKind::PublishingAnswer);
        if (!encoded)
            return false;
        EventArguments ack;
        ack.String(*encoded).String(sessionId);
        return VoiceEngine719::Send(gVoiceChatService.load(), Event::PublishingHandshakeAcked, ack,
                                    senderContext);
    });
}

void HandleRelayCandidatesGathered(const VoiceEngine719::ArgumentReader &arguments,
                                   uint64_t senderContext) {
    // (ControlPath path, string candidatesJson, bool isLast, string sessionId,
    //  string clientIp, int clientPort). Voice::ControlPath::Publish is 0, Subscription 1.
    std::string candidatesJson;
    std::string sessionId;
    if (arguments.Count() != 6 || !arguments.String(1, candidatesJson) || !arguments.String(3, sessionId)) {
        Log("voice", "Malformed RelayCandidatesGathered (args=%zu)", arguments.Count());
        return;
    }
    const int path = arguments.Int32(0);
    if (path != 0 && path != 1) {
        Log("voice", "Ignoring RelayCandidatesGathered for unsupported controlPath=%d", path);
        return;
    }

    const std::vector<Sfu::Sdp::IceCandidate> candidates = Sfu::Sdp::ParseCandidateList(candidatesJson);
    if (candidates.empty() && arguments.Bool(2)) {
        Log("voice", "Player finished %s ICE gathering without a candidate; the advertised TURN service is unreachable",
            path == 0 ? "publishing" : "subscription");
        return;
    }
    GetSfu().AddRemoteCandidates(path == 0 ? Sfu::ControlPath::Publish : Sfu::ControlPath::Subscribe,
                                 senderContext, sessionId, candidates);
}

void HandleSubscriptionHandshakeAcked(const VoiceEngine719::ArgumentReader &arguments,
                                      uint64_t senderContext) {
    // (int64 eventTag, string answer, string usersToMute, string sessionId)
    std::string answer;
    std::string usersToMute;
    std::string sessionId;
    if (arguments.Count() != 4 || !arguments.String(1, answer) || !arguments.String(2, usersToMute) ||
        !arguments.String(3, sessionId)) {
        Log("voice", "Malformed SubscriptionHandshakeAcked (args=%zu)", arguments.Count());
        return;
    }
    if (VoiceEngine719::IsSdpEnvelope(answer)) {
        std::optional<std::string> decoded =
            VoiceEngine719::DecodeSdp(answer, VoiceEngine719::SdpKind::SubscriptionAnswer);
        if (!decoded)
            return;
        answer = std::move(*decoded);
    }
    Log("voice", "SubscriptionHandshakeAcked session=%s usersToMute=%s", sessionId.c_str(),
        usersToMute.empty() ? "<empty>" : usersToMute.c_str());
    GetSfu().ApplySubscriptionAnswer(senderContext, sessionId, arguments.Int64(0), answer);
}

void HandlePublishStateChange(const VoiceEngine719::ArgumentReader &arguments, uint64_t senderContext) {
    // (MuteState muteState, string sessionId)
    std::string sessionId;
    if (arguments.Count() != 2 || !arguments.String(1, sessionId)) {
        Log("voice", "Malformed PublishStateChange (args=%zu)", arguments.Count());
        return;
    }
    const int muteState = arguments.Int32(0);
    const std::optional<Sfu::PublisherInfo> updated =
        GetSfu().UpdatePublisherMute(senderContext, sessionId, muteState);
    if (!updated)
        return;

    EventArguments relay;
    relay.MuteState(muteState);
    VoiceEngine719::Send(gVoiceChatService.load(), Event::PlayerMuteStateChangedServerToClient, relay,
                         senderContext, VoiceEngine719::kTargetAllExceptSender);
    for (const Sfu::PublisherInfo &recipient : GetSfu().Publishers())
        SendPlayerMuteStatus(recipient.Key, *updated);
    GetSfu().EnsureSubscriptions();
}

void LogSubscriptionFeedStarted(const VoiceEngine719::ArgumentReader &arguments) {
    std::string sessionId;
    if (arguments.Count() == 2 && arguments.String(1, sessionId)) {
        Log("voice", "SubscriptionFeedStarted eventTag=%lld session=%s",
            static_cast<long long>(arguments.Int64(0)), sessionId.c_str());
    }
}

__int64 ProcessRemoteEventHook(uint8_t *voiceChatService, void *eventDescriptor, void *rawArguments,
                               uint64_t senderContext) {
    const std::optional<Event> event = VoiceEngine719::ClassifyIncoming(eventDescriptor);
    if (!event) {
        Log("voice", "processRemoteEvent unclassified descriptorRva=0x%llx senderContext=0x%llx",
            static_cast<unsigned long long>(VoiceEngine719::Rva(eventDescriptor)),
            static_cast<unsigned long long>(senderContext));
        return gOrigProcessRemoteEvent(voiceChatService, eventDescriptor, rawArguments, senderContext);
    }

    gVoiceChatService.store(voiceChatService);
    void *controlPlane = voiceChatService && LocalRccShared::GetExactStudio719ImageBase()
        ? *reinterpret_cast<void **>(voiceChatService + kVoiceChatServiceControlPlaneOffset)
        : nullptr;
    Log("voice", "processRemoteEvent received %s service=%p controlPlane=%p senderContext=0x%llx",
        VoiceEngine719::EventName(*event), voiceChatService, controlPlane,
        static_cast<unsigned long long>(senderContext));

    // Reply before the inherited handler, which can consume senderContext's target state.
    const VoiceEngine719::ArgumentReader arguments(rawArguments);
    switch (*event) {
    case Event::ClientVoiceCapability:
    case Event::ClientVoiceCapabilityWithConfig:
        SendJoinedVoice(senderContext, GetOrCreateParticipant(senderContext), false);
        break;
    case Event::ClientRetryJoinWithConfig:
        SendJoinedVoice(senderContext, RotateParticipant(senderContext), true);
        break;
    case Event::UpdateTurnAuthInfoRequest:
        SendUserTurnAuth(senderContext, GetOrCreateParticipant(senderContext).SessionId);
        break;
    case Event::PublishStateChange:
        HandlePublishStateChange(arguments, senderContext);
        break;
    case Event::PublishingHandshakeInitiated:
        HandlePublishingHandshakeInitiated(arguments, senderContext);
        break;
    case Event::RelayCandidatesGathered:
        HandleRelayCandidatesGathered(arguments, senderContext);
        break;
    case Event::SubscriptionHandshakeAcked:
        HandleSubscriptionHandshakeAcked(arguments, senderContext);
        break;
    case Event::SubscriptionFeedStarted:
        LogSubscriptionFeedStarted(arguments);
        break;
    default:
        break;
    }
    return gOrigProcessRemoteEvent(voiceChatService, eventDescriptor, rawArguments, senderContext);
}

template <typename Fn>
bool InstallHook(const char *label, void *target, Fn detour, Fn &original) {
    const MH_STATUS status = MH_CreateHook(target, reinterpret_cast<LPVOID>(detour),
                                           reinterpret_cast<LPVOID *>(&original));
    if (status != MH_OK) {
        Log("voice", "MH_CreateHook(%s) failed: %d", label, static_cast<int>(status));
        original = nullptr;
        return false;
    }
    Log("voice", "Hooked %s @ %p", label, target);
    return true;
}

// 0.749's copy is VoiceChatService vtable slot 2, like 0.719's, but compiled too differently to share a pattern.
constexpr uintptr_t kProcessRemoteEvent749Rva = 0x068dd960;

bool InstallProcessRemoteEventHook() {
    if (uint8_t *base749 = LocalRccShared::GetExactStudio749ImageBase())
        gProcessRemoteEvent = reinterpret_cast<process_remote_event_fn>(base749 + kProcessRemoteEvent749Rva);
    else
        gProcessRemoteEvent = reinterpret_cast<process_remote_event_fn>(ScanAny("voice.processRemoteEvent", {
            "48 89 5C 24 ? 48 89 74 24 ? 48 89 7C 24 ? 55 41 54 41 55 41 56 41 57 48 8B EC 48 81 EC 80 00 00 00 4D 8B E1 4D 8B F8 48 8B FA",
        }));
    if (!gProcessRemoteEvent ||
        !InstallHook("voice.processRemoteEvent", reinterpret_cast<void *>(gProcessRemoteEvent),
                     &ProcessRemoteEventHook, gOrigProcessRemoteEvent)) {
        gProcessRemoteEvent = nullptr;
        return false;
    }
    return true;
}
}

void VoiceChat719::InstallHooks() {
    if (!VoiceEngine719::Initialize()) {
        Log("main", "Voice bridge refuses a Studio image that is not exact 0.719 or 0.749");
        return;
    }
    const bool is749 = LocalRccShared::GetExactStudio749ImageBase() != nullptr;
    VoiceRccGates::Install(is749 ? VoiceRccGates::Studio::V749 : VoiceRccGates::Studio::V719);
    if (!InstallProcessRemoteEventHook())
        Log("main", "Could not install the %s voice control plane", VoiceEngine719::VersionName());
}

void VoiceChat719::RemoveHooks() {
    const std::pair<const char *, void *> hooks[] = {
        {"voice.processRemoteEvent", reinterpret_cast<void *>(gProcessRemoteEvent)},
    };
    for (const auto &[label, address] : hooks) {
        if (!address)
            continue;
        const MH_STATUS disabled = MH_DisableHook(address);
        if (disabled != MH_OK && disabled != MH_ERROR_DISABLED && disabled != MH_ERROR_NOT_CREATED)
            Log("main", "DisableHook(%s) during rollback failed: %d", label, static_cast<int>(disabled));
        const MH_STATUS removed = MH_RemoveHook(address);
        if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED)
            Log("main", "RemoveHook(%s) during rollback failed: %d", label, static_cast<int>(removed));
    }
}
