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
// File: Sdp.h
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Pure SDP and RTP helpers used by the voice SFU. No WebRTC dependency.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace NoobWarrior::VoiceSfu::Sdp {
struct IceCandidate {
    std::string Candidate;
    std::string Mid;
};

struct SubscriptionTrackDescription {
    std::string MediaDescription;
    std::string SourceMid;
    int MidExtensionId = -1;
};

std::optional<uint32_t> FindAudioSsrc(std::string_view sdp);

// libdatachannel's answer has no a=ssrc, but Roblox clients read the feed SSRC from it.
std::optional<uint32_t> EchoAudioSsrcIntoAnswer(std::string_view offer, std::string &answer);

std::optional<SubscriptionTrackDescription> BuildSubscriptionTrack(
    std::string_view publisherOffer, std::string_view targetMid);

// The replacement must be as long as the value it replaces.
bool RewriteRtpMid(std::vector<char> &packet, int extensionId, std::string_view mid);

bool IsRtcp(const char *packet, size_t size);

std::vector<IceCandidate> ParseCandidateList(std::string_view json);
}
