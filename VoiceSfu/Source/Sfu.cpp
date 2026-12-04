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
// File: Sfu.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Engine-neutral WebRTC selective forwarding unit for Roblox voice.
#include <NoobWarrior/VoiceSfu/Sfu.h>

#include <rtc/rtc.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <memory>
#include <mutex>

namespace NoobWarrior::VoiceSfu {
namespace {
enum class Completion : uint8_t { Pending, Dispatching, Dispatched };

struct PeerWait {
    std::mutex Mutex;
    std::condition_variable Changed;
    bool GatheringComplete = false;
    bool Failed = false;

    void MarkFailed() {
        { std::lock_guard lock(Mutex); Failed = true; }
        Changed.notify_all();
    }
    void MarkGathered() {
        { std::lock_guard lock(Mutex); GatheringComplete = true; }
        Changed.notify_all();
    }
    bool IsFailed() {
        std::lock_guard lock(Mutex);
        return Failed;
    }
    bool WaitForGathering(int timeoutMs) {
        std::unique_lock lock(Mutex);
        Changed.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                         [this] { return GatheringComplete || Failed; });
        return GatheringComplete && !Failed;
    }
};

std::optional<std::string> ReadLocalDescription(int peer) {
    const int size = rtcGetLocalDescription(peer, nullptr, 0);
    if (size <= 1)
        return std::nullopt;
    std::vector<char> buffer(static_cast<size_t>(size));
    const int copied = rtcGetLocalDescription(peer, buffer.data(), static_cast<int>(buffer.size()));
    if (copied <= 1)
        return std::nullopt;
    return std::string(buffer.data(), static_cast<size_t>(copied - 1));
}
}

struct Sfu::Impl {
    struct Publisher {
        Impl *Owner = nullptr;
        int Peer = -1;
        PublisherInfo Info;
        std::string Offer;
        std::atomic<int> MuteState {1};
        std::atomic<int> IncomingTrack {-1};
        PeerWait Wait;
        std::atomic<Completion> MediaStarted {Completion::Pending};
        std::atomic<bool> NothingToSubscribeSent {false};
        std::atomic<bool> ConnectedNotified {false};
        std::atomic<uint64_t> ReceivedPackets {0};

        PublisherInfo Snapshot() const {
            PublisherInfo info = Info;
            info.MuteState = MuteState.load();
            return info;
        }
    };

    struct Subscription;
    struct Route {
        Subscription *Parent = nullptr;
        SubscriptionTrack Track;
        int RtcTrack = -1;
        int MidExtensionId = -1;
        std::string SourceMid;
        // A removed route keeps its media section, and so its mid, until the peer closes.
        std::atomic<bool> Removed {false};
        std::atomic<uint64_t> ForwardedPackets {0};
        std::atomic<uint64_t> DroppedPackets {0};
        std::atomic<uint64_t> FeedbackPackets {0};
    };

    struct Subscription {
        Impl *Owner = nullptr;
        int Peer = -1;
        ParticipantKey Key = 0;
        std::string SessionId;
        int64_t EventTag = 0;
        std::vector<std::unique_ptr<Route>> Routes;
        PeerWait Wait;
        std::atomic<bool> AnswerApplied {false};
        std::atomic<bool> NegotiationPending {false};
        std::atomic<bool> CompletionSent {false};
    };

    Signaling &Sig;
    LogSink Sink;
    Options Opts;
    mutable std::mutex Mutex;
    std::vector<Publisher *> Publishers;
    std::vector<Publisher *> RetiredPublishers;
    std::vector<Subscription *> Subscriptions;
    std::vector<Subscription *> RetiredSubscriptions;
    std::atomic<int64_t> NextEventTag {1};

    Impl(Signaling &signaling, LogSink sink, Options options)
        : Sig(signaling), Sink(sink), Opts(std::move(options)) {}

    void Log(const char *format, ...) const {
        if (!Sink)
            return;
        char line[1024];
        va_list args;
        va_start(args, format);
        std::vsnprintf(line, sizeof(line), format, args);
        va_end(args);
        Sink(line);
    }

    int CreatePeer(bool manualNegotiation) const {
        std::vector<const char *> servers;
        servers.reserve(Opts.IceServers.size());
        for (const std::string &server : Opts.IceServers)
            servers.push_back(server.c_str());

        rtcConfiguration configuration {};
        configuration.iceServers = servers.empty() ? nullptr : servers.data();
        configuration.iceServersCount = static_cast<int>(servers.size());
        configuration.forceMediaTransport = true;
        configuration.disableAutoNegotiation = manualNegotiation;
        return rtcCreatePeerConnection(&configuration);
    }


    static void OnPublisherState(int peer, rtcState state, void *user) {
        auto *publisher = static_cast<Publisher *>(user);
        if (!publisher)
            return;
        publisher->Owner->Log("publishing peer=%d state=%d", peer, static_cast<int>(state));
        if (state == RTC_FAILED || state == RTC_CLOSED)
            publisher->Wait.MarkFailed();
        if (state == RTC_CONNECTED && !publisher->ConnectedNotified.exchange(true))
            publisher->Owner->Sig.OnPublisherConnected(publisher->Snapshot());
    }

    static void OnPublisherIceState(int peer, rtcIceState state, void *user) {
        auto *publisher = static_cast<Publisher *>(user);
        if (!publisher)
            return;
        publisher->Owner->Log("publishing peer=%d ICE state=%d", peer, static_cast<int>(state));
        if (state == RTC_ICE_FAILED)
            publisher->Wait.MarkFailed();
    }

