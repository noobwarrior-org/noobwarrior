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
// File: VoiceEngine719.h
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Exact-Studio-0.719/0.749 VoiceChatService ABI: remote-event descriptors,
//              Reflection::Variant marshalling, the SDP codec and Player identity.

#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace VoiceEngine719 {
enum class Event : uint8_t {
    ClientVoiceCapability,
    ClientVoiceCapabilityWithConfig,
    ClientRetryJoinWithConfig,
    PublishStateChange,
    UpdateTurnAuthInfoRequest,
    PublishingHandshakeInitiated,
    RelayCandidatesGathered,
    SubscriptionHandshakeAcked,
    SubscriptionFeedStarted,
    JoinedVoice,
    ReJoinedVoice,
    UserTurnAuth,
    PublishingHandshakeAcked,
    PublishingHandshakeCompleted,
    SubscriptionInitialBatchEmpty,
    SubscriptionHandshakeInitiated,
    SubscriptionHandshakeCompleted,
    PlayerMuteStateChangedServerToClient,
    PlayerMuteStatusChanged,
};

const char *EventName(Event event);
std::optional<Event> ClassifyIncoming(const void *descriptor);

enum class SdpKind : int {
    PublishingOffer = 1,
    PublishingAnswer = 2,
    SubscriptionOffer = 3,
    SubscriptionAnswer = 4,
};

bool Initialize();
const char *VersionName();
std::uint8_t *ImageBase();
uintptr_t Rva(const void *address);

bool IsSdpEnvelope(std::string_view sdp);
std::optional<std::string> DecodeSdp(std::string_view envelope, SdpKind kind);
std::optional<std::string> EncodeSdp(const std::string &plain, SdpKind kind);

struct Variant {
    void *Type;
    void *StorageOps;
    alignas(8) uint8_t Payload[64];
};
static_assert(sizeof(Variant) == 80);

class ArgumentReader {
public:
    explicit ArgumentReader(const void *rawArguments);
    size_t Count() const { return mCount; }
    bool String(size_t index, std::string &out) const;
    int32_t Int32(size_t index) const;
    int64_t Int64(size_t index) const;
    bool Bool(size_t index) const;

private:
    const Variant *mBegin = nullptr;
    size_t mCount = 0;
};

// Strings go through LocalRCC's Roblox-allocator operator new, matching the engine's copy.
class EventArguments {
public:
    EventArguments();
    ~EventArguments();
    EventArguments(const EventArguments &) = delete;
    EventArguments &operator=(const EventArguments &) = delete;

    EventArguments &String(const std::string &value);
    EventArguments &Int(int32_t value);
    EventArguments &Int64(int64_t value);
    EventArguments &Bool(bool value);
    EventArguments &MuteState(int value);
    EventArguments &StringArray(const std::vector<std::string> &values);

    bool Valid() const { return mValid; }

private:
    friend bool Send(uint8_t *, Event, EventArguments &, uint64_t, uint32_t);
    enum class Storage : uint8_t { Trivial, OwnedString, Array };
    Variant *Next(Storage storage);

    std::array<Variant, 8> mArgs {};
    std::array<Storage, 8> mStorage {};
    size_t mCount = 0;
    bool mValid = true;
};

constexpr uint32_t kTargetSender = 0;
constexpr uint32_t kTargetAllExceptSender = 1;

bool Send(uint8_t *voiceChatService, Event event, EventArguments &arguments,
          uint64_t senderContext, uint32_t targetMode = kTargetSender);

int64_t ResolveUserId(uint64_t senderContext);
}
