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
// File: VoiceCallHandler.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: The 0.574 voice-call API, answered through UserNotificationHub.
//              Shapes are documented in docs/internals/voice-chat.
#include <NoobWarrior/HttpServer/Emulator/VoiceCallHandler.h>
#include <NoobWarrior/HttpServer/Emulator/AuthUtil.h>
#include <NoobWarrior/HttpServer/Emulator/LegacySignalRHandler.h>
#include <NoobWarrior/HttpServer/Emulator/ServerEmulator.h>
#include <NoobWarrior/HttpServer/Emulator/VoiceChatHandler.h>
#include <NoobWarrior/NoobWarrior.h>
#include <NoobWarrior/Registry.h>

#include <event2/buffer.h>
#include <event2/http.h>

#include <nlohmann/json.hpp>

#if defined(NOOBWARRIOR_VOICE_SFU)
#include <NoobWarrior/VoiceSfu/Sfu.h>

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#endif

#include <map>
#include <string>
#include <vector>

using namespace NoobWarrior;

namespace {
std::string RequestPath(evhttp_request *req) {
    const evhttp_uri *uri = evhttp_request_get_evhttp_uri(req);
    const char *path = uri ? evhttp_uri_get_path(uri) : nullptr;
    std::string result = path ? path : "";
    while (result.size() > 1 && result.back() == '/')
        result.pop_back();
    return result;
}

nlohmann::json ReadJsonBody(evhttp_request *req) {
    evbuffer *input = evhttp_request_get_input_buffer(req);
    const size_t length = input ? evbuffer_get_length(input) : 0;
    std::string body(length, '\0');
    if (length > 0)
        evbuffer_copyout(input, body.data(), length);
    nlohmann::json document = nlohmann::json::parse(body, nullptr, false);
    return document.is_object() ? document : nlohmann::json::object();
}

void SendJson(evhttp_request *req, const nlohmann::json &body, int status = HTTP_OK) {
    const std::string text = body.dump();
    evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Type", "application/json");
    evbuffer *reply = evbuffer_new();
    evbuffer_add(reply, text.data(), text.size());
    evhttp_send_reply(req, status, nullptr, reply);
    evbuffer_free(reply);
}

std::string StringField(const nlohmann::json &document, const char *name) {
    const auto it = document.find(name);
    return it != document.end() && it->is_string() ? it->get<std::string>() : std::string();
}

int64_t IntegerField(const nlohmann::json &document, const char *name) {
    const auto it = document.find(name);
    if (it == document.end())
        return 0;
    if (it->is_number_integer())
        return it->get<int64_t>();
    if (it->is_string()) {
        try {
            return std::stoll(it->get<std::string>());
        } catch (...) {
        }
    }
    return 0;
}
}

#if defined(NOOBWARRIOR_VOICE_SFU)
namespace Sfu = NoobWarrior::VoiceSfu;

struct VoiceCallHandler::Impl final : Sfu::Signaling {
    enum class Negotiation { None, Add, Remove };

    struct Participant {
        std::string SessionId;
        std::string ChannelId;
        Sfu::ParticipantKey Key = 0;
        int64_t UserId = 0;
        bool Muted = true;
        Negotiation Pending = Negotiation::None;
    };

    Core *TheCore;
    LegacySignalRHandler *Notifications;
    std::mutex Mutex;
    std::map<std::string, Participant> Participants;
    Sfu::ParticipantKey NextKey = 1;
    std::unique_ptr<Sfu::Sfu> Media;

    std::mutex WorkMutex;
    std::condition_variable WorkChanged;
    std::deque<std::function<void()>> Work;
    bool Stopping = false;
    std::thread Worker;

    static Core *&LogCore() {
        static Core *core = nullptr;
        return core;
    }

    Impl(Core *core, LegacySignalRHandler *notifications) : TheCore(core), Notifications(notifications) {
        LogCore() = core;
        Sfu::Options options;
        options.AutomaticSubscriptions = false;
        Media = std::make_unique<Sfu::Sfu>(*this, [](const char *line) {
            if (Core *core = LogCore())
                core->Out("VoiceSfu", "{}", line);
        }, options);
        Worker = std::thread([this] { RunWorker(); });
    }

    ~Impl() override {
        {
            std::lock_guard lock(WorkMutex);
            Stopping = true;
        }
        WorkChanged.notify_all();
        if (Worker.joinable())
            Worker.join();
        Media.reset();
    }

    // ICE gathering blocks for seconds; keep it off the shared event loop.
    void Post(std::function<void()> task) {
        {
            std::lock_guard lock(WorkMutex);
            Work.push_back(std::move(task));
        }
        WorkChanged.notify_one();
    }