    static void OnPublisherGathering(int, rtcGatheringState state, void *user) {
        auto *publisher = static_cast<Publisher *>(user);
        if (publisher && state == RTC_GATHERING_COMPLETE)
            publisher->Wait.MarkGathered();
    }

    static void OnPublisherTrack(int peer, int track, void *user) {
        auto *publisher = static_cast<Publisher *>(user);
        if (!publisher)
            return;
        publisher->Owner->Log("publishing peer=%d accepted remote audio track=%d", peer, track);
        publisher->IncomingTrack.store(track);
        rtcSetUserPointer(track, publisher);
        const int result = rtcSetMessageCallback(track, &OnPublisherPacket);
        if (result < 0)
            publisher->Owner->Log("publishing track=%d message callback failed result=%d", track, result);
    }

    static void OnPublisherPacket(int track, const char *message, int size, void *user) {
        auto *publisher = static_cast<Publisher *>(user);
        if (publisher && message && size > 0)
            publisher->Owner->ForwardPublisherPacket(*publisher, track, message, size);
    }

    static void OnSubscriptionState(int peer, rtcState state, void *user) {
        auto *subscription = static_cast<Subscription *>(user);
        if (!subscription)
            return;
        subscription->Owner->Log("subscription peer=%d state=%d session=%s", peer,
                                 static_cast<int>(state), subscription->SessionId.c_str());
        if (state == RTC_FAILED || state == RTC_CLOSED)
            subscription->Wait.MarkFailed();
    }

    static void OnSubscriptionIceState(int peer, rtcIceState state, void *user) {
        auto *subscription = static_cast<Subscription *>(user);
        if (!subscription)
            return;
        subscription->Owner->Log("subscription peer=%d ICE state=%d session=%s", peer,
                                 static_cast<int>(state), subscription->SessionId.c_str());
        if (state == RTC_ICE_FAILED)
            subscription->Wait.MarkFailed();
    }

    static void OnSubscriptionGathering(int, rtcGatheringState state, void *user) {
        auto *subscription = static_cast<Subscription *>(user);
        if (subscription && state == RTC_GATHERING_COMPLETE)
            subscription->Wait.MarkGathered();
    }

    static void OnRouteOpened(int track, void *user) {
        auto *route = static_cast<Route *>(user);
        if (!route)
            return;
        route->Parent->Owner->Log(
            "subscription track=%d opened targetSession=%s sourceUserId=%lld ssrc=%u", track,
            route->Parent->SessionId.c_str(), static_cast<long long>(route->Track.UserId),
            route->Track.Ssrc);
    }

    static void OnRouteFeedback(int track, const char *message, int size, void *user) {
        auto *route = static_cast<Route *>(user);
        if (route && message && size > 0)
            route->Parent->Owner->ForwardFeedback(*route, track, message, size);
    }


    void ForwardPublisherPacket(Publisher &publisher, int track, const char *message, int size) {
        const uint64_t packet = publisher.ReceivedPackets.fetch_add(1) + 1;
        NotifyMediaStarted(publisher);

        uint64_t forwarded = 0;
        uint64_t dropped = 0;
        {
            // Keeps a subscription from being retired while rtcSendMessage queues.
            std::lock_guard lock(Mutex);
            for (Subscription *subscription : Subscriptions) {
                if (!subscription->AnswerApplied.load())
                    continue;
                for (const auto &route : subscription->Routes) {
                    if (route->Track.Source != publisher.Info.Key || route->RtcTrack < 0 ||
                        route->Removed.load()) {
                        continue;
                    }

                    const char *outgoing = message;
                    std::vector<char> rewritten;
                    if (route->Track.Mid != route->SourceMid && route->MidExtensionId > 0) {
                        rewritten.assign(message, message + size);
                        if (Sdp::RewriteRtpMid(rewritten, route->MidExtensionId, route->Track.Mid))
                            outgoing = rewritten.data();
                    }

                    const int result = rtcIsOpen(route->RtcTrack)
                        ? rtcSendMessage(route->RtcTrack, outgoing, size)
                        : RTC_ERR_NOT_AVAIL;
                    if (result >= 0) {
                        ++forwarded;
                        route->ForwardedPackets.fetch_add(1);
                        continue;
                    }
                    ++dropped;
                    const uint64_t routeDropped = route->DroppedPackets.fetch_add(1) + 1;
                    if (routeDropped <= 5 || routeDropped % 500 == 0) {
                        Log("subscription track=%d could not forward sourceSession=%s targetSession=%s result=%d dropped=%llu",
                            route->RtcTrack, publisher.Info.SessionId.c_str(),
                            subscription->SessionId.c_str(), result,
                            static_cast<unsigned long long>(routeDropped));
                    }
                }
            }
        }
        if (packet <= 5 || packet % 5000 == 0) {
            Log("publishing track=%d media packet=%llu size=%d session=%s fanout=%llu dropped=%llu",
                track, static_cast<unsigned long long>(packet), size,
                publisher.Info.SessionId.c_str(), static_cast<unsigned long long>(forwarded),
                static_cast<unsigned long long>(dropped));
        }
    }

