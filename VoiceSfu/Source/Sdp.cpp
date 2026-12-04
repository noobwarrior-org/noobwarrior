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
// File: Sdp.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Pure SDP and RTP helpers used by the voice SFU. No WebRTC dependency.
#include <NoobWarrior/VoiceSfu/Sdp.h>

#include <nlohmann/json.hpp>

#include <cstring>

namespace NoobWarrior::VoiceSfu::Sdp {
namespace {
struct Section {
    size_t Begin = std::string_view::npos;
    size_t End = std::string_view::npos;
    bool Found() const { return Begin != std::string_view::npos; }
};

Section FindAudioSection(std::string_view sdp) {
    Section section;
    section.Begin = sdp.find("m=audio ");
    if (!section.Found())
        return section;
    const size_t next = sdp.find("\nm=", section.Begin + 1);
    section.End = next == std::string_view::npos ? sdp.size() : next + 1;
    return section;
}

std::optional<uint32_t> ParseSsrcAt(std::string_view sdp, size_t start, size_t limit) {
    const size_t end = sdp.find_first_of(" \r\n", start);
    if (end == std::string_view::npos || end == start || end > limit)
        return std::nullopt;

    uint64_t value = 0;
    for (size_t i = start; i < end; ++i) {
        if (sdp[i] < '0' || sdp[i] > '9')
            return std::nullopt;
        value = value * 10 + static_cast<uint64_t>(sdp[i] - '0');
        if (value > 0xFFFFFFFFULL)
            return std::nullopt;
    }
    if (value == 0)
        return std::nullopt;
    return static_cast<uint32_t>(value);
}

constexpr std::string_view kSsrcPrefix = "\na=ssrc:";
}

std::optional<uint32_t> FindAudioSsrc(std::string_view sdp) {
    const Section audio = FindAudioSection(sdp);
    if (!audio.Found())
        return std::nullopt;
    const size_t line = sdp.find(kSsrcPrefix, audio.Begin);
    if (line == std::string_view::npos || line >= audio.End)
        return std::nullopt;
    return ParseSsrcAt(sdp, line + kSsrcPrefix.size(), audio.End);
}

std::optional<uint32_t> EchoAudioSsrcIntoAnswer(std::string_view offer, std::string &answer) {
    const std::optional<uint32_t> ssrc = FindAudioSsrc(offer);
    if (!ssrc)
        return std::nullopt;

    const Section audio = FindAudioSection(answer);
    if (!audio.Found())
        return std::nullopt;
    const size_t existing = answer.find(kSsrcPrefix, audio.Begin);
    if (existing != std::string::npos && existing < audio.End)
        return ssrc;

    const std::string lineEnding = answer.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    const std::string ssrcLine =
        "a=ssrc:" + std::to_string(*ssrc) + " cname:noobwarrior-voice" + lineEnding;

    size_t insertion = answer.find("a=end-of-candidates", audio.Begin);
    if (insertion == std::string::npos || insertion >= audio.End) {
        if (audio.End < answer.size()) {
            insertion = audio.End;
        } else {
            if (!answer.empty() && answer.back() != '\n')
                answer.append(lineEnding);
            insertion = answer.size();
        }
    }
    answer.insert(insertion, ssrcLine);
    return ssrc;
}

std::optional<SubscriptionTrackDescription> BuildSubscriptionTrack(
    std::string_view publisherOffer, std::string_view targetMid) {
    const Section audio = FindAudioSection(publisherOffer);
    if (!audio.Found())
        return std::nullopt;

    SubscriptionTrackDescription result;
    result.SourceMid = "0";
    bool wroteMediaLine = false;
    size_t cursor = audio.Begin;
    while (cursor < audio.End) {
        size_t lineEnd = publisherOffer.find('\n', cursor);
        if (lineEnd == std::string_view::npos || lineEnd > audio.End)
            lineEnd = audio.End;
        std::string_view line = publisherOffer.substr(cursor, lineEnd - cursor);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);

        if (!wroteMediaLine && line.starts_with("m=audio ")) {
            // libdatachannel's rtcAddTrack takes the media line without its "m=" prefix.
            result.MediaDescription.append(line.substr(2));
            result.MediaDescription.append("\r\n");
            wroteMediaLine = true;
        } else if (line.starts_with("a=mid:")) {
            result.SourceMid = std::string(line.substr(std::strlen("a=mid:")));
        } else {
            const bool copyLine =
                line == "a=rtcp-mux" || line == "a=rtcp-rsize" ||
                line == "a=extmap-allow-mixed" ||
                line.starts_with("a=extmap:") || line.starts_with("a=rtpmap:") ||
                line.starts_with("a=fmtp:") || line.starts_with("a=rtcp-fb:") ||
                line.starts_with("a=ssrc:") || line.starts_with("a=ssrc-group:") ||
                line.starts_with("a=msid:") || line.starts_with("a=ptime:") ||
                line.starts_with("a=maxptime:");
            if (copyLine) {
                result.MediaDescription.append(line);
                result.MediaDescription.append("\r\n");
            }

            if (line.starts_with("a=extmap:") &&
                line.find("urn:ietf:params:rtp-hdrext:sdes:mid") != std::string_view::npos) {
                size_t digit = std::strlen("a=extmap:");
                int value = 0;
                while (digit < line.size() && line[digit] >= '0' && line[digit] <= '9') {
                    value = value * 10 + (line[digit] - '0');
                    ++digit;
                }
                if (value > 0 && value < 15)
                    result.MidExtensionId = value;
            }
        }

        if (lineEnd >= audio.End)
            break;
        cursor = lineEnd + 1;
    }