    void RunWorker() {
        for (;;) {
            std::function<void()> task;
            {
                std::unique_lock lock(WorkMutex);
                WorkChanged.wait(lock, [this] { return Stopping || !Work.empty(); });
                if (Stopping)
                    return;
                task = std::move(Work.front());
                Work.pop_front();
            }
            task();
        }
    }

    std::optional<Participant> Find(const std::string &sessionId) {
        std::lock_guard lock(Mutex);
        const auto it = Participants.find(sessionId);
        return it == Participants.end() ? std::nullopt : std::optional(it->second);
    }

    std::optional<Participant> FindByKey(Sfu::ParticipantKey key) {
        std::lock_guard lock(Mutex);
        for (const auto &[sessionId, participant] : Participants) {
            if (participant.Key == key)
                return participant;
        }
        return std::nullopt;
    }

    std::vector<Participant> ChannelMembers(const std::string &channelId) {
        std::lock_guard lock(Mutex);
        std::vector<Participant> members;
        for (const auto &[sessionId, participant] : Participants) {
            if (participant.ChannelId == channelId)
                members.push_back(participant);
        }
        return members;
    }

    void SetPending(const std::string &sessionId, Negotiation negotiation) {
        std::lock_guard lock(Mutex);
        if (auto it = Participants.find(sessionId); it != Participants.end())
            it->second.Pending = negotiation;
    }

    void Notify(const Participant &to, const std::string &type, nlohmann::json detail = nlohmann::json::object()) {
        detail["type"] = type;
        detail["sessionId"] = to.SessionId;
        detail["channelId"] = to.ChannelId;
        Notifications->Notify(to.UserId, "VoiceNotifications", detail.dump());
    }

    void NotifyOthers(const Participant &from, const std::string &type) {
        for (const Participant &member : ChannelMembers(from.ChannelId)) {
            if (member.SessionId != from.SessionId)
                Notify(member, type);
        }
    }


    bool OnPublisherMediaStarted(const Sfu::PublisherInfo &) override { return true; }

    // Not on first RTP, which a client that joins muted never sends.
    void OnPublisherConnected(const Sfu::PublisherInfo &publisher) override {
        const std::optional<Participant> participant = FindByKey(publisher.Key);
        if (!participant)
            return;
        Notify(*participant, "PublishingCompleted");
        NotifyOthers(*participant, "ParticipantsJoined");
    }

    bool OnSubscriptionAnswered(const Sfu::SubscriptionAnswered &answered) override {
        const std::optional<Participant> participant = FindByKey(answered.Target);
        if (!participant)
            return false;
        Notify(*participant, participant->Pending == Negotiation::Remove ? "SubscriptionsRemoveCompleted"
                                                                          : "SubscriptionsAddCompleted");
        SetPending(participant->SessionId, Negotiation::None);
        return true;
    }


    void Join(evhttp_request *req, int64_t userId) {
        const nlohmann::json body = ReadJsonBody(req);
        const std::string sessionId = StringField(body, "sessionId");
        if (sessionId.empty()) {
            SendJson(req, {{"error", "sessionId is required"}}, HTTP_BADREQUEST);
            return;
        }
        std::string channelId = StringField(body, "channelId");
        if (channelId.empty()) {
            const std::string reference = StringField(body, "callReferenceId");
            channelId = "nw-" + (reference.empty() ? std::string("local") : reference);
        }

        Participant participant;
        {
            std::lock_guard lock(Mutex);
            Participant &entry = Participants[sessionId];
            if (entry.Key == 0)
                entry.Key = NextKey++;
            entry.SessionId = sessionId;
            entry.ChannelId = channelId;
            entry.UserId = userId;
            participant = entry;
        }
        TheCore->Out("VoiceCall", "Session {} (userId {}) joined channel {}", sessionId, userId, channelId);
        SendJson(req, nlohmann::json::object());
        Notify(participant, "JoinedVoiceCall");
    }

    void PublishStart(evhttp_request *req, const Participant &participant) {
        const nlohmann::json body = ReadJsonBody(req);
        const std::string offer = StringField(body, "offerSdp");
        const bool muted = body.value("isMuted", true);
        SendJson(req, nlohmann::json::object());
        {
            std::lock_guard lock(Mutex);
            Participants[participant.SessionId].Muted = muted;
        }

        Post([this, participant, offer, muted] {
            Sfu::PublisherInfo identity;
            identity.Key = participant.Key;
            identity.SessionId = participant.SessionId;
            identity.UserId = participant.UserId;
            identity.ParticipantId = static_cast<int64_t>(participant.Key);
            identity.FeedId = static_cast<int64_t>(participant.Key);
            identity.MuteState = muted ? 1 : 0;
            const bool accepted = Media->AcceptPublisher(identity, offer, [&](const std::string &answer) {
                Notify(participant, "PublishingInitiated", {{"sdpAnswer", answer}});
                return true;
            });
            if (!accepted)
                Notify(participant, "PublishingInitiated", {{"failure", "The voice server could not answer the offer"}});
        });
    }