    void NotifyMediaStarted(Publisher &publisher) {
        Completion expected = Completion::Pending;
        if (publisher.MediaStarted.compare_exchange_strong(expected, Completion::Dispatching)) {
            const bool sent = Sig.OnPublisherMediaStarted(publisher.Snapshot());
            publisher.MediaStarted.store(sent ? Completion::Dispatched : Completion::Pending);
        }
        if (publisher.MediaStarted.load() != Completion::Dispatched ||
            publisher.NothingToSubscribeSent.load()) {
            return;
        }

        // A lone participant still has to complete its initial subscription.
        bool hasRemotePublisher = false;
        {
            std::lock_guard lock(Mutex);
            hasRemotePublisher = std::any_of(Publishers.begin(), Publishers.end(),
                [&](const Publisher *other) { return other->Info.Key != publisher.Info.Key; });
        }
        bool notSent = false;
        if (!hasRemotePublisher &&
            publisher.NothingToSubscribeSent.compare_exchange_strong(notSent, true) &&
            !Sig.OnNothingToSubscribe(publisher.Snapshot())) {
            publisher.NothingToSubscribeSent.store(false);
        }
    }

    void ForwardFeedback(Route &route, int track, const char *message, int size) {
        if (!Sdp::IsRtcp(message, static_cast<size_t>(size))) {
            Log("ignored non-RTCP packet on send-only subscription track=%d size=%d", track, size);
            return;
        }

        int publishingTrack = -1;
        int result = RTC_ERR_NOT_AVAIL;
        {
            std::lock_guard lock(Mutex);
            for (Publisher *publisher : Publishers) {
                if (publisher->Info.Key != route.Track.Source)
                    continue;
                publishingTrack = publisher->IncomingTrack.load();
                if (publishingTrack >= 0 && rtcIsOpen(publishingTrack))
                    result = rtcSendMessage(publishingTrack, message, size);
                break;
            }
        }

        const uint64_t packet = route.FeedbackPackets.fetch_add(1) + 1;
        if (packet <= 5 || packet % 5000 == 0 || result < 0) {
            Log("forwarded subscription RTCP packet=%llu size=%d subscriptionTrack=%d publishingTrack=%d result=%d targetSession=%s",
                static_cast<unsigned long long>(packet), size, track, publishingTrack, result,
                route.Parent->SessionId.c_str());
        }
    }


    void Retire(Publisher *publisher) {
        const int track = publisher->IncomingTrack.exchange(-1);
        if (track >= 0) {
            rtcSetMessageCallback(track, nullptr);
            rtcSetUserPointer(track, nullptr);
        }
        if (publisher->Peer < 0)
            return;
        const int peer = publisher->Peer;
        rtcSetTrackCallback(peer, nullptr);
        rtcSetGatheringStateChangeCallback(peer, nullptr);
        rtcSetIceStateChangeCallback(peer, nullptr);
        rtcSetStateChangeCallback(peer, nullptr);
        rtcSetUserPointer(peer, nullptr);
        rtcClosePeerConnection(peer);
        rtcDeletePeerConnection(peer);
        publisher->Peer = -1;
        Log("destroyed publishing peer=%d session=%s", peer, publisher->Info.SessionId.c_str());
    }

    void Retire(Subscription *subscription) {
        for (const auto &route : subscription->Routes) {
            if (route->RtcTrack < 0)
                continue;
            rtcSetOpenCallback(route->RtcTrack, nullptr);
            rtcSetMessageCallback(route->RtcTrack, nullptr);
            rtcSetUserPointer(route->RtcTrack, nullptr);
            rtcDeleteTrack(route->RtcTrack);
            route->RtcTrack = -1;
        }
        if (subscription->Peer < 0)
            return;
        const int peer = subscription->Peer;
        rtcSetGatheringStateChangeCallback(peer, nullptr);
        rtcSetIceStateChangeCallback(peer, nullptr);
        rtcSetStateChangeCallback(peer, nullptr);
        rtcSetUserPointer(peer, nullptr);
        rtcClosePeerConnection(peer);
        rtcDeletePeerConnection(peer);
        subscription->Peer = -1;
        Log("destroyed subscription peer=%d session=%s", peer, subscription->SessionId.c_str());
    }

    template <typename T>
    void Discard(std::unique_ptr<T> &object) {
        Retire(object.get());
        object.reset();
    }

    void RetireAllSubscriptionsLocked(std::vector<Subscription *> &retired) {
        retired.insert(retired.end(), Subscriptions.begin(), Subscriptions.end());
        RetiredSubscriptions.insert(RetiredSubscriptions.end(), Subscriptions.begin(), Subscriptions.end());
        Subscriptions.clear();
    }

    template <typename Predicate>
    void RetireSubscriptionsLocked(std::vector<Subscription *> &retired, Predicate predicate) {
        std::erase_if(Subscriptions, [&](Subscription *subscription) {
            if (!predicate(subscription))
                return false;
            retired.push_back(subscription);
            RetiredSubscriptions.push_back(subscription);
            return true;
        });
    }

