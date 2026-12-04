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
// File: VoiceSfuTest.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Drives the voice SFU with real libdatachannel peers standing in for clients.
#include <gtest/gtest.h>

#include <NoobWarrior/VoiceSfu/Sfu.h>
#include <rtc/rtc.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

using namespace NoobWarrior::VoiceSfu;

namespace {
struct RecordingSignaling : Signaling {
    std::atomic<int> Connected {0};
    std::atomic<int> Answered {0};
    bool OnPublisherMediaStarted(const PublisherInfo &) override { return true; }
    void OnPublisherConnected(const PublisherInfo &) override { ++Connected; }
    bool OnSubscriptionAnswered(const SubscriptionAnswered &) override {
        ++Answered;
        return true;
    }
};

template <typename Predicate>
bool WaitFor(Predicate predicate, std::chrono::milliseconds timeout = std::chrono::seconds(10)) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return predicate();
}

struct Gathering {
    std::mutex Mutex;
    std::condition_variable Changed;
    bool Complete = false;
};

void OnGathering(int, rtcGatheringState state, void *user) {
    auto *gathering = static_cast<Gathering *>(user);
    if (state != RTC_GATHERING_COMPLETE)
        return;
    {
        std::lock_guard lock(gathering->Mutex);
        gathering->Complete = true;
    }
    gathering->Changed.notify_all();
}

std::string LocalDescription(int peer, Gathering &gathering) {
    std::unique_lock lock(gathering.Mutex);
    gathering.Changed.wait_for(lock, std::chrono::seconds(10), [&] { return gathering.Complete; });
    char buffer[16384];
    const int size = rtcGetLocalDescription(peer, buffer, sizeof(buffer));
    return size > 1 ? std::string(buffer, static_cast<size_t>(size - 1)) : std::string();
}

struct FakeClient {
    int PublishPeer = -1;
    int PublishTrack = -1;
    int SubscribePeer = -1;
    Gathering PublishGathering;
    Gathering SubscribeGathering;
    std::atomic<int> ReceivedRtp {0};
    std::atomic<uint32_t> LastSsrc {0};

    std::string Offer(uint32_t ssrc) {
        rtcConfiguration configuration {};
        PublishPeer = rtcCreatePeerConnection(&configuration);
        rtcSetUserPointer(PublishPeer, &PublishGathering);
        rtcSetGatheringStateChangeCallback(PublishPeer, &OnGathering);
        const std::string media =
            "audio 9 UDP/TLS/RTP/SAVPF 111\r\n"
            "a=mid:0\r\n"
            "a=sendonly\r\n"
            "a=rtpmap:111 opus/48000/2\r\n"
            "a=ssrc:" + std::to_string(ssrc) + " cname:client\r\n";
        PublishTrack = rtcAddTrack(PublishPeer, media.c_str());
        rtcSetLocalDescription(PublishPeer, "offer");
        return LocalDescription(PublishPeer, PublishGathering);
    }

    std::string AnswerSubscription(const std::string &offer) {
        if (SubscribePeer < 0) {
            rtcConfiguration configuration {};
            SubscribePeer = rtcCreatePeerConnection(&configuration);
            rtcSetUserPointer(SubscribePeer, this);
            rtcSetGatheringStateChangeCallback(SubscribePeer, [](int, rtcGatheringState state, void *user) {
                OnGathering(0, state, &static_cast<FakeClient *>(user)->SubscribeGathering);
            });
            rtcSetTrackCallback(SubscribePeer, [](int, int track, void *user) {
                rtcSetUserPointer(track, user);
                rtcSetMessageCallback(track, [](int, const char *message, int size, void *client) {
                    if (size < 12 || Sdp::IsRtcp(message, static_cast<size_t>(size)))
                        return;
                    auto *self = static_cast<FakeClient *>(client);
                    const auto *bytes = reinterpret_cast<const uint8_t *>(message);
                    self->LastSsrc = (uint32_t(bytes[8]) << 24) | (uint32_t(bytes[9]) << 16) |
                        (uint32_t(bytes[10]) << 8) | bytes[11];
                    ++self->ReceivedRtp;
                });
            });
        }
        {
            std::lock_guard lock(SubscribeGathering.Mutex);
            SubscribeGathering.Complete = false;
        }
        rtcSetRemoteDescription(SubscribePeer, offer.c_str(), "offer");
        return LocalDescription(SubscribePeer, SubscribeGathering);
    }

    void SendRtp(uint32_t ssrc, uint16_t sequence) {
        char packet[32] = {static_cast<char>(0x80), 111};
        packet[2] = static_cast<char>(sequence >> 8);
        packet[3] = static_cast<char>(sequence);
        packet[8] = static_cast<char>(ssrc >> 24);
        packet[9] = static_cast<char>(ssrc >> 16);
        packet[10] = static_cast<char>(ssrc >> 8);
        packet[11] = static_cast<char>(ssrc);
        if (rtcIsOpen(PublishTrack))
            rtcSendMessage(PublishTrack, packet, sizeof(packet));
    }