    if (!wroteMediaLine)
        return std::nullopt;
    result.MediaDescription.append("a=mid:");
    result.MediaDescription.append(targetMid);
    result.MediaDescription.append("\r\na=sendonly\r\n");
    return result;
}

bool IsRtcp(const char *packet, size_t size) {
    if (!packet || size < 2)
        return false;
    const auto type = static_cast<uint8_t>(packet[1]);
    return type >= 192 && type <= 223;
}

bool RewriteRtpMid(std::vector<char> &packet, int extensionId, std::string_view mid) {
    if (packet.size() < 16 || extensionId <= 0 || extensionId >= 15 ||
        mid.empty() || mid.size() > 16) {
        return false;
    }

    const auto *bytes = reinterpret_cast<const uint8_t *>(packet.data());
    if ((bytes[0] >> 6) != 2 || (bytes[0] & 0x10) == 0 || IsRtcp(packet.data(), packet.size()))
        return false;

    const size_t extensionHeader = 12 + 4 * static_cast<size_t>(bytes[0] & 0x0f);
    if (extensionHeader + 4 > packet.size())
        return false;
    const uint16_t profile = static_cast<uint16_t>((bytes[extensionHeader] << 8) |
                                                   bytes[extensionHeader + 1]);
    if (profile != 0xbede)
        return false;
    const size_t extensionBytes = 4 * static_cast<size_t>(
        (bytes[extensionHeader + 2] << 8) | bytes[extensionHeader + 3]);
    const size_t extensionEnd = extensionHeader + 4 + extensionBytes;
    if (extensionEnd > packet.size())
        return false;

    size_t cursor = extensionHeader + 4;
    while (cursor < extensionEnd) {
        const auto header = static_cast<uint8_t>(packet[cursor++]);
        if (header == 0)
            continue;
        const int id = header >> 4;
        if (id == 15)
            break;
        const size_t length = (header & 0x0f) + 1;
        if (cursor + length > extensionEnd)
            return false;
        if (id == extensionId) {
            if (length != mid.size())
                return false;
            std::memcpy(packet.data() + cursor, mid.data(), length);
            return true;
        }
        cursor += length;
    }
    return false;
}

std::vector<IceCandidate> ParseCandidateList(std::string_view json) {
    std::vector<IceCandidate> candidates;
    const nlohmann::json document = nlohmann::json::parse(json, nullptr, false);
    if (document.is_discarded())
        return candidates;

    auto add = [&candidates](const nlohmann::json &entry) {
        if (!entry.is_object())
            return;
        const auto candidate = entry.find("candidate");
        if (candidate == entry.end() || !candidate->is_string())
            return;
        std::string text = candidate->get<std::string>();
        if (text.starts_with("a="))
            text.erase(0, 2);
        if (text.empty())
            return;

        std::string mid = "0";
        const auto midIt = entry.find("sdpMid");
        if (midIt != entry.end() && midIt->is_string() &&
            !midIt->get_ref<const std::string &>().empty()) {
            mid = midIt->get<std::string>();
        }
        candidates.push_back({std::move(text), std::move(mid)});
    };

    if (document.is_array()) {
        for (const nlohmann::json &entry : document)
            add(entry);
    } else if (document.is_object()) {
        const auto list = document.find("candidates");
        if (list != document.end() && list->is_array()) {
            for (const nlohmann::json &entry : *list)
                add(entry);
        } else {
            add(document);
        }
    }
    return candidates;
}
}