    void PruneFailed() {
        std::vector<Publisher *> retiredPublishers;
        std::vector<Subscription *> retiredSubscriptions;
        {
            std::lock_guard lock(Mutex);
            std::erase_if(Publishers, [&](Publisher *publisher) {
                if (publisher->Peer >= 0 && !publisher->Wait.IsFailed())
                    return false;
                retiredPublishers.push_back(publisher);
                return true;
            });
            RetiredPublishers.insert(RetiredPublishers.end(), retiredPublishers.begin(),
                                     retiredPublishers.end());

            if (!retiredPublishers.empty() && Opts.AutomaticSubscriptions) {
                RetireAllSubscriptionsLocked(retiredSubscriptions);
            } else {
                RetireSubscriptionsLocked(retiredSubscriptions, [&](Subscription *subscription) {
                    const bool ownerFailed = std::any_of(retiredPublishers.begin(), retiredPublishers.end(),
                        [&](const Publisher *publisher) { return publisher->Info.Key == subscription->Key; });
                    return ownerFailed || subscription->Peer < 0 || subscription->Wait.IsFailed();
                });
            }
        }

        for (Publisher *publisher : retiredPublishers)
            Retire(publisher);
        for (Subscription *subscription : retiredSubscriptions)
            Retire(subscription);
        if (!retiredPublishers.empty() || !retiredSubscriptions.empty()) {
            Log("pruned failed voice peers publishers=%zu subscriptions=%zu",
                retiredPublishers.size(), retiredSubscriptions.size());
        }
    }


    std::unique_ptr<Publisher> CreatePublisher(PublisherInfo identity, const std::string &offer,
                                               std::string &answer) {
        auto publisher = std::make_unique<Publisher>();
        publisher->Owner = this;
        publisher->Info = std::move(identity);
        publisher->MuteState.store(publisher->Info.MuteState);
        publisher->Offer = offer;
        publisher->Peer = CreatePeer(false);
        if (publisher->Peer < 0) {
            Log("could not create publishing peer result=%d", publisher->Peer);
            return nullptr;
        }

        const int peer = publisher->Peer;
        rtcSetUserPointer(peer, publisher.get());
        const bool callbacksReady =
            rtcSetStateChangeCallback(peer, &OnPublisherState) >= 0 &&
            rtcSetIceStateChangeCallback(peer, &OnPublisherIceState) >= 0 &&
            rtcSetGatheringStateChangeCallback(peer, &OnPublisherGathering) >= 0 &&
            rtcSetTrackCallback(peer, &OnPublisherTrack) >= 0;
        if (!callbacksReady) {
            Log("could not register publishing peer callbacks");
            Discard(publisher);
            return nullptr;
        }

        const int remoteResult = rtcSetRemoteDescription(peer, offer.c_str(), "offer");
        if (remoteResult < 0) {
            Log("rejected publishing offer result=%d", remoteResult);
            Discard(publisher);
            return nullptr;
        }
        if (!publisher->Wait.WaitForGathering(Opts.GatheringTimeoutMs)) {
            Log("publishing answer gathering did not complete peer=%d failed=%d", peer,
                publisher->Wait.IsFailed() ? 1 : 0);
            Discard(publisher);
            return nullptr;
        }

        std::optional<std::string> localAnswer = ReadLocalDescription(peer);
        if (!localAnswer) {
            Log("no local publishing answer peer=%d", peer);
            Discard(publisher);
            return nullptr;
        }
        const std::optional<uint32_t> ssrc = Sdp::EchoAudioSsrcIntoAnswer(offer, *localAnswer);
        if (!ssrc) {
            Log("publishing offer or answer has no usable audio SSRC");
            Discard(publisher);
            return nullptr;
        }
        if (localAnswer->find("a=candidate:") == std::string::npos) {
            Log("publishing answer has no ICE candidate; the client cannot establish media transport");
            Discard(publisher);
            return nullptr;
        }
        publisher->Info.Ssrc = *ssrc;
        answer = std::move(*localAnswer);
        return publisher;
    }

    bool AcceptPublisher(PublisherInfo identity, const std::string &offer,
                         const std::function<bool(const std::string &)> &deliverAnswer) {
        std::string answer;
        std::unique_ptr<Publisher> created = CreatePublisher(std::move(identity), offer, answer);
        if (!created)
            return false;
        if (!deliverAnswer(answer)) {
            Discard(created);
            return false;
        }

        Publisher *active = created.release();
        std::vector<Publisher *> replaced;
        std::vector<Subscription *> rebuilt;
        {
            std::lock_guard lock(Mutex);
            std::erase_if(Publishers, [&](Publisher *candidate) {
                const bool sameKey = candidate->Info.Key == active->Info.Key;
                const bool sameUser = active->Info.UserId > 0 &&
                    candidate->Info.UserId == active->Info.UserId;
                if (!sameKey && !sameUser)
                    return false;
                replaced.push_back(candidate);
                return true;
            });
            RetiredPublishers.insert(RetiredPublishers.end(), replaced.begin(), replaced.end());

            // Keeping old routes leaves a reconnected microphone inaudible.
            if (!replaced.empty()) {
                if (Opts.AutomaticSubscriptions) {
                    RetireAllSubscriptionsLocked(rebuilt);
                } else {
                    RetireSubscriptionsLocked(rebuilt, [&](const Subscription *subscription) {
                        return std::any_of(replaced.begin(), replaced.end(), [&](const Publisher *old) {
                            return old->Info.Key == subscription->Key;
                        });
                    });
                }
            }
            Publishers.push_back(active);
        }

        for (Publisher *publisher : replaced)
            Retire(publisher);
        for (Subscription *subscription : rebuilt)
            Retire(subscription);
        if (!replaced.empty()) {
            Log("replaced publisher userId=%lld key=0x%llx oldPublishers=%zu rebuiltSubscriptions=%zu",
                static_cast<long long>(active->Info.UserId),
                static_cast<unsigned long long>(active->Info.Key), replaced.size(), rebuilt.size());
        }
        Log("registered publisher participantId=%lld userId=%lld feedId=%lld ssrc=%u session=%s key=0x%llx",
            static_cast<long long>(active->Info.ParticipantId),
            static_cast<long long>(active->Info.UserId), static_cast<long long>(active->Info.FeedId),
            active->Info.Ssrc, active->Info.SessionId.c_str(),
            static_cast<unsigned long long>(active->Info.Key));

        // An already-muted remote client never sends another event to trigger this.
        EnsureSubscriptions();
        return true;
    }


