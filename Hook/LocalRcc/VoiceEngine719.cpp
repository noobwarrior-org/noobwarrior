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
// File: VoiceEngine719.cpp
// Started by: Hattozo
// Started on: 12/1/2026
// Description: Exact-Studio-0.719/0.749 VoiceChatService ABI: remote-event descriptors,
//              Reflection::Variant marshalling, the SDP codec and Player identity.

#include <windows.h>

#include <cstring>
#include <mutex>
#include <new>

#include "LocalRccShared.h"
#include "VoiceEngine719.h"

using LocalRccShared::Log;

namespace VoiceEngine719 {
namespace {
struct EventDescriptor {
    Event Id;
    const char *Name;
    uintptr_t Rva719;
    uintptr_t Rva749;
    bool Incoming;
};

constexpr EventDescriptor kEvents[] = {
    {Event::ClientVoiceCapability, "VoiceChatClientVoiceCapability", 0x0c064050, 0x0d28ed80, true},
    {Event::ClientVoiceCapabilityWithConfig, "VoiceChatClientVoiceCapabilityWithConfig", 0x0c0640e0, 0x0d28ee30, true},
    {Event::ClientRetryJoinWithConfig, "ClientRetryJoinWithConfig", 0x0c063630, 0x0d28df10, true},
    {Event::PublishStateChange, "PublishStateChange", 0x0c0637e0, 0x0d28e120, true},
    {Event::UpdateTurnAuthInfoRequest, "UpdateTurnAuthInfoRequest", 0x0c063cf0, 0x0d28e800, true},
    {Event::PublishingHandshakeInitiated, "PublishingHandshakeInitiated", 0x0c063a20, 0x0d28e490, true},
    {Event::RelayCandidatesGathered, "RelayCandidatesGathered", 0x0c063fc0, 0x0d28ecd0, true},
    {Event::SubscriptionHandshakeAcked, "SubscriptionHandshakeAcked", 0x0c064680, 0x0d28f510, true},
    {Event::SubscriptionFeedStarted, "SubscriptionFeedStarted", 0x0c064a70, 0x0d28f9e0, true},
    {Event::JoinedVoice, "JoinedVoice", 0x0c063870, 0x0d28e1d0, false},
    {Event::ReJoinedVoice, "ReJoinedVoice", 0x0c063e10, 0x0d28e960, false},
    {Event::UserTurnAuth, "UserTurnAuth", 0x0c063ea0, 0x0d28eac0, false},
    {Event::PublishingHandshakeAcked, "PublishingHandshakeAcked", 0x0c063900, 0x0d28e330, false},
    {Event::PublishingHandshakeCompleted, "PublishingHandshakeCompleted", 0x0c063990, 0x0d28e3e0, false},
    {Event::SubscriptionInitialBatchEmpty, "VoiceChatSubscriptionInitialBatchEmpty", 0x0c0649e0, 0x0d28f930, false},
    {Event::SubscriptionHandshakeInitiated, "SubscriptionHandshakeInitiated", 0x0c0645f0, 0x0d28f460, false},
    {Event::SubscriptionHandshakeCompleted, "SubscriptionHandshakeCompleted", 0x0c064950, 0x0d28f880, false},
    {Event::PlayerMuteStateChangedServerToClient, "VoiceChatPlayerMuteStateChangedServerToClient", 0x0c064200, 0x0d28ef90, false},
    {Event::PlayerMuteStatusChanged, "VoiceChatplayerMuteStatusChangedEvent", 0x0c0636c0, 0x0d28dfc0, false},
};

const EventDescriptor *Find(Event event) {
    for (const EventDescriptor &descriptor : kEvents) {
        if (descriptor.Id == event)
            return &descriptor;
    }
    return nullptr;
}

struct Abi {
    uintptr_t SdpWrap, SdpCompress, SdpDecompress;
    uintptr_t MuteStateType, StringType, IntType, Int64Type, BoolType, ArrayType;
    uintptr_t StringStorageOps, Int64Copy, NoopDestructor, AssignArrayStorage;
    // senderContext is ServerReplicator + SenderContext. The plain and biased UserIds must agree.
    ptrdiff_t SenderContext, RemotePlayer, UserId, EncodedUserId;
    uint64_t UserIdBias;
};

constexpr Abi kAbi719 {
    0x06091310, 0x060914e0, 0x06091520,
    0x04416fe0, 0x06135e00, 0x06135ac0, 0x06137320, 0x061373f0, 0x06139920,
    0x00964560, 0x00994e40, 0x006b8af0, 0x0096e2f0,
    0x128, 0x4d00, 0x2d8, 0x408,
    0x4dcebd99ULL,
};

constexpr Abi kAbi749 {
    0x07994830, 0x07994a10, 0x07994a70,
    0x068de310, 0x029918b0, 0x02991170, 0x02993b10, 0x02993ce0, 0x0299aa90,
    0x0083c1a0, 0x008372d0, 0x007f4c30, 0x0083e4c0,
    0x120, 0x5c80, 0x360, 0x4a0,
    0x3f01bd9cULL,
};

const Abi *gAbi = nullptr;

uintptr_t RvaOf(const EventDescriptor &descriptor) {
    return gAbi == &kAbi749 ? descriptor.Rva749 : descriptor.Rva719;
}

constexpr std::string_view kSdpEnvelopeMarker = "pro";
constexpr size_t kSdpEnvelopeHeaderSize = 4;
constexpr int kProtobufCompressionMode = 2;

struct SdpCompressionResult {
    int CompressionMode;
    int Reserved;
    std::string Payload;
};
static_assert(sizeof(SdpCompressionResult) == 40);

using sdp_compress_fn = SdpCompressionResult (*)(const std::string &plain, int mode, int kind);
using sdp_decompress_fn = std::string (*)(const std::string &compressed, int mode, int kind);
using sdp_wrap_fn = std::string (*)(const std::string &compressed, int mode);
using reflected_type_fn = void *(*)();
using assign_array_storage_fn = void *(*)(void *storageAndPayload, const void *sharedValueArray);
using send_remote_event_fn = void (*)(uint8_t *service, const void *descriptor,
                                      const void *arguments, const void *target);

struct VariantVector {
    const Variant *Begin;
    const Variant *End;
    const Variant *Capacity;
};

struct EventTarget {
    uint64_t SenderContext;
    uint32_t Mode;
    uint32_t Reserved;
};

using ValueArray = std::vector<Variant>;

std::uint8_t *gImageBase = nullptr;

// The engine creates these lazily, so resolve them on first use, not at hook install.
struct Metadata {
    void *StringType = nullptr;
    void *StringStorageOps = nullptr;
    void *IntType = nullptr;
    void *Int64Type = nullptr;
    void *BoolType = nullptr;
    void *ArrayType = nullptr;
    void *MuteStateType = nullptr;
    assign_array_storage_fn AssignArrayStorage = nullptr;
    // A local copy of the engine's int64 table, so the engine's own statics are never touched.
    void *TrivialStorageOps[3] {};
    bool Valid = false;
};

const Metadata &GetMetadata() {
    static Metadata metadata;
    static std::once_flag once;
    std::call_once(once, [] {
        if (!gImageBase)
            return;
        auto type = [](uintptr_t rva) { return reinterpret_cast<reflected_type_fn>(gImageBase + rva)(); };
        metadata.StringType = type(gAbi->StringType);
        metadata.StringStorageOps = type(gAbi->StringStorageOps);
        metadata.IntType = type(gAbi->IntType);
        metadata.Int64Type = type(gAbi->Int64Type);
        metadata.BoolType = type(gAbi->BoolType);
        metadata.ArrayType = type(gAbi->ArrayType);
        metadata.MuteStateType = type(gAbi->MuteStateType);
        metadata.AssignArrayStorage =
            reinterpret_cast<assign_array_storage_fn>(gImageBase + gAbi->AssignArrayStorage);
        metadata.TrivialStorageOps[0] = gImageBase + gAbi->Int64Copy;
        metadata.TrivialStorageOps[1] = gImageBase + gAbi->Int64Copy;
        metadata.TrivialStorageOps[2] = gImageBase + gAbi->NoopDestructor;
        metadata.Valid = metadata.StringType && metadata.StringStorageOps && metadata.IntType &&
            metadata.Int64Type && metadata.BoolType && metadata.ArrayType && metadata.MuteStateType;
        if (!metadata.Valid)
            Log("voice", "Could not resolve reflected Variant metadata");
    });
    return metadata;
}

void PlaceString(Variant &variant, const Metadata &metadata, const std::string &value) {
    static_assert(sizeof(std::string) <= sizeof(Variant::Payload));
    std::memset(&variant, 0, sizeof(variant));
    variant.Type = metadata.StringType;
    variant.StorageOps = metadata.StringStorageOps;
    new (variant.Payload) std::string(value);
}

void DestroyString(Variant &variant) {
    using StringStorage = std::string;
    reinterpret_cast<StringStorage *>(variant.Payload)->~StringStorage();
    std::memset(&variant, 0, sizeof(variant));
}

bool IsReadable(const void *address, size_t size) {
    if (!address || size == 0)
        return false;
    MEMORY_BASIC_INFORMATION region {};
    if (VirtualQuery(address, &region, sizeof(region)) != sizeof(region) ||
        region.State != MEM_COMMIT || (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0 ||
        region.RegionSize < size) {
        return false;
    }
    const auto read = reinterpret_cast<uintptr_t>(address);
    const auto base = reinterpret_cast<uintptr_t>(region.BaseAddress);
    return read >= base && read - base <= region.RegionSize - size;
}

template <typename T>
bool ReadValue(const void *address, T &out) {
    if (!IsReadable(address, sizeof(T)))
        return false;
    std::memcpy(&out, address, sizeof(T));
    return true;
}
}

bool Initialize() {
    gImageBase = LocalRccShared::GetExactStudio719ImageBase();
    gAbi = &kAbi719;
    if (!gImageBase) {
        gImageBase = LocalRccShared::GetExactStudio749ImageBase();
        gAbi = &kAbi749;
    }
    if (!gImageBase)
        gAbi = nullptr;
    return gImageBase != nullptr;
}

const char *VersionName() {
    return gAbi == &kAbi749 ? "0.749" : "0.719";
}

std::uint8_t *ImageBase() {
    return gImageBase;
}

uintptr_t Rva(const void *address) {
    if (!gImageBase || !address)
        return 0;
    return reinterpret_cast<uintptr_t>(address) - reinterpret_cast<uintptr_t>(gImageBase);
}

const char *EventName(Event event) {
    const EventDescriptor *descriptor = Find(event);
    return descriptor ? descriptor->Name : "<unknown voice event>";
}

std::optional<Event> ClassifyIncoming(const void *descriptor) {
    const uintptr_t rva = Rva(descriptor);
    for (const EventDescriptor &candidate : kEvents) {
        if (candidate.Incoming && RvaOf(candidate) == rva)
            return candidate.Id;
    }
    return std::nullopt;
}

bool IsSdpEnvelope(std::string_view sdp) {
    return sdp.size() > kSdpEnvelopeHeaderSize && sdp.starts_with(kSdpEnvelopeMarker);
}

// "pro" + mode byte + grpc::SdpOffer. Studio's own codec keeps Player's SDP template exact.
std::optional<std::string> DecodeSdp(std::string_view envelope, SdpKind kind) {
    if (!gImageBase || !IsSdpEnvelope(envelope))
        return std::nullopt;
    const int mode = static_cast<unsigned char>(envelope[3]);
    const std::string payload(envelope.substr(kSdpEnvelopeHeaderSize));
    auto decompress = reinterpret_cast<sdp_decompress_fn>(gImageBase + gAbi->SdpDecompress);
    std::string plain = decompress(payload, mode, static_cast<int>(kind));
    if (plain.empty()) {
        Log("voice", "Studio SDP codec returned empty SDP (kind=%d mode=%d)", static_cast<int>(kind), mode);
        return std::nullopt;
    }
    Log("voice", "Decoded SDP kind=%d mode=%d compressedBytes=%zu sdpBytes=%zu",
        static_cast<int>(kind), mode, payload.size(), plain.size());
    return plain;
}

std::optional<std::string> EncodeSdp(const std::string &plain, SdpKind kind) {
    if (!gImageBase || plain.empty())
        return std::nullopt;
    auto compress = reinterpret_cast<sdp_compress_fn>(gImageBase + gAbi->SdpCompress);
    auto wrap = reinterpret_cast<sdp_wrap_fn>(gImageBase + gAbi->SdpWrap);
    const SdpCompressionResult compressed =
        compress(plain, kProtobufCompressionMode, static_cast<int>(kind));
    if (compressed.Payload.empty()) {
        Log("voice", "Studio SDP codec returned an empty payload (kind=%d)", static_cast<int>(kind));
        return std::nullopt;
    }
    std::string envelope = wrap(compressed.Payload, compressed.CompressionMode);
    if (!IsSdpEnvelope(envelope)) {
        Log("voice", "Studio SDP envelope rejected payloadBytes=%zu mode=%d",
            compressed.Payload.size(), compressed.CompressionMode);
        return std::nullopt;
    }
    Log("voice", "Encoded SDP kind=%d mode=%d sdpBytes=%zu envelopeBytes=%zu", static_cast<int>(kind),
        compressed.CompressionMode, plain.size(), envelope.size());
    return envelope;
}

ArgumentReader::ArgumentReader(const void *rawArguments) {
    const auto *vector = static_cast<const VariantVector *>(rawArguments);
    if (!vector)
        return;
    const auto begin = reinterpret_cast<uintptr_t>(vector->Begin);
    const auto end = reinterpret_cast<uintptr_t>(vector->End);
    if (!begin || end < begin || (end - begin) % sizeof(Variant) != 0)
        return;
    const size_t count = (end - begin) / sizeof(Variant);
    if (count > 64)
        return;
    mBegin = vector->Begin;
    mCount = count;
}

bool ArgumentReader::String(size_t index, std::string &out) const {
    if (index >= mCount)
        return false;
    const uint8_t *payload = mBegin[index].Payload;
    const size_t size = *reinterpret_cast<const size_t *>(payload + 16);
    const size_t capacity = *reinterpret_cast<const size_t *>(payload + 24);
    if (size > capacity || size > 1024 * 1024)
        return false;
    const char *data = capacity <= 15 ? reinterpret_cast<const char *>(payload)
                                      : *reinterpret_cast<const char *const *>(payload);
    if (!data && size != 0)
        return false;
    out.assign(data, size);
    return true;
}

int32_t ArgumentReader::Int32(size_t index) const {
    return index < mCount ? *reinterpret_cast<const int32_t *>(mBegin[index].Payload) : 0;
}

int64_t ArgumentReader::Int64(size_t index) const {
    return index < mCount ? *reinterpret_cast<const int64_t *>(mBegin[index].Payload) : 0;
}

bool ArgumentReader::Bool(size_t index) const {
    return index < mCount && mBegin[index].Payload[0] != 0;
}

EventArguments::EventArguments() {
    mValid = GetMetadata().Valid;
}

EventArguments::~EventArguments() {
    const Metadata &metadata = GetMetadata();
    for (size_t i = mCount; i-- > 0;) {
        switch (mStorage[i]) {
        case Storage::OwnedString:
            DestroyString(mArgs[i]);
            break;
        case Storage::Array: {
            // Variant is a POD mirror, so release the engine-retained shared_ptr by hand.
            std::shared_ptr<ValueArray> empty;
            metadata.AssignArrayStorage(&mArgs[i].StorageOps, &empty);
            break;
        }
        case Storage::Trivial:
            break;
        }
    }
}

Variant *EventArguments::Next(Storage storage) {
    if (!mValid || mCount >= mArgs.size()) {
        mValid = false;
        return nullptr;
    }
    mStorage[mCount] = storage;
    Variant *variant = &mArgs[mCount++];
    std::memset(variant, 0, sizeof(*variant));
    return variant;
}

EventArguments &EventArguments::String(const std::string &value) {
    if (Variant *variant = Next(Storage::OwnedString))
        PlaceString(*variant, GetMetadata(), value);
    return *this;
}

EventArguments &EventArguments::Int(int32_t value) {
    if (Variant *variant = Next(Storage::Trivial)) {
        variant->Type = GetMetadata().IntType;
        variant->StorageOps = const_cast<void **>(GetMetadata().TrivialStorageOps);
        *reinterpret_cast<int32_t *>(variant->Payload) = value;
    }
    return *this;
}

EventArguments &EventArguments::Int64(int64_t value) {
    if (Variant *variant = Next(Storage::Trivial)) {
        variant->Type = GetMetadata().Int64Type;
        variant->StorageOps = const_cast<void **>(GetMetadata().TrivialStorageOps);
        *reinterpret_cast<int64_t *>(variant->Payload) = value;
    }
    return *this;
}

EventArguments &EventArguments::Bool(bool value) {
    if (Variant *variant = Next(Storage::Trivial)) {
        variant->Type = GetMetadata().BoolType;
        variant->StorageOps = const_cast<void **>(GetMetadata().TrivialStorageOps);
        variant->Payload[0] = value ? 1 : 0;
    }
    return *this;
}

EventArguments &EventArguments::MuteState(int value) {
    if (Variant *variant = Next(Storage::Trivial)) {
        variant->Type = GetMetadata().MuteStateType;
        variant->StorageOps = const_cast<void **>(GetMetadata().TrivialStorageOps);
        *reinterpret_cast<int32_t *>(variant->Payload) = value;
    }
    return *this;
}

EventArguments &EventArguments::StringArray(const std::vector<std::string> &values) {
    Variant *variant = Next(Storage::Array);
    if (!variant)
        return *this;

    const Metadata &metadata = GetMetadata();
    auto array = std::shared_ptr<ValueArray>(new ValueArray(), [](ValueArray *items) {
        for (Variant &item : *items)
            DestroyString(item);
        delete items;
    });
    array->resize(values.size());
    for (size_t i = 0; i < values.size(); ++i)
        PlaceString((*array)[i], metadata, values[i]);

    variant->Type = metadata.ArrayType;
    metadata.AssignArrayStorage(&variant->StorageOps, &array);
    if (!variant->StorageOps) {
        Log("voice", "Could not initialize an array Variant");
        mStorage[mCount - 1] = Storage::Trivial;
        mValid = false;
    }
    return *this;
}

bool Send(uint8_t *voiceChatService, Event event, EventArguments &arguments,
          uint64_t senderContext, uint32_t targetMode) {
    const EventDescriptor *descriptor = Find(event);
    if (!gImageBase || !descriptor || descriptor->Incoming || !voiceChatService ||
        !senderContext || !arguments.Valid()) {
        Log("voice", "Refused to send %s (service=%p senderContext=0x%llx valid=%d)",
            EventName(event), voiceChatService, static_cast<unsigned long long>(senderContext),
            arguments.Valid() ? 1 : 0);
        return false;
    }

    auto **vtable = *reinterpret_cast<void ***>(voiceChatService);
    if (!vtable || !vtable[3]) {
        Log("voice", "%s found no remote-event dispatcher", descriptor->Name);
        return false;
    }

    const VariantVector vector {
        arguments.mArgs.data(), arguments.mArgs.data() + arguments.mCount,
        arguments.mArgs.data() + arguments.mCount};
    const EventTarget target {senderContext, targetMode, 0};
    reinterpret_cast<send_remote_event_fn>(vtable[3])(
        voiceChatService, gImageBase + RvaOf(*descriptor), &vector, &target);
    Log("voice", "Sent %s senderContext=0x%llx mode=%u args=%zu", descriptor->Name,
        static_cast<unsigned long long>(senderContext), targetMode, arguments.mCount);
    return true;
}

int64_t ResolveUserId(uint64_t senderContext) {
    if (senderContext < static_cast<uint64_t>(gAbi->SenderContext))
        return 0;
    auto *replicator = reinterpret_cast<uint8_t *>(
        static_cast<uintptr_t>(senderContext - gAbi->SenderContext));

    uint8_t *player = nullptr;
    int64_t userId = 0;
    uint64_t encodedUserId = 0;
    if (!ReadValue(replicator + gAbi->RemotePlayer, player) || !player ||
        !ReadValue(player + gAbi->UserId, userId) ||
        !ReadValue(player + gAbi->EncodedUserId, encodedUserId)) {
        Log("voice", "No readable remote Player identity senderContext=0x%llx replicator=%p player=%p",
            static_cast<unsigned long long>(senderContext), replicator, player);
        return 0;
    }
    if (userId <= 0 || static_cast<uint64_t>(userId) != encodedUserId - gAbi->UserIdBias) {
        Log("voice", "Rejected remote Player identity senderContext=0x%llx player=%p userId=%lld",
            static_cast<unsigned long long>(senderContext), player, static_cast<long long>(userId));
        return 0;
    }
    Log("voice", "Resolved remote Player userId=%lld senderContext=0x%llx",
        static_cast<long long>(userId), static_cast<unsigned long long>(senderContext));
    return userId;
}
}