    ~FakeClient() {
        if (SubscribePeer >= 0)
            rtcDeletePeerConnection(SubscribePeer);
        if (PublishPeer >= 0)
            rtcDeletePeerConnection(PublishPeer);
    }
};
}

TEST(VoiceSfu, ClientDrivenSubscriptionForwardsAndStopsAfterRemoval) {
    RecordingSignaling signaling;
    Options options;
    options.AutomaticSubscriptions = false;
    Sfu sfu(signaling, nullptr, options);

    FakeClient alice;
    FakeClient bob;
    for (auto [client, key, ssrc, session] : {std::tuple {&alice, 1ULL, 1111u, "alice"},
                                              std::tuple {&bob, 2ULL, 2222u, "bob"}}) {
        PublisherInfo identity;
        identity.Key = key;
        identity.SessionId = session;
        identity.UserId = static_cast<int64_t>(key);
        identity.FeedId = static_cast<int64_t>(key);
        const std::string offer = client->Offer(ssrc);
        ASSERT_FALSE(offer.empty());
        ASSERT_TRUE(sfu.AcceptPublisher(identity, offer, [&](const std::string &answer) {
            EXPECT_NE(answer.find("a=ssrc:" + std::to_string(ssrc)), std::string::npos);
            return rtcSetRemoteDescription(client->PublishPeer, answer.c_str(), "answer") >= 0;
        }));
    }
    ASSERT_TRUE(WaitFor([&] { return signaling.Connected == 2; }));
    ASSERT_EQ(sfu.Publishers().size(), 2u);

    const std::optional<SubscriptionOffer> add = sfu.AddSources(2, "bob", {1});
    ASSERT_TRUE(add);
    ASSERT_EQ(add->AddedTracks.size(), 1u);
    EXPECT_EQ(add->AddedTracks[0].UserId, 1);
    EXPECT_FALSE(sfu.AddSources(2, "bob", {1})) << "a second negotiation must wait for the answer";

    ASSERT_TRUE(sfu.ApplySubscriptionAnswer(2, "bob", 0, bob.AnswerSubscription(add->Sdp)));
    EXPECT_EQ(signaling.Answered, 1);

    uint16_t sequence = 0;
    ASSERT_TRUE(WaitFor([&] {
        alice.SendRtp(1111, sequence++);
        return bob.ReceivedRtp > 3;
    }));
    EXPECT_EQ(bob.LastSsrc, 1111u);
    EXPECT_EQ(alice.ReceivedRtp, 0);

    const std::optional<SubscriptionOffer> remove = sfu.RemoveSources(2, "bob", {1});
    ASSERT_TRUE(remove);
    ASSERT_EQ(remove->RemovedTracks.size(), 1u);
    ASSERT_TRUE(sfu.ApplySubscriptionAnswer(2, "bob", 0, bob.AnswerSubscription(remove->Sdp)));

    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const int before = bob.ReceivedRtp;
    for (int i = 0; i < 20; ++i) {
        alice.SendRtp(1111, sequence++);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    EXPECT_EQ(bob.ReceivedRtp, before);
}

TEST(VoiceSfu, AutomaticSubscriptionsOfferEveryOtherPublisher) {
    struct AutoSignaling : RecordingSignaling {
        std::mutex Mutex;
        std::vector<SubscriptionOffer> Offers;
        bool SendSubscriptionOffer(const SubscriptionOffer &offer) override {
            std::lock_guard lock(Mutex);
            Offers.push_back(offer);
            return true;
        }
    } signaling;
    Sfu sfu(signaling, nullptr);

    FakeClient alice;
    FakeClient bob;
    for (auto [client, key, ssrc, session] : {std::tuple {&alice, 1ULL, 1111u, "alice"},
                                              std::tuple {&bob, 2ULL, 2222u, "bob"}}) {
        PublisherInfo identity;
        identity.Key = key;
        identity.SessionId = session;
        identity.UserId = static_cast<int64_t>(key);
        identity.FeedId = static_cast<int64_t>(key);
        ASSERT_TRUE(sfu.AcceptPublisher(identity, client->Offer(ssrc), [&](const std::string &answer) {
            return rtcSetRemoteDescription(client->PublishPeer, answer.c_str(), "answer") >= 0;
        }));
    }

    std::lock_guard lock(signaling.Mutex);
    ASSERT_EQ(signaling.Offers.size(), 2u);
    for (const SubscriptionOffer &offer : signaling.Offers) {
        ASSERT_EQ(offer.AddedTracks.size(), 1u);
        EXPECT_NE(offer.AddedTracks[0].Source, offer.Target);
        EXPECT_TRUE(offer.IsNewConnection);
    }
}