    std::unique_ptr<Route> CreateRoute(Subscription &subscription, const Publisher &source,
                                       size_t index) {
        auto route = std::make_unique<Route>();
        route->Parent = &subscription;
        route->Track.Source = source.Info.Key;
        route->Track.UserId = source.Info.UserId;
        route->Track.FeedId = source.Info.FeedId;
        route->Track.Ssrc = source.Info.Ssrc;
        route->Track.Mid = std::to_string(index);

        const std::optional<Sdp::SubscriptionTrackDescription> description =
            Sdp::BuildSubscriptionTrack(source.Offer, route->Track.Mid);
        if (!description) {
            Log("could not derive subscription media description from source session=%s",
                source.Info.SessionId.c_str());
            return nullptr;
        }
        route->SourceMid = description->SourceMid;
        route->MidExtensionId = description->MidExtensionId;
        route->RtcTrack = rtcAddTrack(subscription.Peer, description->MediaDescription.c_str());
        if (route->RtcTrack < 0) {
            Log("rejected subscription track sourceSession=%s mid=%s result=%d",
                source.Info.SessionId.c_str(), route->Track.Mid.c_str(), route->RtcTrack);
            return nullptr;
        }
        rtcSetUserPointer(route->RtcTrack, route.get());
        rtcSetOpenCallback(route->RtcTrack, &OnRouteOpened);
        rtcSetMessageCallback(route->RtcTrack, &OnRouteFeedback);
        Log("added subscription route targetSession=%s sourceSession=%s userId=%lld feedId=%lld ssrc=%u sourceMid=%s targetMid=%s midExt=%d track=%d",
            subscription.SessionId.c_str(), source.Info.SessionId.c_str(),
            static_cast<long long>(route->Track.UserId), static_cast<long long>(route->Track.FeedId),
            route->Track.Ssrc, route->SourceMid.c_str(), route->Track.Mid.c_str(),
            route->MidExtensionId, route->RtcTrack);
        return route;
    }

    std::unique_ptr<Subscription> CreateSubscription(ParticipantKey key, const std::string &sessionId,
                                                     const std::vector<Publisher *> &sources,
                                                     SubscriptionOffer &offer) {
        auto subscription = std::make_unique<Subscription>();
        subscription->Owner = this;
        subscription->Key = key;
        subscription->SessionId = sessionId;
        subscription->EventTag = NextEventTag.fetch_add(1);
        subscription->Peer = CreatePeer(true);
        if (subscription->Peer < 0) {
            Log("could not create subscription peer result=%d", subscription->Peer);
            return nullptr;
        }

        const int peer = subscription->Peer;
        rtcSetUserPointer(peer, subscription.get());
        const bool callbacksReady =
            rtcSetStateChangeCallback(peer, &OnSubscriptionState) >= 0 &&
            rtcSetIceStateChangeCallback(peer, &OnSubscriptionIceState) >= 0 &&
            rtcSetGatheringStateChangeCallback(peer, &OnSubscriptionGathering) >= 0;
        if (!callbacksReady) {
            Log("could not register subscription callbacks");
            Discard(subscription);
            return nullptr;
        }

        offer = {};
        for (const Publisher *source : sources) {
            if (subscription->Routes.size() >= Opts.MaxTracksPerSubscription)
                break;
            if (source->Info.Ssrc == 0)
                continue;
            std::unique_ptr<Route> route = CreateRoute(*subscription, *source, subscription->Routes.size());
            if (!route)
                continue;
            offer.AddedTracks.push_back(route->Track);
            subscription->Routes.push_back(std::move(route));
        }
        if (subscription->Routes.empty()) {
            Log("no usable publisher tracks for subscription session=%s", sessionId.c_str());
            Discard(subscription);
            return nullptr;
        }

        const int offerResult = rtcSetLocalDescription(peer, "offer");
        if (offerResult < 0) {
            Log("could not create subscription offer peer=%d result=%d", peer, offerResult);
            Discard(subscription);
            return nullptr;
        }
        if (!subscription->Wait.WaitForGathering(Opts.GatheringTimeoutMs)) {
            Log("subscription offer gathering did not complete peer=%d failed=%d", peer,
                subscription->Wait.IsFailed() ? 1 : 0);
            Discard(subscription);
            return nullptr;
        }
        std::optional<std::string> sdp = ReadLocalDescription(peer);
        if (!sdp || sdp->find("a=candidate:") == std::string::npos) {
            Log("subscription offer has no ICE candidate; the client cannot establish media transport");
            Discard(subscription);
            return nullptr;
        }

        offer.Target = subscription->Key;
        offer.SessionId = subscription->SessionId;
        offer.EventTag = subscription->EventTag;
        offer.IsNewConnection = true;
        offer.Sdp = std::move(*sdp);
        return subscription;
    }

