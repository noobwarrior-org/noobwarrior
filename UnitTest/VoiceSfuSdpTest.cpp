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
// File: VoiceSfuSdpTest.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Tests for the voice SFU's SDP and RTP helpers.
#include <gtest/gtest.h>

#include <NoobWarrior/VoiceSfu/Sdp.h>

using namespace NoobWarrior::VoiceSfu;

namespace {
const std::string kPublisherOffer =
    "v=0\r\n"
    "o=- 1 2 IN IP4 127.0.0.1\r\n"
    "s=-\r\n"
    "t=0 0\r\n"
    "a=group:BUNDLE 0\r\n"
    "m=audio 9 UDP/TLS/RTP/SAVPF 111\r\n"
    "c=IN IP4 0.0.0.0\r\n"
    "a=ice-ufrag:abcd\r\n"
    "a=ice-pwd:efghijklmnopqrstuvwxyz12\r\n"
    "a=fingerprint:sha-256 00:11\r\n"
    "a=setup:actpass\r\n"
    "a=mid:3\r\n"
    "a=extmap:4 urn:ietf:params:rtp-hdrext:sdes:mid\r\n"
    "a=sendonly\r\n"
    "a=rtcp-mux\r\n"
    "a=rtpmap:111 opus/48000/2\r\n"
    "a=fmtp:111 minptime=10;useinbandfec=1\r\n"
    "a=ssrc:3735928559 cname:player\r\n"
    "m=video 9 UDP/TLS/RTP/SAVPF 96\r\n"
    "a=mid:4\r\n"
    "a=ssrc:42 cname:player\r\n";

std::vector<char> RtpWithMid(char mid, uint8_t payloadType = 111) {
    return {
        static_cast<char>(0x90), static_cast<char>(payloadType), 0x00, 0x01,
        0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x2a,
        static_cast<char>(0xbe), static_cast<char>(0xde), 0x00, 0x01,
        0x40, mid, 0x00, 0x00,
        0x11, 0x22,
    };
}
}

TEST(VoiceSfuSdp, FindsAudioSsrcAndIgnoresOtherSections) {
    EXPECT_EQ(Sdp::FindAudioSsrc(kPublisherOffer), 3735928559u);
    EXPECT_FALSE(Sdp::FindAudioSsrc("v=0\r\nm=video 9 RTP 96\r\na=ssrc:42 cname:x\r\n"));
    EXPECT_FALSE(Sdp::FindAudioSsrc("m=audio 9 RTP 111\r\na=ssrc:0 cname:x\r\n"));
    EXPECT_FALSE(Sdp::FindAudioSsrc("m=audio 9 RTP 111\r\na=ssrc:99999999999 cname:x\r\n"));
}

TEST(VoiceSfuSdp, EchoesOfferSsrcBeforeEndOfCandidates) {
    std::string answer =
        "v=0\r\n"
        "m=audio 9 UDP/TLS/RTP/SAVPF 111\r\n"
        "a=mid:3\r\n"
        "a=recvonly\r\n"
        "a=candidate:1 1 UDP 1 10.0.0.2 5000 typ host\r\n"
        "a=end-of-candidates\r\n";
    EXPECT_EQ(Sdp::EchoAudioSsrcIntoAnswer(kPublisherOffer, answer), 3735928559u);
    EXPECT_NE(answer.find("a=ssrc:3735928559 cname:noobwarrior-voice\r\na=end-of-candidates\r\n"),
              std::string::npos);

    const std::string once = answer;
    EXPECT_EQ(Sdp::EchoAudioSsrcIntoAnswer(kPublisherOffer, answer), 3735928559u);
    EXPECT_EQ(answer, once);
}