    void Trickle(evhttp_request *req, const Participant &participant, Sfu::ControlPath path) {
        evbuffer *input = evhttp_request_get_input_buffer(req);
        std::string body(evbuffer_get_length(input), '\0');
        evbuffer_copyout(input, body.data(), body.size());
        SendJson(req, nlohmann::json::object());
        Post([this, participant, path, body] {
            Media->AddRemoteCandidates(path, participant.Key, participant.SessionId,
                                       Sfu::Sdp::ParseCandidateList(body));
        });
    }

    void SetMute(evhttp_request *req, Participant participant, bool muted) {
        SendJson(req, nlohmann::json::object());
        {
            std::lock_guard lock(Mutex);
            Participants[participant.SessionId].Muted = muted;
        }
        Media->UpdatePublisherMute(participant.Key, participant.SessionId, muted ? 1 : 0);
        Notify(participant, muted ? "MuteCompleted" : "UnmuteCompleted");
        NotifyOthers(participant, muted ? "ParticipantMuted" : "ParticipantActive");
    }

    void Users(evhttp_request *req, const std::string &channelId) {
        nlohmann::json publishers = nlohmann::json::array();
        const std::vector<Sfu::PublisherInfo> live = Media->Publishers();
        for (const Participant &member : ChannelMembers(channelId)) {
            for (const Sfu::PublisherInfo &publisher : live) {
                if (publisher.Key != member.Key)
                    continue;
                publishers.push_back({
                    {"userId", member.UserId},
                    {"feedReferenceId", publisher.FeedId},
                    {"isMuted", member.Muted},
                });
            }
        }
        SendJson(req, {{"publishers", publishers}});
    }

    // DFFlagVoiceChatMultistreamSignalRFormatUpdate picks mids[0] or tracks[].mid.
    static nlohmann::json UserEntry(const Sfu::SubscriptionTrack &track) {
        return {
            {"userId", track.UserId},
            {"feedReferenceId", track.FeedId},
            {"mids", nlohmann::json::array({track.Mid})},
            {"tracks", nlohmann::json::array({{{"type", "audio"}, {"mid", track.Mid}}})},
        };
    }

    std::vector<Sfu::ParticipantKey> RequestedSources(const nlohmann::json &body) {
        std::vector<Sfu::ParticipantKey> sources;
        const auto users = body.find("subscribedUsers");
        if (users == body.end() || !users->is_array())
            return sources;
        for (const nlohmann::json &user : *users) {
            const int64_t feed = IntegerField(user, "feedReferenceId");
            if (feed > 0)
                sources.push_back(static_cast<Sfu::ParticipantKey>(feed));
        }
        return sources;
    }

    void SubscriptionsAdd(evhttp_request *req, const Participant &participant) {
        const std::vector<Sfu::ParticipantKey> sources = RequestedSources(ReadJsonBody(req));
        SendJson(req, nlohmann::json::object());
        Post([this, participant, sources] {
            const std::optional<Sfu::SubscriptionOffer> offer =
                Media->AddSources(participant.Key, participant.SessionId, sources);
            if (!offer) {
                Notify(participant, "SubscriptionsAddInitiated", {{"failure", "No requested feed could be added"}});
                return;
            }
            SetPending(participant.SessionId, Negotiation::Add);
            nlohmann::json users = nlohmann::json::array();
            for (const Sfu::SubscriptionTrack &track : offer->AddedTracks)
                users.push_back(UserEntry(track));
            Notify(participant, "SubscriptionsAddInitiated", {
                {"users", users},
                {"sdpOffer", offer->Sdp},
                {"partial", offer->AddedTracks.size() != sources.size()},
            });
        });
    }

    void SubscriptionsRemove(evhttp_request *req, const Participant &participant) {
        const std::vector<Sfu::ParticipantKey> sources = RequestedSources(ReadJsonBody(req));
        SendJson(req, nlohmann::json::object());
        Post([this, participant, sources] {
            const std::optional<Sfu::SubscriptionOffer> offer =
                Media->RemoveSources(participant.Key, participant.SessionId, sources);
            if (!offer) {
                Notify(participant, "SubscriptionsRemoveInitiated", {{"failure", "No requested feed was subscribed"}});
                return;
            }
            SetPending(participant.SessionId, Negotiation::Remove);
            nlohmann::json removed = nlohmann::json::array();
            for (const Sfu::SubscriptionTrack &track : offer->RemovedTracks)
                removed.push_back(UserEntry(track));
            Notify(participant, "SubscriptionsRemoveInitiated", {
                {"removedUsers", removed},
                {"sdpOffer", offer->Sdp},
                {"empty", false},
            });
        });
    }