    bool AddRoutesAndOffer(Subscription &subscription, const std::vector<Publisher *> &sources,
                           SubscriptionOffer &offer) {
        offer = {};
        for (const Publisher *source : sources) {
            if (source->Info.Ssrc == 0)
                continue;
            size_t index = 0;
            {
                std::lock_guard lock(Mutex);
                index = subscription.Routes.size();
                const bool routed = std::any_of(subscription.Routes.begin(), subscription.Routes.end(),
                    [&](const auto &route) { return route->Track.Source == source->Info.Key && !route->Removed.load(); });
                if (routed || index >= Opts.MaxTracksPerSubscription)
                    continue;
            }
            std::unique_ptr<Route> route = CreateRoute(subscription, *source, index);
            if (!route)
                continue;
            offer.AddedTracks.push_back(route->Track);
            std::lock_guard lock(Mutex);
            subscription.Routes.push_back(std::move(route));
        }
        if (offer.AddedTracks.empty())
            return false;
        return CreateReoffer(subscription, offer);
    }

    bool CreateReoffer(Subscription &subscription, SubscriptionOffer &offer) {
        const int offerResult = rtcSetLocalDescription(subscription.Peer, "offer");
        if (offerResult < 0) {
            Log("could not create renegotiated subscription offer peer=%d result=%d",
                subscription.Peer, offerResult);
            return false;
        }
        std::optional<std::string> sdp = ReadLocalDescription(subscription.Peer);
        if (!sdp) {
            Log("no renegotiated subscription offer peer=%d", subscription.Peer);
            return false;
        }

        subscription.EventTag = NextEventTag.fetch_add(1);
        subscription.CompletionSent.store(false);
        subscription.NegotiationPending.store(true);
        offer.Target = subscription.Key;
        offer.SessionId = subscription.SessionId;
        offer.EventTag = subscription.EventTag;
        offer.IsNewConnection = false;
        offer.Sdp = std::move(*sdp);
        return true;
    }

    bool Renegotiate(Subscription &subscription, const std::vector<Publisher *> &sources) {
        if (subscription.Peer < 0 || sources.empty() || subscription.NegotiationPending.load())
            return false;
        SubscriptionOffer offer;
        if (!AddRoutesAndOffer(subscription, sources, offer))
            return false;
        if (!Sig.SendSubscriptionOffer(offer)) {
            subscription.NegotiationPending.store(false);
            return false;
        }
        return true;
    }

    void EnsureSubscriptions() {
        PruneFailed();
        if (!Opts.AutomaticSubscriptions)
            return;

        std::vector<Publisher *> publishers;
        {
            std::lock_guard lock(Mutex);
            publishers = Publishers;
        }

        for (Publisher *target : publishers) {
            Subscription *existing = nullptr;
            std::vector<Publisher *> missing;
            {
                std::lock_guard lock(Mutex);
                for (Subscription *subscription : Subscriptions) {
                    if (subscription->Key == target->Info.Key) {
                        existing = subscription;
                        break;
                    }
                }
                if (existing) {
                    for (Publisher *source : publishers) {
                        if (source == target)
                            continue;
                        const bool routed = std::any_of(existing->Routes.begin(), existing->Routes.end(),
                            [&](const auto &route) { return route->Track.Source == source->Info.Key; });
                        if (!routed)
                            missing.push_back(source);
                    }
                }
            }

            if (existing) {
                if (missing.empty())
                    continue;
                if (existing->NegotiationPending.load()) {
                    Log("subscription session=%s deferred %zu new source(s) while eventTag=%lld is pending",
                        target->Info.SessionId.c_str(), missing.size(),
                        static_cast<long long>(existing->EventTag));
                } else if (!Renegotiate(*existing, missing)) {
                    Log("subscription session=%s could not renegotiate %zu new source(s)",
                        target->Info.SessionId.c_str(), missing.size());
                }
                continue;
            }

            std::vector<Publisher *> sources;
            for (Publisher *source : publishers) {
                if (source != target)
                    sources.push_back(source);
            }
            if (sources.empty())
                continue;

            SubscriptionOffer offer;
            std::unique_ptr<Subscription> created =
                CreateSubscription(target->Info.Key, target->Info.SessionId, sources, offer);
            if (!created)
                continue;

            Subscription *active = created.get();
            {
                std::lock_guard lock(Mutex);
                const bool raced = std::any_of(Subscriptions.begin(), Subscriptions.end(),
                    [&](const Subscription *other) { return other->Key == active->Key; });
                if (!raced) {
                    Subscriptions.push_back(active);
                    created.release();
                }
            }
            if (created) {
                Discard(created);
                continue;
            }

            active->NegotiationPending.store(true);
            if (Sig.SendSubscriptionOffer(offer))
                continue;
            active->NegotiationPending.store(false);
            {
                std::lock_guard lock(Mutex);
                std::erase(Subscriptions, active);
                RetiredSubscriptions.push_back(active);
            }
            Retire(active);
        }
    }