TEST(VoiceSfuSdp, EchoKeepsSsrcInsideTheAudioSection) {
    std::string answer =
        "m=audio 9 RTP 111\n"
        "a=mid:0\n"
        "m=application 9 DTLS 5000\n"
        "a=mid:1\n";
    ASSERT_TRUE(Sdp::EchoAudioSsrcIntoAnswer(kPublisherOffer, answer));
    EXPECT_NE(answer.find("a=mid:0\na=ssrc:3735928559 cname:noobwarrior-voice\nm=application"),
              std::string::npos);
}

TEST(VoiceSfuSdp, BuildsSendOnlySubscriptionTrackFromPublisherOffer) {
    const auto track = Sdp::BuildSubscriptionTrack(kPublisherOffer, "7");
    ASSERT_TRUE(track);
    EXPECT_EQ(track->SourceMid, "3");
    EXPECT_EQ(track->MidExtensionId, 4);
    EXPECT_EQ(track->MediaDescription,
              "audio 9 UDP/TLS/RTP/SAVPF 111\r\n"
              "a=extmap:4 urn:ietf:params:rtp-hdrext:sdes:mid\r\n"
              "a=rtcp-mux\r\n"
              "a=rtpmap:111 opus/48000/2\r\n"
              "a=fmtp:111 minptime=10;useinbandfec=1\r\n"
              "a=ssrc:3735928559 cname:player\r\n"
              "a=mid:7\r\n"
              "a=sendonly\r\n");
    EXPECT_FALSE(Sdp::BuildSubscriptionTrack("v=0\r\nm=video 9 RTP 96\r\n", "0"));
}

TEST(VoiceSfuSdp, RewritesMidHeaderExtensionInPlace) {
    std::vector<char> packet = RtpWithMid('3');
    ASSERT_TRUE(Sdp::RewriteRtpMid(packet, 4, "7"));
    EXPECT_EQ(packet[17], '7');

    std::vector<char> wrongLength = RtpWithMid('3');
    EXPECT_FALSE(Sdp::RewriteRtpMid(wrongLength, 4, "12"));
    EXPECT_EQ(wrongLength[17], '3');

    std::vector<char> otherId = RtpWithMid('3');
    EXPECT_FALSE(Sdp::RewriteRtpMid(otherId, 5, "7"));

    std::vector<char> rtcp = RtpWithMid('3', 200);
    EXPECT_FALSE(Sdp::RewriteRtpMid(rtcp, 4, "7"));
}

TEST(VoiceSfuSdp, ClassifiesRtcpByPacketType) {
    const char senderReport[] = {static_cast<char>(0x80), static_cast<char>(200)};
    const char opus[] = {static_cast<char>(0x80), static_cast<char>(111)};
    EXPECT_TRUE(Sdp::IsRtcp(senderReport, sizeof(senderReport)));
    EXPECT_FALSE(Sdp::IsRtcp(opus, sizeof(opus)));
    EXPECT_FALSE(Sdp::IsRtcp(senderReport, 1));
}

TEST(VoiceSfuSdp, ParsesEveryCandidateEnvelope) {
    const auto envelope = Sdp::ParseCandidateList(
        R"({"candidates":[{"candidate":"a=candidate:1 1 udp 1 1.2.3.4 5 typ relay","sdpMid":"2"},)"
        R"({"candidate":""},{"sdpMid":"9"}]})");
    ASSERT_EQ(envelope.size(), 1u);
    EXPECT_EQ(envelope[0].Candidate, "candidate:1 1 udp 1 1.2.3.4 5 typ relay");
    EXPECT_EQ(envelope[0].Mid, "2");

    const auto array = Sdp::ParseCandidateList(R"([{"candidate":"candidate:a"},{"candidate":"candidate:b","sdpMid":""}])");
    ASSERT_EQ(array.size(), 2u);
    EXPECT_EQ(array[0].Mid, "0");
    EXPECT_EQ(array[1].Mid, "0");

    EXPECT_EQ(Sdp::ParseCandidateList(R"({"candidate":"candidate:c","sdpMid":"1"})").size(), 1u);
    EXPECT_TRUE(Sdp::ParseCandidateList("not json").empty());
}