    void SubscriptionsComplete(evhttp_request *req, const Participant &participant) {
        const std::string answer = StringField(ReadJsonBody(req), "sdpAnswer");
        SendJson(req, nlohmann::json::object());
        Post([this, participant, answer] {
            if (Media->ApplySubscriptionAnswer(participant.Key, participant.SessionId, 0, answer))
                return;
            const std::optional<Participant> current = Find(participant.SessionId);
            const bool removing = current && current->Pending == Negotiation::Remove;
            Notify(participant, removing ? "SubscriptionsRemoveCompleted" : "SubscriptionsAddCompleted",
                   {{"failure", "The voice server rejected the subscription answer"}});
            SetPending(participant.SessionId, Negotiation::None);
        });
    }

    void Leave(evhttp_request *req, const Participant &participant) {
        SendJson(req, nlohmann::json::object());
        {
            std::lock_guard lock(Mutex);
            Participants.erase(participant.SessionId);
        }
        TheCore->Out("VoiceCall", "Session {} left channel {}", participant.SessionId, participant.ChannelId);
        NotifyOthers(participant, "ParticipantsLeft");
        Post([this, participant] { Media->RemoveParticipant(participant.Key); });
    }
};
#else
struct VoiceCallHandler::Impl {};
#endif

VoiceCallHandler::VoiceCallHandler(ServerEmulator *emulator, LegacySignalRHandler *notifications,
                                   VoiceChatHandler *turn)
    : mEmulator(emulator), mNotifications(notifications), mTurn(turn) {}

VoiceCallHandler::~VoiceCallHandler() = default;

void VoiceCallHandler::OnRequest(evhttp_request *req, void *) {
    const std::string path = RequestPath(req);
    mCore->Out("VoiceCall", "Requested {}", path);

    if (path == "/v1/clientlog") {
        evhttp_send_reply(req, HTTP_OK, nullptr, nullptr);
        return;
    }
    if (path == "/v1/turn/auth") {
        const std::optional<nlohmann::json> credentials = mTurn ? mTurn->IssueTurnCredentials() : std::nullopt;
        if (!credentials) {
            evhttp_send_error(req, HTTP_SERVUNAVAIL, nullptr);
            return;
        }
        SendJson(req, *credentials);
        return;
    }

#if defined(NOOBWARRIOR_VOICE_SFU)
    if (!mImpl)
        mImpl = std::make_unique<Impl>(mCore, mNotifications);

    if (path == "/v1/calls/join" || path == "/v2/calls/join") {
        Registry *registry = mCore->GetRegistry();
        int64_t userId = registry->GetKeyValue<int64_t>("user.id").value_or(1);
        if (registry->GetKeyValue<bool>("emu.auth.enabled").value_or(false)) {
            if (std::optional<AuthUtil::SessionUser> user = mEmulator->ResolveJoiningUser(req))
                userId = user->id;
        }
        mImpl->Join(req, userId);
        return;
    }

    if (path.starts_with("/v1/calls/") && path.ends_with("/users")) {
        const std::string channelId = path.substr(10, path.size() - 10 - 6);
        mImpl->Users(req, channelId);
        return;
    }

    const nlohmann::json body = ReadJsonBody(req);
    const std::optional<Impl::Participant> participant = mImpl->Find(StringField(body, "sessionId"));
    if (!participant) {
        mCore->Out("VoiceCall", "{} names no joined voice session", path);
        SendJson(req, {{"error", "Unknown voice session"}}, HTTP_NOTFOUND);
        return;
    }

    if (path == "/v1/calls/publish/start")
        mImpl->PublishStart(req, *participant);
    else if (path == "/v1/calls/publish/trickle")
        mImpl->Trickle(req, *participant, VoiceSfu::ControlPath::Publish);
    else if (path == "/v1/calls/publish/pause")
        mImpl->SetMute(req, *participant, true);
    else if (path == "/v1/calls/publish/resume")
        mImpl->SetMute(req, *participant, false);
    else if (path == "/v3/calls/subscriptions/add/start")
        mImpl->SubscriptionsAdd(req, *participant);
    else if (path == "/v3/calls/subscriptions/remove/start")
        mImpl->SubscriptionsRemove(req, *participant);
    else if (path == "/v3/calls/subscriptions/add/complete" || path == "/v3/calls/subscriptions/remove/complete")
        mImpl->SubscriptionsComplete(req, *participant);
    else if (path == "/v3/calls/subscriptions/trickle")
        mImpl->Trickle(req, *participant, VoiceSfu::ControlPath::Subscribe);
    else if (path == "/v1/calls/leave")
        mImpl->Leave(req, *participant);
    else
        SendJson(req, nlohmann::json::object());
#else
    evhttp_send_error(req, HTTP_SERVUNAVAIL, "Voice calls need a build with the voice SFU");
#endif
}