    bool ApplySubscriptionAnswer(ParticipantKey key, std::string_view sessionId, int64_t eventTag,
                                 const std::string &answer) {
        Subscription *subscription = nullptr;
        {
            std::lock_guard lock(Mutex);
            for (Subscription *candidate : Subscriptions) {
                if (candidate->Key == key && (eventTag <= 0 || candidate->EventTag == eventTag) &&
                    (sessionId.empty() || candidate->SessionId == sessionId)) {
                    subscription = candidate;
                    break;
                }
            }
        }
        if (!subscription || subscription->Peer < 0) {
            Log("subscription answer has no matching peer key=0x%llx session=%.*s eventTag=%lld",
                static_cast<unsigned long long>(key), static_cast<int>(sessionId.size()),
                sessionId.data(), static_cast<long long>(eventTag));
            return false;
        }
        if (answer.empty()) {
            Log("subscription answer is empty peer=%d", subscription->Peer);
            return false;
        }

        const int result = rtcSetRemoteDescription(subscription->Peer, answer.c_str(), "answer");
        subscription->NegotiationPending.store(false);
        if (result < 0) {
            Log("rejected subscription answer peer=%d session=%s eventTag=%lld result=%d",
                subscription->Peer, subscription->SessionId.c_str(),
                static_cast<long long>(subscription->EventTag), result);
            return false;
        }
        subscription->AnswerApplied.store(true);
        Log("applied subscription answer peer=%d session=%s eventTag=%lld", subscription->Peer,
            subscription->SessionId.c_str(), static_cast<long long>(subscription->EventTag));

        if (!subscription->CompletionSent.exchange(true)) {
            SubscriptionAnswered answered;
            answered.Target = subscription->Key;
            answered.SessionId = subscription->SessionId;
            answered.EventTag = subscription->EventTag;
            {
                std::lock_guard lock(Mutex);
                for (const auto &route : subscription->Routes) {
                    for (const Publisher *publisher : Publishers) {
                        if (publisher->Info.Key == route->Track.Source) {
                            answered.Sources.push_back(publisher->Snapshot());
                            break;
                        }
                    }
                }
            }
            if (!Sig.OnSubscriptionAnswered(answered))
                subscription->CompletionSent.store(false);
        }
        EnsureSubscriptions();
        return true;
    }

    size_t AddRemoteCandidates(ControlPath path, ParticipantKey key, std::string_view sessionId,
                               const std::vector<Sdp::IceCandidate> &candidates) {
        int peer = -1;
        {
            std::lock_guard lock(Mutex);
            if (path == ControlPath::Publish) {
                for (const Publisher *publisher : Publishers) {
                    if (publisher->Info.Key == key && publisher->Info.SessionId == sessionId) {
                        peer = publisher->Peer;
                        break;
                    }
                }
            } else {
                for (const Subscription *subscription : Subscriptions) {
                    if (subscription->Key == key && subscription->SessionId == sessionId) {
                        peer = subscription->Peer;
                        break;
                    }
                }
            }
        }
        const char *pathName = path == ControlPath::Publish ? "publishing" : "subscription";
        if (peer < 0) {
            Log("remote candidates have no active %s peer key=0x%llx session=%.*s", pathName,
                static_cast<unsigned long long>(key), static_cast<int>(sessionId.size()),
                sessionId.data());
            return 0;
        }

        size_t accepted = 0;
        for (const Sdp::IceCandidate &candidate : candidates) {
            const int result = rtcAddRemoteCandidate(peer, candidate.Candidate.c_str(), candidate.Mid.c_str());
            if (result >= 0)
                ++accepted;
            else
                Log("rejected %s ICE candidate peer=%d mid=%s result=%d", pathName, peer,
                    candidate.Mid.c_str(), result);
        }
        Log("applied %zu/%zu %s ICE candidate(s) peer=%d", accepted, candidates.size(), pathName, peer);
        return accepted;
    }

    std::optional<PublisherInfo> UpdatePublisherMute(ParticipantKey key, std::string_view sessionId,
                                                     int muteState) {
        std::lock_guard lock(Mutex);
        for (Publisher *publisher : Publishers) {
            if (publisher->Info.Key == key && publisher->Info.SessionId == sessionId) {
                publisher->MuteState.store(muteState);
                Log("updated publisher mute participantId=%lld session=%s muteState=%d",
                    static_cast<long long>(publisher->Info.ParticipantId),
                    publisher->Info.SessionId.c_str(), muteState);
                return publisher->Snapshot();
            }
        }
        return std::nullopt;
    }

    void RemoveParticipant(ParticipantKey key) {
        std::vector<Publisher *> removed;
        std::vector<Subscription *> rebuilt;
        {
            std::lock_guard lock(Mutex);
            std::erase_if(Publishers, [&](Publisher *publisher) {
                if (publisher->Info.Key != key)
                    return false;
                removed.push_back(publisher);
                return true;
            });
            RetiredPublishers.insert(RetiredPublishers.end(), removed.begin(), removed.end());
            if (!removed.empty() && Opts.AutomaticSubscriptions) {
                RetireAllSubscriptionsLocked(rebuilt);
            } else {
                RetireSubscriptionsLocked(rebuilt, [&](const Subscription *subscription) {
                    return subscription->Key == key;
                });
            }
        }
        for (Publisher *publisher : removed)
            Retire(publisher);
        for (Subscription *subscription : rebuilt)
            Retire(subscription);
        if (!removed.empty())
            EnsureSubscriptions();
    }

    std::optional<SubscriptionOffer> AddSources(ParticipantKey target, const std::string &sessionId,
                                                const std::vector<ParticipantKey> &sourceKeys) {
        PruneFailed();
        std::vector<Publisher *> sources;
        Subscription *existing = nullptr;
        {
            std::lock_guard lock(Mutex);
            for (ParticipantKey key : sourceKeys) {
                for (Publisher *publisher : Publishers) {
                    if (publisher->Info.Key == key && key != target) {
                        sources.push_back(publisher);
                        break;
                    }
                }
            }
            for (Subscription *subscription : Subscriptions) {
                if (subscription->Key == target && subscription->SessionId == sessionId) {
                    existing = subscription;
                    break;
                }
            }
        }
        if (sources.empty()) {
            Log("subscription add for session=%s names no live publisher", sessionId.c_str());
            return std::nullopt;
        }

        SubscriptionOffer offer;
        if (!existing) {
            std::unique_ptr<Subscription> created = CreateSubscription(target, sessionId, sources, offer);
            if (!created)
                return std::nullopt;
            created->NegotiationPending.store(true);
            std::lock_guard lock(Mutex);
            Subscriptions.push_back(created.release());
            return offer;
        }
        if (existing->NegotiationPending.load()) {
            Log("subscription add for session=%s refused while eventTag=%lld is pending", sessionId.c_str(),
                static_cast<long long>(existing->EventTag));
            return std::nullopt;
        }
        if (!AddRoutesAndOffer(*existing, sources, offer))
            return std::nullopt;
        return offer;
    }

    std::optional<SubscriptionOffer> RemoveSources(ParticipantKey target, std::string_view sessionId,
                                                   const std::vector<ParticipantKey> &sourceKeys) {
        Subscription *existing = nullptr;
        SubscriptionOffer offer;
        {
            std::lock_guard lock(Mutex);
            for (Subscription *subscription : Subscriptions) {
                if (subscription->Key == target && subscription->SessionId == sessionId) {
                    existing = subscription;
                    break;
                }
            }
            if (!existing || existing->NegotiationPending.load())
                return std::nullopt;
            for (const auto &route : existing->Routes) {
                const bool named = std::find(sourceKeys.begin(), sourceKeys.end(), route->Track.Source) !=
                    sourceKeys.end();
                if (named && !route->Removed.exchange(true))
                    offer.RemovedTracks.push_back(route->Track);
            }
        }
        if (offer.RemovedTracks.empty() || !CreateReoffer(*existing, offer))
            return std::nullopt;
        return offer;
    }

    ~Impl() {
        std::vector<Publisher *> publishers;
        std::vector<Subscription *> subscriptions;
        {
            std::lock_guard lock(Mutex);
            publishers = std::move(Publishers);
            subscriptions = std::move(Subscriptions);
        }
        for (Subscription *subscription : subscriptions)
            Retire(subscription);
        for (Publisher *publisher : publishers)
            Retire(publisher);
        for (Subscription *subscription : subscriptions)
            delete subscription;
        for (Publisher *publisher : publishers)
            delete publisher;
        for (Subscription *subscription : RetiredSubscriptions)
            delete subscription;
        for (Publisher *publisher : RetiredPublishers)
            delete publisher;
    }
};

Sfu::Sfu(Signaling &signaling, LogSink log, Options options)
    : mImpl(new Impl(signaling, log, std::move(options))) {}

Sfu::~Sfu() {
    delete mImpl;
}

bool Sfu::AcceptPublisher(PublisherInfo identity, const std::string &offer,
                          const std::function<bool(const std::string &)> &deliverAnswer) {
    return mImpl->AcceptPublisher(std::move(identity), offer, deliverAnswer);
}

size_t Sfu::AddRemoteCandidates(ControlPath path, ParticipantKey key, std::string_view sessionId,
                                const std::vector<Sdp::IceCandidate> &candidates) {
    return mImpl->AddRemoteCandidates(path, key, sessionId, candidates);
}

bool Sfu::ApplySubscriptionAnswer(ParticipantKey key, std::string_view sessionId, int64_t eventTag,
                                  const std::string &answer) {
    return mImpl->ApplySubscriptionAnswer(key, sessionId, eventTag, answer);
}

std::optional<PublisherInfo> Sfu::UpdatePublisherMute(ParticipantKey key, std::string_view sessionId,
                                                      int muteState) {
    return mImpl->UpdatePublisherMute(key, sessionId, muteState);
}

std::optional<SubscriptionOffer> Sfu::AddSources(ParticipantKey target, const std::string &sessionId,
                                                 const std::vector<ParticipantKey> &sources) {
    return mImpl->AddSources(target, sessionId, sources);
}

std::optional<SubscriptionOffer> Sfu::RemoveSources(ParticipantKey target, std::string_view sessionId,
                                                    const std::vector<ParticipantKey> &sources) {
    return mImpl->RemoveSources(target, sessionId, sources);
}

void Sfu::RemoveParticipant(ParticipantKey key) {
    mImpl->RemoveParticipant(key);
}

void Sfu::EnsureSubscriptions() {
    mImpl->EnsureSubscriptions();
}

std::vector<PublisherInfo> Sfu::Publishers() const {
    std::lock_guard lock(mImpl->Mutex);
    std::vector<PublisherInfo> result;
    result.reserve(mImpl->Publishers.size());
    for (const Impl::Publisher *publisher : mImpl->Publishers)
        result.push_back(publisher->Snapshot());
    return result;
}
}
